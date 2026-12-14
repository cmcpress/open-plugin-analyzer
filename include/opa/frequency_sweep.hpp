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
        double start,double stop,int divisions,int basis,std::ostream& out,int selectedChannel=-1,const MeasurementRunner* runner=nullptr){
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       !spec.blockSize||spec.blockSize>65536||!std::has_single_bit(n)||n<1024||n>1048576||
       !std::isfinite(inputPeak)||inputPeak<=0||inputPeak>1||
       !std::isfinite(start)||!std::isfinite(stop)||start<1||start>=spec.sampleRate/2||stop<=start||
       divisions<1||divisions>96||basis<0||basis>2)
        throw std::invalid_argument("Invalid harmonic frequency sweep settings");
    const auto step=spec.sampleRate/n;
    const auto bins=harmonicFrequencyBins(spec,n,start,stop,divisions);
    if(selectedChannel<-1||selectedChannel>4||(selectedChannel>=0&&basis!=(selectedChannel==0?0:selectedChannel<=2?1:2)))throw std::invalid_argument("Invalid selected channel");
    p.prepare(spec);if(basis&&!p.supportsStereo())throw std::runtime_error("Stereo sweep requires a stereo input/output layout");
    auto latency=p.latency();if(latency>spec.sampleRate*10)throw std::runtime_error("Excessive frequency sweep latency");
    auto warm=static_cast<std::size_t>(std::ceil(spec.sampleRate))+latency;
    std::vector<double> l(spec.blockSize),r(spec.blockSize),capture(n);
    out<<std::scientific<<std::setprecision(12)<<"frequency_sweep_version=1\nsample_rate="<<spec.sampleRate<<"\nlatency_samples="<<latency<<"\nfrequency_sweep_basis="<<basis<<"\nfrequency_sweep_points="<<bins.size()<<"\nfrequency_sweep_input_peak_dbfs="<<20*std::log10(inputPeak)<<"\n";
    for(int pass=0;pass<(basis?2:1);++pass){
        int channel=basis==0?0:basis==1?pass+1:pass+3;
        if(selectedChannel>=0&&selectedChannel!=channel)continue;
        for(auto bin:bins){
            runMeasurementPoint(p,runner,[&](Processor& point){if(runner)point.prepare(spec);point.reset();auto signal=sine(n,bin,inputPeak);
            for(std::size_t offset=0;offset<warm+n;){
                auto count=std::min(spec.blockSize,warm+n-offset);
                for(std::size_t j=0;j<count;++j){
                    auto x=signal[(offset+j)%n];
                    l[j]=channel==2?0.:x;r[j]=channel==1?0.:channel==4?-x:x;
                }
                if(basis)point.processStereo({l.data(),count},{r.data(),count});else point.process({l.data(),count});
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
            out<<"frequency_sweep="<<channel<<','<<hz<<','<<db(fundamental/inputPeak)<<','<<(carrier&&orders>=2?std::sqrt(hp/fp):0.)<<','<<(carrier?std::sqrt(np/fp):0.)<<','<<(carrier&&orders>=2?1:0)<<','<<(carrier?1:0)<<','<<orders-1<<'\n';
            for(std::size_t order=2;order<=std::min<std::size_t>(20,orders);++order){
                auto mag=peak(spectrum,order*bin);
                out<<"frequency_harmonic="<<channel<<','<<hz<<','<<order<<','<<order*hz<<','<<db(mag)<<','<<(carrier?db(mag/fundamental):0.)<<','<<(carrier?1:0)<<'\n';
            }
        }
    }
    out<<"frequency_sweep_end=1\n";
}
}
