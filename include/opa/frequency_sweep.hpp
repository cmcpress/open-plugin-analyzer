// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include "opa/measurement_runner.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <ostream>
#include <iomanip>
#include <set>
#include <map>
#include <sstream>
#include <functional>
#include <locale>
namespace opa {
// channel 0 = legacy mono adapter, 1/2 = isolated L/R, 3/4 = direct M/S.
// One coherent tone per point; capture after >=1 second plus reported latency.
// Ratios are marked unavailable for a missing fundamental, THD additionally
// requires at least one observable harmonic strictly below Nyquist.
inline std::set<std::size_t> harmonicFrequencyBins(ProcessSpec spec,std::size_t n,double start,double stop,int divisions){
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       !std::has_single_bit(n)||n<1024||n>1048576||!std::isfinite(start)||!std::isfinite(stop)||
       start<1||start>=spec.sampleRate/2||stop<=start||divisions<1||divisions>96)
        throw std::invalid_argument("Invalid harmonic grid settings");
    // At least ten cycles in each FFT; clamp upper endpoint strictly below Nyquist.
    const double step=spec.sampleRate/n;
    const auto minBin=std::max<std::size_t>(10,static_cast<std::size_t>(std::ceil(start/step)));
    const auto maxBin=static_cast<std::size_t>(std::floor(std::min(stop/step,static_cast<double>(n/2-1))));
    if(minBin>=maxBin)throw std::invalid_argument("Frequency sweep range unresolved: increase FFT size or widen range");
    std::set<std::size_t> bins{minBin,maxBin};
    for(int i=0;i<=4096;++i){
        auto hz=minBin*step*std::exp2(static_cast<double>(i)/divisions);
        if(hz>=maxBin*step)break;
        bins.insert(std::clamp(static_cast<std::size_t>(std::llround(hz/step)),minBin,maxBin));
    }
    if(bins.size()>1600)throw std::invalid_argument("Frequency sweep has too many points");
    return bins;
}
inline void emitFrequencySweep(Processor& p,ProcessSpec spec,double inputPeak,std::size_t n,
        double start,double stop,int divisions,int basis,std::ostream& out,int selectedChannel=-1,const MeasurementRunner* runner=nullptr,bool adaptive=false,const std::function<void(std::size_t,std::size_t)>& onCell={},const std::set<std::size_t>* fixedGrid=nullptr,bool foldedCandidates=false){
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       !spec.blockSize||spec.blockSize>65536||!std::has_single_bit(n)||n<1024||n>1048576||
       !std::isfinite(inputPeak)||inputPeak<=0||inputPeak>1||
       !std::isfinite(start)||!std::isfinite(stop)||start<1||start>=spec.sampleRate/2||stop<=start||
       divisions<1||divisions>96||basis<0||basis>2)
        throw std::invalid_argument("Invalid harmonic frequency sweep settings");
    const auto step=spec.sampleRate/n;
    auto bins=harmonicFrequencyBins(spec,n,start,stop,adaptive?1:divisions);
    // Deep Capture may acquire the union of two fixed mono grids once.
    // Explicit grids preserve actual FFT bins, never interpolated frequencies.
    if(fixedGrid){
        if(adaptive||basis!=0||fixedGrid->size()<2||fixedGrid->size()>1600||
           *fixedGrid->begin()!=*bins.begin()||*fixedGrid->rbegin()!=*bins.rbegin())
            throw std::invalid_argument("Invalid shared harmonic grid");
        bins=*fixedGrid;
    }
    if(adaptive&&basis!=0)throw std::invalid_argument("Adaptive frequency sweep currently uses mono basis");
    if(selectedChannel<-1||selectedChannel>4||(selectedChannel>=0&&basis!=(selectedChannel==0?0:selectedChannel<=2?1:2)))throw std::invalid_argument("Invalid selected channel");
    p.prepare(spec);if(basis&&!p.supportsStereo())throw std::runtime_error("Stereo sweep requires a stereo input/output layout");
    auto latency=p.latency();if(latency>spec.sampleRate*10)throw std::runtime_error("Excessive frequency sweep latency");
    auto warm=static_cast<std::size_t>(std::ceil(spec.sampleRate))+latency;
    std::vector<double> l(spec.blockSize),r(spec.blockSize),capture(n);
    out<<std::scientific<<std::setprecision(12)<<"frequency_sweep_version=1\nsample_rate="<<spec.sampleRate<<"\nlatency_samples="<<latency<<"\nfrequency_sweep_basis="<<basis<<"\n";
    if(!adaptive)out<<"frequency_sweep_points="<<bins.size()<<"\n";
    out<<"frequency_sweep_input_peak_dbfs="<<20*std::log10(inputPeak)<<"\n";
    std::size_t completed=0;
    struct Observation{double gain,thdDb,thdnDb;bool carrier,harmonic;};
    for(int pass=0;pass<(basis?2:1);++pass){
        int channel=basis==0?0:basis==1?pass+1:pass+3;
        if(selectedChannel>=0&&selectedChannel!=channel)continue;
        auto measure=[&](std::size_t bin,std::ostream& pointOut)->Observation{
            runMeasurementPoint(p,runner,[&](Processor& point){if(runner)point.prepare(spec);point.reset();auto signal=sine(n,bin,inputPeak);
            for(std::size_t offset=0;offset<warm+n;){
                auto count=std::min(spec.blockSize,warm+n-offset);
                for(std::size_t j=0;j<spec.blockSize;++j){
                    auto x=signal[(offset+j)%n];
                    l[j]=channel==2?0.:x;r[j]=channel==1?0.:channel==4?-x:x;
                }
                if(basis)point.processStereo(l,r);else point.process(l);
                for(std::size_t j=0;j<count;++j){
                    auto y=channel==2?r[j]:channel==3?(l[j]+r[j])*.5:channel==4?(l[j]-r[j])*.5:l[j];
                    if(!std::isfinite(y))throw std::runtime_error("Non-finite frequency sweep output");
                    if(offset+j>=warm)capture[offset+j-warm]=y;
                }
                offset+=count;
            }
            if(point.latency()!=latency)throw std::runtime_error("Processor latency changed during frequency sweep");});
            auto spectrum=fft(capture);double fundamental=peak(spectrum,bin),hp=0,np=0;
            bool carrier=std::isfinite(fundamental)&&fundamental>1e-15;
            auto orders=(n/2-1)/bin;
            auto db=[](double x){return 20*std::log10(std::max(1e-15,x));};
            for(std::size_t k=1;k<=n/2;++k)if(k!=bin){
                auto mag=peak(spectrum,k);auto power=mag*mag*(k==n/2?1.:.5);np+=power;
                if(k<n/2&&k%bin==0)hp+=power;
            }
            const double fp=fundamental*fundamental*.5;
            const auto hz=bin*step;
            pointOut<<"frequency_sweep="<<channel<<','<<hz<<','<<db(fundamental/inputPeak)<<','<<(carrier&&orders>=2?std::sqrt(hp/fp):0.)<<','<<(carrier?std::sqrt(np/fp):0.)<<','<<(carrier&&orders>=2?1:0)<<','<<(carrier?1:0)<<','<<orders-1<<'\n';
            for(std::size_t order=2;order<=std::min<std::size_t>(20,orders);++order){
                auto mag=peak(spectrum,order*bin);
                pointOut<<"frequency_harmonic="<<channel<<','<<hz<<','<<order<<','<<order*hz<<','<<db(mag)<<','<<(carrier?db(mag/fundamental):0.)<<','<<(carrier?1:0)<<'\n';
            }
            // Derive unique foldback candidate bins from the same measured FFT.
            // These are not proof of internal oversampling, nor pure alias power.
            if(foldedCandidates&&carrier){
                auto fold=[n](std::size_t k){k%=n;return std::min(k,n-k);};
                std::map<std::size_t,unsigned> counts;
                for(std::size_t order=1;order<=20;++order)++counts[fold(order*bin)];
                for(std::size_t order=2;order<=20;++order){
                    auto unfolded=order*bin;
                    if(unfolded<=n/2)continue;
                    auto k=fold(unfolded);
                    if(!k||k==n/2||counts[k]!=1)continue;
                    auto magnitude=peak(spectrum,k);
                    pointOut<<"frequency_alias_candidate="<<channel<<','<<hz<<','<<order<<','<<unfolded*step<<','<<k*step<<','<<db(magnitude)<<','<<db(magnitude/fundamental)<<'\n';
                }
            }
            const auto thdDb=carrier&&orders>=2?std::max(-100.,db(std::sqrt(hp/fp))):-100.;
            const auto thdnDb=carrier?std::max(-100.,db(std::sqrt(np/fp))):-100.;
            return {db(fundamental/inputPeak),thdDb,thdnDb,carrier,carrier&&orders>=2};
        };
        if(!adaptive){
            for(auto bin:bins){measure(bin,out);++completed;if(onCell)onCell(completed,bins.size()*(selectedChannel<0&&basis?2:1));}
        }else{
            // One octave pilot plus independent geometric-midpoint probes.
            // Refine locally only if the observed transfer/distortion changes.
            // Every emitted row is actually measured; there is no interpolation.
            constexpr std::size_t cap=96;
            struct Sample{Observation metrics;std::string rows;};
            std::map<std::size_t,Sample> sampled;
            auto obtain=[&](std::size_t bin){
                if(sampled.contains(bin))return;
                std::ostringstream rows;rows.imbue(std::locale::classic());rows<<std::scientific<<std::setprecision(12);
                auto metrics=measure(bin,rows);sampled.emplace(bin,Sample{metrics,rows.str()});
                ++completed;if(onCell)onCell(completed,cap);
            };
            auto varies=[](Observation a,Observation b,Observation c){
                if(a.carrier!=b.carrier||b.carrier!=c.carrier||a.harmonic!=b.harmonic||b.harmonic!=c.harmonic)return true;
                if(!a.carrier)return false;
                auto spread=[](double x,double y,double z){return std::max({x,y,z})-std::min({x,y,z});};
                return spread(a.gain,b.gain,c.gain)>0.5||
                       (a.harmonic&&spread(a.thdDb,b.thdDb,c.thdDb)>6.)||
                       spread(a.thdnDb,b.thdnDb,c.thdnDb)>6.;
            };
            for(auto bin:bins)obtain(bin);
            auto refine=[&](auto&& self,std::size_t lo,std::size_t hi,int depth)->void{
                if(hi<=lo+1||sampled.size()>=cap)return;
                const auto mid=std::clamp(static_cast<std::size_t>(std::llround(std::sqrt(double(lo)*hi))),lo+1,hi-1);
                obtain(mid);
                if(depth<3&&varies(sampled.at(lo).metrics,sampled.at(mid).metrics,sampled.at(hi).metrics)){
                    self(self,lo,mid,depth+1);self(self,mid,hi,depth+1);
                }
            };
            // Probe every initial interval before spending the remaining budget refining.
            for(auto i=bins.begin(),j=std::next(i);j!=bins.end();++i,++j){
                if(*j>*i+1&&sampled.size()<cap)obtain(std::clamp(static_cast<std::size_t>(std::llround(std::sqrt(double(*i)*(*j)))),*i+1,*j-1));
            }
            for(auto i=bins.begin(),j=std::next(i);j!=bins.end();++i,++j)refine(refine,*i,*j,0);
            out<<"frequency_sweep_points="<<sampled.size()<<"\nfrequency_sampling=adaptive\nfrequency_adaptive_pilot_divisions=1\nfrequency_adaptive_gain_range_db=0.5\nfrequency_adaptive_distortion_range_db=6\nfrequency_adaptive_distortion_floor_db=-100\nfrequency_adaptive_max_points="<<cap<<"\nfrequency_adaptive_budget_reached="<<(sampled.size()>=cap?1:0)<<"\n";
            for(auto& [bin,sample]:sampled)out<<sample.rows;
        }
    }
    out<<"frequency_sweep_end=1\n";
}
}

