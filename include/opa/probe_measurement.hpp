// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include "opa/stereo.hpp"
#include "opa/frequency_sweep.hpp"
#include "opa/spectrogram.hpp"
#include "opa/distortion_map.hpp"
#include "opa/scope.hpp"
#include "opa/dynamics_extended.hpp"
#include "opa/noise.hpp"
#include "opa/reverb.hpp"
#include <numbers>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <sstream>
#include <locale>
#include <optional>
#include <tuple>
#include <functional>
namespace opa {
struct ProbeSettings { ProcessSpec spec{}; std::size_t fftSize=65536; double peak=0.5; double frequency=1000; bool sweep=false; bool reverb=false; double reverbDuration=5,reverbSettle=1,reverbSweepSeconds=0; int reverbChannel=0; bool noise=false; int noiseMode=0,noiseAverages=16,noiseChannel=0; double noiseSettle=1; bool scopeCapture=false; int scopeShape=0,scopeCycles=4,scopeChannel=0; bool frequencySweep=false; bool spectrogram=false; bool distortionMap=false; int mapLow=-60,mapHigh=0,mapStep=5,mapChannel=0; double spectrogramDuration=6; int spectrogramFft=2048,spectrogramOverlap=4,spectrogramChannel=0; bool spectrogramExp=true; double frequencyStart=20,frequencyStop=20000; int frequencyDivisions=24,frequencyBasis=0; bool dynamics=false; bool extendedDynamics=false,dynamicsRamp=false; int dynamicsChannel=0; bool aliasing=false; bool performance=false; bool hammerstein=false; bool steady=false; bool broadband=false; bool imd=false; bool imdSweep=false; bool imdFrequencySweep=false; bool imdMap=false; bool imdPairMap=false; bool stereo=false; bool stereoBroadband=false; double imdLow=60,imdHigh=7000,imdRatio=4; int imdStrategy=0,imdDivisions=3,imdLevelStep=5; double imdStart=20,imdStop=20000,imdSpacing=10; double lowDb=-36, highDb=-6, settle=1, hold=1, release=2; };
inline ProbeSettings parseSettings(const std::vector<std::string>& args) {
    if(args.empty())return {};
    if(args.size()<4||(args.size()>6&&args.size()!=11&&args.size()!=9&&args.size()!=15&&args.size()!=10&&args.size()!=13&&args.size()!=12))throw std::invalid_argument("Expected sample_rate block_size fft_size input_dbfs [frequency_hz] [sweep|dynamics [low high settle hold release]]");
    auto number=[](const std::string& s){
        std::size_t used=0;auto v=std::stod(s,&used);
        if(used!=s.size()||!std::isfinite(v))throw std::invalid_argument("Invalid numeric argument");
        return v;
    };
    auto integer=[&](const std::string& s,double limit){
        auto v=number(s);
        if(v<1||v>limit||v!=std::floor(v))throw std::invalid_argument("Invalid integer setting");
        return static_cast<std::size_t>(v);
    };
    auto rate=number(args[0]),db=number(args[3]);
    if(rate<8000||rate>384000||db < -100||db>0)throw std::invalid_argument("Unsupported sample rate or level");
    auto hz=args.size()>=5?number(args[4]):1000;
    if(hz<=0||hz>=rate/2)throw std::invalid_argument("Tone frequency must be below Nyquist");
    if(args.size()>=6&&args[5]!="sweep"&&args[5]!="dynamics"&&args[5]!="aliasing"&&args[5]!="performance"&&args[5]!="hammerstein"&&args[5]!="steady"&&args[5]!="broadband"&&args[5]!="imd"&&args[5]!="imd-sweep"&&args[5]!="imd-frequency-sweep"&&args[5]!="imd-map"&&args[5]!="stereo"&&args[5]!="stereo-broadband"&&args[5]!="frequency-sweep"&&args[5]!="spectrogram"&&args[5]!="distortion-map"&&args[5]!="imd-pair-map"&&args[5]!="scope"&&args[5]!="dynamics-ramp"&&args[5]!="dynamics-step"&&args[5]!="noise"&&args[5]!="reverb")throw std::invalid_argument("Unknown measurement option");
    ProbeSettings s{{rate,integer(args[1],65536)},integer(args[2],1048576),std::pow(10.0,db/20),hz};
    s.reverb=args.size()>=6&&args[5]=="reverb";
    if(s.reverb){
        if(args.size()!=9&&args.size()!=10)throw std::invalid_argument("Reverb requires duration channel settle [sweep seconds]");
        s.reverbDuration=number(args[6]);auto ch=number(args[7]);if(ch<0||ch>6||ch!=std::floor(ch))throw std::invalid_argument("Invalid reverb channel");s.reverbChannel=static_cast<int>(ch);s.reverbSettle=number(args[8]);if(args.size()==10)s.reverbSweepSeconds=number(args[9]);
    }
    s.noise=args.size()>=6&&args[5]=="noise";
    if(s.noise){
        if(args.size()!=10)throw std::invalid_argument("Noise requires mode averages channel settle");
        auto mode=number(args[6]),ch=number(args[8]);if(mode<0||mode>2||mode!=std::floor(mode)||ch<0||ch>4||ch!=std::floor(ch))throw std::invalid_argument("Invalid noise mode/channel");
        s.noiseMode=static_cast<int>(mode);s.noiseAverages=static_cast<int>(integer(args[7],64));s.noiseChannel=static_cast<int>(ch);s.noiseSettle=number(args[9]);
    }
    s.scopeCapture=args.size()>=6&&args[5]=="scope";
    if(s.scopeCapture){
        if(args.size()!=9)throw std::invalid_argument("Scope requires shape cycles channel");
        auto shape=number(args[6]),ch=number(args[8]);if(shape<0||shape>3||shape!=std::floor(shape)||ch<0||ch>4||ch!=std::floor(ch))throw std::invalid_argument("Invalid scope shape or channel");
        s.scopeShape=static_cast<int>(shape);s.scopeCycles=static_cast<int>(integer(args[7],8));s.scopeChannel=static_cast<int>(ch);
    }
    s.stereoBroadband=args.size()>=6&&args[5]=="stereo-broadband";
    s.stereo=s.stereoBroadband||(args.size()>=6&&args[5]=="stereo");
    s.distortionMap=args.size()>=6&&args[5]=="distortion-map";
    if(s.distortionMap){
        if(args.size()!=13)throw std::invalid_argument("Distortion map requires start stop divisions low high step channel");
        s.frequencyStart=number(args[6]);s.frequencyStop=number(args[7]);s.frequencyDivisions=static_cast<int>(integer(args[8],96));
        auto low=number(args[9]),high=number(args[10]),channel=number(args[12]);
        if(low<-100||high>0||low>=high||low!=std::floor(low)||high!=std::floor(high)||channel<0||channel>4||channel!=std::floor(channel))
            throw std::invalid_argument("Invalid distortion map levels/channel");
        s.mapLow=static_cast<int>(low);s.mapHigh=static_cast<int>(high);s.mapStep=static_cast<int>(integer(args[11],20));s.mapChannel=static_cast<int>(channel);
    }
    s.spectrogram=args.size()>=6&&args[5]=="spectrogram";
    if(s.spectrogram){
        if(args.size()!=13)throw std::invalid_argument("Spectrogram requires start stop duration FFT overlap channel curve");
        s.frequencyStart=number(args[6]);s.frequencyStop=number(args[7]);s.spectrogramDuration=number(args[8]);
        s.spectrogramFft=static_cast<int>(integer(args[9],16384));s.spectrogramOverlap=static_cast<int>(integer(args[10],8));
        auto channel=number(args[11]),curve=number(args[12]);
        if(channel<0||channel>4||channel!=std::floor(channel)||(curve!=0&&curve!=1))throw std::invalid_argument("Invalid spectrogram channel/curve");
        s.spectrogramChannel=static_cast<int>(channel);s.spectrogramExp=curve==1;
    }else if(args.size()==13&&!s.distortionMap)throw std::invalid_argument("Unexpected spectrogram options");
    s.frequencySweep=args.size()>=6&&args[5]=="frequency-sweep";
    if(s.frequencySweep){
        if(args.size()!=10)throw std::invalid_argument("Frequency sweep requires start stop divisions basis");
        s.frequencyStart=number(args[6]);s.frequencyStop=number(args[7]);s.frequencyDivisions=static_cast<int>(integer(args[8],96));
        auto basis=number(args[9]);if(basis<0||basis>2||basis!=std::floor(basis))throw std::invalid_argument("Invalid frequency sweep basis");
        s.frequencyBasis=static_cast<int>(basis);
    }else if(args.size()==10&&!s.noise&&!s.reverb)throw std::invalid_argument("Unexpected frequency sweep options");
    s.sweep=args.size()>=6&&args[5]=="sweep";s.dynamics=args.size()>=6&&args[5]=="dynamics";
    s.aliasing=args.size()>=6&&args[5]=="aliasing";
    s.performance=args.size()>=6&&args[5]=="performance";s.hammerstein=args.size()>=6&&args[5]=="hammerstein";s.steady=args.size()>=6&&args[5]=="steady";s.broadband=args.size()>=6&&args[5]=="broadband";
    s.imd=args.size()>=6&&(args[5]=="imd"||args[5]=="imd-sweep"||args[5]=="imd-frequency-sweep"||args[5]=="imd-map"||args[5]=="imd-pair-map");
    s.imdSweep=s.imd&&args[5]=="imd-sweep";s.imdFrequencySweep=s.imd&&args[5]=="imd-frequency-sweep";s.imdMap=s.imd&&args[5]=="imd-map";s.imdPairMap=s.imd&&args[5]=="imd-pair-map";
    if(s.imd){if(args.size()!=9&&args.size()!=15)throw std::invalid_argument("IMD requires low Hz, high Hz, amplitude ratio");s.imdLow=number(args[6]);s.imdHigh=number(args[7]);s.imdRatio=number(args[8]);if(s.imdRatio<.01||s.imdRatio>100)throw std::invalid_argument("IMD requires amplitude ratio 0.01–100");}
    else if((args.size()==9&&!s.scopeCapture&&!s.reverb)||args.size()==15)throw std::invalid_argument("Unexpected IMD arguments");
    if(args.size()==15){
        if(!s.imdSweep&&!s.imdFrequencySweep&&!s.imdMap&&!s.imdPairMap)throw std::invalid_argument("Sweep settings require a sweep");
        auto strategy=number(args[9]);if(strategy<0||strategy>4||strategy!=std::floor(strategy))throw std::invalid_argument("Unknown IMD sweep strategy");
        s.imdStrategy=static_cast<int>(strategy);s.imdStart=number(args[10]);s.imdStop=number(args[11]);
        s.imdDivisions=static_cast<int>(integer(args[12],12));s.imdSpacing=number(args[13]);s.imdLevelStep=static_cast<int>(integer(args[14],60));
        if(s.imdStart<1||s.imdStop<=s.imdStart||s.imdStop>192000||s.imdSpacing<=0||s.imdSpacing>192000||60%s.imdLevelStep)
            throw std::invalid_argument("Invalid sweep range, spacing, or level step (must divide 60 dB)");
    }
    if(s.imdPairMap&&(args.size()!=15||s.imdStrategy!=4||s.imdStart<1||s.imdStop>=rate/2))
        throw std::invalid_argument("Frequency-pair map requires shared bounds below Nyquist");
    if(s.imd&&!s.imdPairMap){
        int strategy=(s.imdMap||s.imdFrequencySweep)?s.imdStrategy:0;
        if((strategy<=1&&(s.imdLow<=0||s.imdHigh<=s.imdLow||s.imdHigh>=rate/2))||
           (strategy==2&&(s.imdLow<=0||s.imdLow>=rate/2))||
           (strategy==3&&(s.imdHigh<=0||s.imdHigh>=rate/2)))
            throw std::invalid_argument("IMD requires valid applicable anchor tones below Nyquist");
    }
    s.extendedDynamics=args.size()>=6&&(args[5]=="dynamics-ramp"||args[5]=="dynamics-step");
    s.dynamicsRamp=s.extendedDynamics&&args[5]=="dynamics-ramp";
    if(s.extendedDynamics){
        if(args.size()!=12)throw std::invalid_argument("Extended dynamics requires low high settle up/hold down/release channel");
        s.lowDb=number(args[6]);s.highDb=number(args[7]);s.settle=number(args[8]);s.hold=number(args[9]);s.release=number(args[10]);auto ch=number(args[11]);
        if(ch<0||ch>4||ch!=std::floor(ch))throw std::invalid_argument("Invalid dynamics channel");s.dynamicsChannel=static_cast<int>(ch);
    }else if(args.size()==12)throw std::invalid_argument("Unexpected extended dynamics options");
    if(args.size()==11){
        if(!s.dynamics)throw std::invalid_argument("Durations only apply to dynamics");
        s.lowDb=number(args[6]);s.highDb=number(args[7]);s.settle=number(args[8]);s.hold=number(args[9]);s.release=number(args[10]);
    }
    return s;
}
inline void emitResponse(const ResponseResult& r,const ProbeSettings& s,std::ostream& out){
    out<<std::fixed<<std::setprecision(8);
    out<<"response_version=1\nlatency_samples="<<r.latencySamples<<"\nsample_rate="<<s.spec.sampleRate<<"\n";
    out<<"response_method="<<(s.broadband?"broadband":s.steady?"stepped_sine":"signed_impulse")<<'\n';
    if(s.steady){for(auto& q:r.points)out<<"point="<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<','<<q.unwrappedDegrees<<'\n';}
    // Publish actual FFT bins, logarithmically selected to bound IPC size.
    auto step=s.spec.sampleRate/s.fftSize;
    auto upper=std::min(20000.0,s.spec.sampleRate/2);
    auto lower=std::max(step,20.0);
    std::size_t prev=0;
    if(s.broadband){
        std::size_t prevIndex=static_cast<std::size_t>(-1);
        if(!r.points.empty())for(int i=0;i<=900;++i){
            auto hz=20.*std::pow(upper/20.,i/900.);
            auto it=std::lower_bound(r.points.begin(),r.points.end(),hz,[](const auto& q,double f){return q.hz<f;});
            if(it==r.points.end())break;
            auto index=static_cast<std::size_t>(it-r.points.begin());if(index==prevIndex)continue;prevIndex=index;
            out<<"point="<<it->hz<<','<<it->db<<','<<it->phaseDegrees<<','<<it->unwrappedDegrees<<'\n';
        }
    }
    if(!s.broadband&&!s.steady&&lower<=upper) for(int i=0;i<=1600;++i){
        auto hz=lower*std::pow(upper/lower,i/1600.0);
        auto bin=static_cast<std::size_t>(std::llround(hz/step));
        if(bin<=prev||bin>=r.points.size())continue;
        prev=bin;auto& q=r.points[bin];
        out<<"point="<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<','<<q.unwrappedDegrees<<'\n';
    }
    if(!r.points.empty()){
        auto minmax=std::minmax_element(r.points.begin(),r.points.end(),[](const auto& a,const auto& b){return a.db<b.db;});
        out<<"response_span_db="<<minmax.second->db-minmax.first->db<<'\n';
        for(int hz:{100,1000,10000}){auto it=std::min_element(r.points.begin(),r.points.end(),[&](const auto& a,const auto& b){return std::abs(a.hz-hz)<std::abs(b.hz-hz);});out<<"response_gain_near_"<<hz<<"_db="<<it->db<<'\n';}
    }
    out<<"response_end=1\n";
}
inline void emitImdSummary(const ImdResult& r,const ProbeSettings& s,std::ostream& out){
    out<<std::scientific<<std::setprecision(12);
    out<<"imd_version=1\nsample_rate="<<s.spec.sampleRate<<"\nlatency_samples="<<r.latencySamples
       <<"\nimd_requested_f1="<<s.imdLow<<"\nimd_requested_f2="<<s.imdHigh<<"\nimd_amplitude_ratio="<<s.imdRatio
       <<"\nimd_f1="<<r.f1<<"\nimd_f2="<<r.f2<<"\nimd_input1_peak="<<r.input1<<"\nimd_input2_peak="<<r.input2
       <<"\nimd_output1_peak="<<r.output1<<"\nimd_output2_peak="<<r.output2
       <<"\nimd_second_ratio="<<r.ratio2<<"\nimd_third_ratio="<<r.ratio3<<"\nimd_total_ratio="<<r.total
       <<"\nimd_sideband_ratio="<<r.sidebandRatio<<"\nimd_excluded="<<r.excluded<<'\n';
    for(auto& q:r.products)out<<"imd_product="<<q.m<<','<<q.n<<','<<q.order<<','<<q.hz<<','<<q.dbfs<<','<<q.dbc<<'\n';
    for(auto& q:r.spectrum)out<<"spectrum="<<q.hz<<','<<q.dbfs<<'\n';
}
// Exact requested paired-tone protocol. Do not infer equivalence from
// approximately equal frequencies, levels or resolved bins.
using ImdObservationKey=std::tuple<double,std::size_t,std::size_t,double,double,double,double>;
inline ImdObservationKey imdObservationKey(const ProbeSettings& s,double lo,double hi,double peak){
    return {s.spec.sampleRate,s.spec.blockSize,s.fftSize,lo,hi,s.imdRatio,peak};
}
using ImdObservationProvider=std::function<ImdResult(Processor&,const ProbeSettings&,double,double,double,bool)>;
class ImdSweepJob {
    struct Point {double low,high,peak,db;int column=0,row=0;};
    ProbeSettings settings_;
    std::vector<Point> points_;
    std::size_t next_=0,ok_=0,skipped_=0;
    int maxDb_=0;
    std::vector<Point> columns_;
    std::vector<double> pairAxis_;
    std::ostringstream summary_,rows_;
    std::optional<ImdCapture> capture_;
public:
    explicit ImdSweepJob(ProbeSettings s,int maxDb=0):settings_(s),maxDb_(maxDb){
        summary_.imbue(std::locale::classic());rows_.imbue(std::locale::classic());
        rows_<<std::scientific<<std::setprecision(12);
        if(s.imdPairMap){
            for(int i=0;;++i){
                auto hz=s.imdStart*std::exp2(static_cast<double>(i)/s.imdDivisions);
                if(hz>=s.imdStop*(1.-1e-12))break;
                pairAxis_.push_back(hz);
                if(pairAxis_.size()>44)throw std::invalid_argument("Pair map supports at most 45 frequencies (990 pairs); reduce resolution or range");
            }
            pairAxis_.push_back(s.imdStop);
            for(int row=1;row<static_cast<int>(pairAxis_.size());++row)
                for(int col=0;col<row;++col)
                    points_.push_back({pairAxis_[col],pairAxis_[row],s.peak,20*std::log10(s.peak),col,row});
        }else if(s.imdFrequencySweep||s.imdMap){
            auto add=[&](double lo,double hi){
                columns_.push_back({lo,hi,s.peak,20*std::log10(s.peak),static_cast<int>(columns_.size())});
                if(columns_.size()>121)throw std::invalid_argument("Too many frequency columns (maximum 121); reduce resolution or range");
            };
            if(s.imdStrategy==0){
                for(int i=-12;i<=12;++i){
                    auto scale=std::pow(2.,i/6.);auto lo=s.imdLow*scale,hi=s.imdHigh*scale;
                    if(hi>=s.spec.sampleRate*.49||lo*s.fftSize/s.spec.sampleRate<1)continue;
                    add(lo,hi);
                }
            }else{
                auto at=[&](double f){
                    if(s.imdStrategy==1)add(f*s.imdLow/s.imdHigh,f);
                    else if(s.imdStrategy==2)add(s.imdLow,f);
                    else if(s.imdStrategy==3)add(f,s.imdHigh);
                    else add(f,f+s.imdSpacing);
                };
                for(int i=0;;++i){
                    auto f=s.imdStart*std::pow(2.,static_cast<double>(i)/s.imdDivisions);
                    if(f>=s.imdStop*(1.-1e-12))break;
                    at(f);
                }
                at(s.imdStop);
            }
            if(s.imdMap){
                // Low-to-high levels, ascending frequency within each row.
                for(int db=-60;db<=maxDb_;db+=s.imdLevelStep)for(auto q:columns_){
                    q.db=db;q.peak=std::pow(10.,db/20.);points_.push_back(q);
                }
            }else points_=columns_;
        }else if(s.imdSweep){
            for(int db=-60;db<=maxDb_;db+=s.imdLevelStep)points_.push_back({s.imdLow,s.imdHigh,std::pow(10.,db/20.),static_cast<double>(db)});
        }
        if(points_.empty())throw std::invalid_argument("No valid sweep frequencies at this sample rate and FFT size");
        if(points_.size()>1000)throw std::invalid_argument("Sweep exceeds 1000 points; reduce frequency resolution or increase level step");
    }
    std::size_t completed()const{return next_;}
    std::size_t size()const{return points_.size();}
    std::size_t validCount()const{return ok_;}
    std::vector<ImdObservationKey> observationKeys()const{
        std::vector<ImdObservationKey> keys;keys.reserve(points_.size());
        for(auto& q:points_)if(q.low>0&&q.high>q.low&&q.high<settings_.spec.sampleRate/2)
            keys.push_back(imdObservationKey(settings_,q.low,q.high,q.peak));
        return keys;
    }
    bool advance(Processor& p,bool incremental=false,const MeasurementRunner* runner=nullptr,const ImdObservationProvider& provider={}){
        if(provider&&(incremental||runner))throw std::invalid_argument("Shared IMD requires synchronous Deep Capture");
        if(next_>=points_.size())return true;
        auto q=points_[next_];
        try{
            if(q.low<=0||q.high<=q.low||q.high>=settings_.spec.sampleRate/2)throw ImdUnavailable(ImdUnavailableReason::invalidPair,"Tone pair outside ordered Nyquist limits");
            ImdResult r;
            if(provider)r=provider(p,settings_,q.low,q.high,q.peak,ok_==0&&!settings_.imdPairMap);
            else if(runner){(*runner)([&](Processor& point){r=measureImd(point,settings_.spec,q.low,q.high,settings_.imdRatio,q.peak,settings_.fftSize,ok_==0&&!settings_.imdPairMap);});}
            else{if(!capture_)capture_.emplace(p,settings_.spec,q.low,q.high,settings_.imdRatio,q.peak,settings_.fftSize,ok_==0&&!settings_.imdPairMap);
            while(!capture_->advance(p)){if(incremental)return false;}
            r=capture_->finish(p);capture_.reset();}
            if(!ok_&&!settings_.imdPairMap)emitImdSummary(r,settings_,summary_);
            if(settings_.imdPairMap){
                std::size_t n2=0,n3=0;for(auto& v:r.products){if(v.order==2)++n2;if(v.order==3)++n3;}
                rows_<<"imd_pair_cell="<<q.column<<','<<q.row<<','<<r.f1<<','<<r.f2<<','<<r.ratio2<<','<<r.ratio3<<','<<r.total<<','<<n2<<','<<n3<<','<<r.products.size()<<','<<r.excluded<<','<<r.output1<<','<<r.output2<<','<<r.latencySamples<<'\n';
            }else if(settings_.imdMap){
                std::size_t n2=0,n3=0;for(auto& v:r.products){if(v.order==2)++n2;if(v.order==3)++n3;}
                rows_<<"imd_map="<<q.column<<','<<q.db<<','<<r.f1<<','<<r.f2<<','<<r.ratio2<<','<<r.ratio3<<','<<r.total<<','<<n2<<','<<n3<<','<<r.products.size()<<','<<r.excluded<<','<<r.output1<<','<<r.output2<<'\n';
            }else if(settings_.imdFrequencySweep){
                rows_<<"imd_frequency="<<r.f2<<','<<r.f1<<','<<r.ratio2<<','<<r.ratio3<<','<<r.total<<','<<r.excluded<<'\n';
                rows_<<"imd_swept_frequency="<<(settings_.imdStrategy>=3?r.f1:r.f2)<<','<<r.f1<<','<<r.f2<<','<<r.ratio2<<','<<r.ratio3<<','<<r.total<<','<<r.excluded<<'\n';
            }
            else rows_<<"imd_level="<<q.db<<','<<r.ratio2<<','<<r.ratio3<<','<<r.total<<','<<r.excluded<<'\n';
            ++ok_;
        }catch(const ImdUnavailable& e){
            capture_.reset();
            // Only skip known measurement-domain failures, not processor errors.
            rows_<<"imd_skipped_point="<<q.low<<','<<q.high<<','<<q.db<<','<<static_cast<int>(e.reason)<<'\n';
            if(settings_.imdPairMap)rows_<<"imd_pair_skipped="<<q.column<<','<<q.row<<','<<static_cast<int>(e.reason)<<'\n';
            if(settings_.imdMap)rows_<<"imd_map_skipped="<<q.column<<','<<q.db<<','<<static_cast<int>(e.reason)<<'\n';
            ++skipped_;
        }
        ++next_;return next_==points_.size();
    }
    std::string output(bool final)const{
        std::ostringstream out;out<<summary_.str()<<"imd_strategy="<<settings_.imdStrategy<<"\nimd_sweep_low_axis="<<(settings_.imdStrategy>=3?1:0)<<"\nimd_level_step="<<settings_.imdLevelStep<<"\nimd_max_level_dbfs="<<(-60+((maxDb_+60)/settings_.imdLevelStep)*settings_.imdLevelStep)<<'\n';
        if(settings_.imdPairMap){out<<std::scientific<<std::setprecision(12)<<"imd_pair_axis_size="<<pairAxis_.size()<<"\ncombined_peak_dbfs="<<20*std::log10(settings_.peak)<<"\nimd_amplitude_ratio="<<settings_.imdRatio<<"\nsample_rate="<<settings_.spec.sampleRate<<"\nimd_pair_fft="<<settings_.fftSize<<"\n";for(std::size_t i=0;i<pairAxis_.size();++i)out<<"imd_pair_axis="<<i<<','<<pairAxis_[i]<<'\n';}
        if(settings_.imdMap){out<<std::scientific<<std::setprecision(12);for(auto& q:columns_)out<<"imd_map_column="<<q.column<<','<<q.low<<','<<q.high<<'\n';}
        out<<rows_.str()
            <<"imd_sweep_kind="<<(settings_.imdPairMap?4:settings_.imdMap?3:settings_.imdFrequencySweep?2:1)<<"\nimd_sweep_completed="<<next_<<"\nimd_sweep_points="<<points_.size()
            <<"\nimd_sweep_valid="<<ok_<<"\nimd_sweep_skipped="<<skipped_<<"\nimd_partial="<<(final?0:1)<<'\n';
        if(final)out<<"imd_end=1\n";
        return out.str();
    }
};
// A single coherent acquisition can supply either report; preserve the normal 10-order view.
inline void emitToneRecord(const HarmonicResult& r,const AliasResult* alias,std::ostream& out){
    out<<std::fixed<<std::setprecision(8);
    out<<"frequency_hz="<<r.tone.frequencyHz<<"\ngain_db="<<r.tone.gainDb
             <<"\nthd_ratio="<<r.tone.thdRatio<<"\nthdn_ratio="<<r.thdnRatio
             <<"\nresidual_ratio="<<r.residualRatio<<"\ndc="<<r.dc
             <<"\nlatency_samples="<<r.tone.latencySamples<<"\ntone_version=1\n";
    for(auto& h:r.harmonics)if(alias||h.order<=10)out<<"harmonic="<<h.order<<','<<h.hz<<','<<h.dbfs<<','<<h.dbc<<'\n';
    for(auto& q:r.spectrum)out<<"spectrum="<<q.hz<<','<<q.dbfs<<'\n';
    for(auto& q:r.waveform)out<<"wave="<<q.milliseconds<<','<<q.input<<','<<q.output<<'\n';
    if(alias){
        out<<"alias_version=1\nalias_ratio="<<alias->candidateRatio<<"\nalias_ambiguous="<<alias->ambiguousCount<<'\n';
        for(auto& q:alias->candidates)out<<"alias="<<q.order<<','<<q.originalHz<<','<<q.foldedHz<<','<<q.dbc<<'\n';
        out<<"alias_end=1\n";
    }
    out<<"tone_end=1\n";
}
// Level sweep needs only the three scalar metrics. Retain the exact
// acquisition protocol and formatting; no unused waveform/spectrum generation.
using LevelSweepProvider=std::function<HarmonicMetrics(double)>;
inline void emitLevelSweep(Processor& p,const ProbeSettings& s,std::ostream& out,int maxDb=0,
        const MeasurementRunner* runner=nullptr,const LevelSweepProvider& provider={},
        const std::function<void(std::size_t,std::size_t)>& onCell={}){
    out<<std::fixed<<std::setprecision(8)<<"sweep_version=1\n";
    std::size_t completed=0;
    for(int db=-60;db<=maxDb;db+=5){
        const auto peak=std::pow(10.0,db/20.0);
        HarmonicMetrics r{};
        if(provider)r=provider(peak);
        else runMeasurementPoint(p,runner,[&](Processor& point){r=measureHarmonicMetrics(point,s.spec,s.frequency,peak,s.fftSize);});
        out<<"sweep="<<db<<','<<r.tone.thdRatio<<','<<r.thdnRatio<<','<<r.tone.gainDb<<'\n';
        if(onCell)onCell(++completed,static_cast<std::size_t>((maxDb+60)/5+1));
    }
    out<<"sweep_end=1\n";
}
inline void emitMeasurement(Processor& p,bool linear,const ProbeSettings& s,std::ostream& out=std::cout,const MeasurementRunner* runner=nullptr,int maxDb=0) {
    out<<std::fixed<<std::setprecision(8);
    if(s.reverb){
        if(linear)throw std::invalid_argument("Reverb is an independent mode");
        emitReverb(captureReverb(p,s.spec,s.peak,s.reverbDuration,s.reverbSettle,s.reverbChannel,s.reverbSweepSeconds),out);return;
    }
    if(s.noise){
        if(linear)throw std::invalid_argument("Noise is an independent mode");
        emitNoise(p,s.spec,s.fftSize,s.noiseAverages,s.noiseChannel,s.noiseMode,s.frequency,s.peak,s.noiseSettle,out,runner,maxDb);return;
    }
    if(s.extendedDynamics){
        if(linear)throw std::invalid_argument("Extended dynamics is an independent mode");
        emitDynamicCapture(measureDynamicCapture(p,s.spec,s.frequency,s.lowDb,s.highDb,s.settle,s.hold,s.release,s.dynamicsChannel,s.dynamicsRamp),out);return;
    }
    if(s.scopeCapture){
        if(linear)throw std::invalid_argument("Scope is an independent mode");
        emitScope(captureScope(p,s.spec,s.frequency,s.peak,s.scopeShape,s.scopeCycles,s.scopeChannel),out);return;
    }
    if(s.distortionMap){
        if(linear)throw std::invalid_argument("Distortion map is an independent mode");
        emitDistortionMap(p,s.spec,s.fftSize,s.frequencyStart,s.frequencyStop,s.frequencyDivisions,s.mapLow,s.mapHigh,s.mapStep,s.mapChannel,out,runner);return;
    }
    if(s.spectrogram){
        if(linear)throw std::invalid_argument("Spectrogram is an independent mode");
        emitSpectrogram(measureSpectrogram(p,s.spec,s.peak,s.frequencyStart,s.frequencyStop,s.spectrogramDuration,s.spectrogramFft,s.spectrogramOverlap,s.spectrogramChannel,s.spectrogramExp),out);return;
    }
    if(s.frequencySweep){
        if(linear)throw std::invalid_argument("Frequency sweep is an independent mode");
        emitFrequencySweep(p,s.spec,s.peak,s.fftSize,s.frequencyStart,s.frequencyStop,s.frequencyDivisions,s.frequencyBasis,out,-1,runner);return;
    }
    if(s.stereo){
        if(linear)throw std::invalid_argument("Stereo is an independent measurement mode");
        auto result=s.stereoBroadband?measureStereoBroadband(p,s.spec,s.peak,s.fftSize):measureStereoResponse(p,s.spec,s.peak,s.fftSize);
        out<<std::scientific<<std::setprecision(12)<<"stereo_version=1\nstereo_method="<<(s.stereoBroadband?"direct_broadband":"signed_impulse")<<"\nlatency_samples="<<result.latencySamples<<"\nsample_rate="<<s.spec.sampleRate<<"\n";
        const auto step=s.spec.sampleRate/s.fftSize,upper=std::min(20000.,s.spec.sampleRate/2),lower=std::max(step,20.);
        for(unsigned path=0;path<8;++path){
            std::vector<double> unwrapped(result.paths[path].size());
            double prev=0,accum=0;bool havePhase=false;
            for(std::size_t k=0;k<unwrapped.size();++k){
                auto z=result.paths[path][k];auto angle=std::arg(z)*180/std::numbers::pi;
                if(std::abs(z)<1e-12){havePhase=false;continue;}
                accum=havePhase?accum+std::remainder(angle-prev,360.):angle;
                prev=angle;havePhase=true;unwrapped[k]=accum;
            }
            std::size_t prevBin=0;
            if(lower<=upper)for(int i=0;i<=1600;++i){
                auto bin=static_cast<std::size_t>(std::llround(lower*std::pow(upper/lower,i/1600.)/step));
                if(bin<=prevBin||bin>=unwrapped.size())continue;
                prevBin=bin;auto z=result.paths[path][bin];auto mag=std::abs(z);
                out<<"stereo_point="<<path<<','<<bin*step<<','<<20*std::log10(std::max(1e-12,mag))<<','<<std::arg(z)*180/std::numbers::pi<<','<<unwrapped[bin]<<','<<z.real()<<','<<z.imag()<<','<<(mag>=1e-12?1:0)<<'\n';
            }
        }
        out<<"stereo_end=1\n";return;
    }
    if(!linear){
        if(s.imd){
            if(s.imdSweep||s.imdFrequencySweep||s.imdMap||s.imdPairMap){
                ImdSweepJob job(s,maxDb);
                try{while(!job.advance(p,false,runner)){};}catch(const std::exception& e){out<<job.output(false)<<"imd_error="<<e.what()<<'\n'<<std::flush;throw;}
                out<<job.output(true);return;
            }
            auto r=measureImd(p,s.spec,s.imdLow,s.imdHigh,s.imdRatio,s.peak,s.fftSize);
            emitImdSummary(r,s,out);out<<"imd_end=1\n";return;
        }
        if(s.performance){
            auto r=measurePerformance(p,s.spec,s.peak);
            out<<"performance_version=1\nlatency_samples="<<r.latencySamples<<"\nprepare_ms="<<r.prepareMs
               <<"\nmean_us="<<r.meanUs<<"\np95_us="<<r.p95Us<<"\nmax_us="<<r.maxUs
               <<"\ndeadline_percent="<<r.deadlinePercent<<"\nrealtime_factor="<<r.realtimeFactor
               <<"\nsample_rate="<<s.spec.sampleRate<<"\nblock_budget_us="<<1e6*s.spec.blockSize/s.spec.sampleRate<<'\n';
            for(std::size_t i=0;i<r.blockUs.size();++i)out<<"perf_block="<<i+1<<','<<r.blockUs[i]<<'\n';
            out<<"performance_end=1\n";return;
        }
        if(s.hammerstein){
            auto r=measureHammerstein(p,s.spec,s.peak,s.fftSize);
            out<<"hammerstein_version=1\nlatency_samples="<<r.latencySamples<<"\nsample_rate="<<s.spec.sampleRate
               <<"\nvalidation_residual_ratio="<<r.validationResidualRatio<<'\n';
            for(auto& q:r.points)out<<"kernel="<<q.order<<','<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<'\n';
            out<<"hammerstein_end=1\n";return;
        }
        if(s.dynamics){
            auto r=measureDynamics(p,s.spec,s.frequency,s.lowDb,s.highDb,s.settle,s.hold,s.release);
            out<<"dynamics_version=1\nfrequency_hz="<<r.actualHz<<"\nlatency_samples="<<r.latencySamples
                <<"\nattack_ms="<<r.attackMs<<"\nrelease_ms="<<r.releaseMs<<"\nbaseline_gain_db="<<r.baselineGainDb
                <<"\nhigh_gain_db="<<r.highGainDb<<"\nrecovered_gain_db="<<r.recoveredGainDb<<'\n';
            for(auto& q:r.curve)out<<"curve="<<q.inputDb<<','<<q.outputDb<<','<<q.gainDb<<'\n';
            for(auto& q:r.envelope)out<<"envelope="<<q.ms<<','<<q.inputDb<<','<<q.outputDb<<','<<q.gainDb<<'\n';
            out<<"dynamics_end=1\n";return;
        }
        if(s.sweep){emitLevelSweep(p,s,out,maxDb,runner);return;}
        AliasResult alias;
        if(s.aliasing)alias=measureAliasing(p,s.spec,s.frequency,s.peak,s.fftSize);
        auto r=s.aliasing?std::move(alias.measured):measureHarmonics(p,s.spec,s.frequency,s.peak,s.fftSize);
        emitToneRecord(r,s.aliasing?&alias:nullptr,out);
        return;
    }
    auto r=s.broadband?measureBroadbandResponse(p,s.spec,s.peak):s.steady?measureSteadyResponse(p,s.spec,s.peak):measureResponse(p,s.spec,s.peak,s.fftSize);
    emitResponse(r,s,out);
}
}
