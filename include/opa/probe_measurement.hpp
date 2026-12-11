// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
namespace opa {
struct ProbeSettings { ProcessSpec spec{}; std::size_t fftSize=65536; double peak=0.5; };
inline ProbeSettings parseSettings(const std::vector<std::string>& args) {
    if(args.empty())return {};
    if(args.size()!=4)throw std::invalid_argument("Expected sample_rate block_size fft_size input_dbfs");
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
    return {{rate,integer(args[1],65536)},integer(args[2],1048576),std::pow(10.0,db/20)};
}
inline void emitMeasurement(Processor& p,bool linear,const ProbeSettings& s) {
    std::cout<<std::fixed<<std::setprecision(8);
    if(!linear){
        auto r=measureTone(p,s.spec,1000,s.peak,s.fftSize);
        std::cout<<"frequency_hz="<<r.frequencyHz<<"\ngain_db="<<r.gainDb
                 <<"\nthd_ratio="<<r.thdRatio<<"\nlatency_samples="<<r.latencySamples<<"\n";
        return;
    }
    auto r=measureResponse(p,s.spec,s.peak,s.fftSize);
    std::cout<<"response_version=1\nlatency_samples="<<r.latencySamples<<"\nsample_rate="<<s.spec.sampleRate<<"\n";
    // Publish actual FFT bins, logarithmically selected to bound IPC size.
    auto step=s.spec.sampleRate/s.fftSize;
    auto upper=std::min(20000.0,s.spec.sampleRate/2);
    auto lower=std::max(step,20.0);
    std::size_t prev=0;
    if(lower<=upper) for(int i=0;i<=1600;++i){
        auto hz=lower*std::pow(upper/lower,i/1600.0);
        auto bin=static_cast<std::size_t>(std::llround(hz/step));
        if(bin<=prev||bin>=r.points.size())continue;
        prev=bin;auto& q=r.points[bin];
        std::cout<<"point="<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<','<<q.unwrappedDegrees<<'\n';
    }
    std::cout<<"response_end=1\n";
}
}
