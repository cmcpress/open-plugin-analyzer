// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>
#include <ostream>
#include <iomanip>
namespace opa {
struct ScopeCapture {
    double rate=0,hz=0,peak=0;
    int shape=0,cycles=0,channel=0;
    std::size_t period=0,latency=0;
    std::vector<double> input,output;
};
inline ScopeCapture captureScope(Processor& p,ProcessSpec spec,double hz,double peak,int shape,int cycles,int channel){
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       !spec.blockSize||spec.blockSize>65536||!std::isfinite(hz)||hz<1||hz>=spec.sampleRate/2||
       !std::isfinite(peak)||peak<=0||peak>1||shape<0||shape>3||cycles<1||cycles>8||channel<0||channel>4)
        throw std::invalid_argument("Invalid scope settings");
    auto period=static_cast<std::size_t>(std::llround(spec.sampleRate/hz));
    if(period<3||period>131072/static_cast<std::size_t>(cycles))throw std::invalid_argument("Scope period or sample count unavailable; change frequency or cycles");
    ScopeCapture result;result.rate=spec.sampleRate;result.hz=spec.sampleRate/period;result.peak=peak;result.shape=shape;result.cycles=cycles;result.channel=channel;result.period=period;
    // Periodic band-limited Fourier series; exclude Nyquist, cap at 128 terms.
    auto orders=shape==0?std::size_t(1):std::min<std::size_t>(128,(period-1)/2);
    std::vector<double> signal(period);
    double max=0;
    for(std::size_t i=0;i<period;++i){
        auto phase=2*std::numbers::pi*i/period;double v=0;
        for(std::size_t k=1;k<=orders;++k){
            if((shape==1||shape==2)&&k%2==0)continue;
            double weight=shape==1?((k%4==1?1.:-1.)/(double(k)*k)):1./k;
            v+=weight*std::sin(k*phase);
        }
        signal[i]=v;max=std::max(max,std::abs(v));
    }
    if(max<=0)throw std::runtime_error("Empty scope signal");
    for(auto& v:signal)v*=peak/max;
    p.prepare(spec);if(channel&&!p.supportsStereo())throw std::runtime_error("Scope channel requires stereo input/output");
    p.reset();result.latency=p.latency();if(result.latency>spec.sampleRate*10)throw std::runtime_error("Excessive scope latency");
    auto warm=((static_cast<std::size_t>(std::ceil(spec.sampleRate))+period-1)/period)*period;
    auto count=period*static_cast<std::size_t>(cycles);
    result.input.resize(count);result.output.resize(count);
    for(std::size_t i=0;i<count;++i)result.input[i]=signal[i%period];
    std::vector<double> l(spec.blockSize),r(spec.blockSize);
    // Continue the periodic stimulus through the capture and reported latency.
    for(std::size_t offset=0;offset<warm+result.latency+count;){
        auto n=std::min(spec.blockSize,warm+result.latency+count-offset);
        for(std::size_t j=0;j<n;++j){auto x=signal[(offset+j)%period];l[j]=channel==2?0.:x;r[j]=channel==1?0.:channel==4?-x:x;}
        if(channel)p.processStereo({l.data(),n},{r.data(),n});else p.process({l.data(),n});
        for(std::size_t j=0;j<n;++j){
            auto y=channel==2?r[j]:channel==3?(l[j]+r[j])*.5:channel==4?(l[j]-r[j])*.5:l[j];
            if(!std::isfinite(y))throw std::runtime_error("Non-finite scope output");
            if(offset+j>=warm+result.latency)result.output[offset+j-warm-result.latency]=y;
        }
        offset+=n;
    }
    if(p.latency()!=result.latency)throw std::runtime_error("Plugin latency changed during scope capture");
    return result;
}
inline void emitScope(const ScopeCapture& s,std::ostream& out){
    out<<std::scientific<<std::setprecision(15)<<"scope_version=1\nsample_rate="<<s.rate<<"\nfrequency_hz="<<s.hz<<"\nlatency_samples="<<s.latency
        <<"\nscope_shape="<<s.shape<<"\nscope_cycles="<<s.cycles<<"\nscope_channel="<<s.channel<<"\nscope_period_samples="<<s.period<<"\nscope_samples="<<s.input.size()<<"\nscope_peak="<<s.peak<<"\n";
    for(std::size_t i=0;i<s.input.size();++i)out<<"scope_sample="<<i<<','<<1000*i/s.rate<<','<<s.input[i]<<','<<s.output[i]<<'\n';
    out<<"scope_end=1\n";
}
}
