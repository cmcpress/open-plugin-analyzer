// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include "opa/null_test.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>
namespace opa {
// Versioned protocol. A single reset before each probe; never reset between events.
struct TransientEvent {std::string label;std::size_t start,frames;double peakDb;};
struct TransientProbe {
    std::size_t period=0,activeFrames=0,latency=0;
    std::vector<TransientEvent> events;
    std::vector<double> input,output,rightInput,rightOutput;
};
inline TransientProbe makeTransientHistory(ProcessSpec spec,bool broadband){
    TransientProbe r;
    r.period=std::max<std::size_t>(8,std::llround(spec.sampleRate/4000.));
    constexpr auto tau=2*std::numbers::pi_v<double>;
    auto add=[&](std::string label,double db,double ms){
        // Integral carrier cycles, including at non-integer-kHz rates.
        auto count=r.period*std::max<std::size_t>(1,std::llround(ms*spec.sampleRate/(1000*r.period)));
        auto start=r.input.size();
        r.events.push_back({std::move(label),start,count,db});
        auto scale=std::pow(10.,db/20);
        for(std::size_t i=0;i<count;++i){
            double x=std::sin(tau*(i%r.period)/r.period);
            if(broadband){
                double t=i/spec.sampleRate;
                x=.35*std::sin(tau*73*t)+.25*std::sin(tau*317*t)+.18*std::sin(tau*std::min(1193.,spec.sampleRate*.15)*t)
                    +.13*std::sin(tau*std::min(3797.,spec.sampleRate*.25)*t)+.09*std::sin(tau*std::min(7603.,spec.sampleRate*.4)*t);
                if(db>-48)x*=.25+.75*std::exp(-t/.008);
            }
            r.input.push_back(static_cast<float>(scale*x));
        }
    };
    add("baseline",-48,1000);
    for(double db:{-18.,-6.,-1.}){
        add("level_step",db,100);add("recovery",-48,150);
    }
    for(double ms:{1.,5.,20.,100.,500.}){
        add("duration_burst",-6,ms);add("recovery",-48,100);
    }
    // Identical test bursts, preceded by identical conditioning bursts but different gaps.
    for(double gap:{5.,20.,100.,500.}){
        add("precondition",-48,300);add("conditioning_burst",-1,100);
        add("gap",-48,gap);add("history_burst",-6,20);
    }
    add("long_step",-6,500);add("long_recovery",-48,3000);
    r.activeFrames=r.input.size();
    return r;
}
inline TransientProbe cachedTransientHistory(ProcessSpec spec,bool broadband){
    struct Cache {double rate=0;TransientProbe probes[2];};
    static thread_local Cache cache;
    if(cache.rate!=spec.sampleRate){cache=Cache{};cache.rate=spec.sampleRate;}
    auto& entry=cache.probes[broadband?1:0];
    if(entry.input.empty())entry=makeTransientHistory(spec,broadband);
    return entry;
}
inline void renderTransientHistory(Processor& p,ProcessSpec spec,TransientProbe& r){
    p.prepare(spec);p.reset();r.latency=p.latency();
    if(r.latency>static_cast<std::size_t>(spec.sampleRate*10))throw std::runtime_error("Transient history latency exceeds 10 seconds");
    auto frames=((r.activeFrames+r.latency+spec.blockSize-1)/spec.blockSize)*spec.blockSize;
    if(frames>maxNullSamples)throw std::runtime_error("Transient history exceeds WAV frame limit");
    r.input.resize(frames,0);r.output=r.input;
    if(p.supportsStereo()){r.rightInput=r.input;r.rightOutput=r.input;}
    for(std::size_t i=0;i<frames;i+=spec.blockSize){
        auto left=std::span<double>(r.output).subspan(i,spec.blockSize);
        if(r.rightOutput.empty())p.process(left);
        else p.processStereo(left,std::span<double>(r.rightOutput).subspan(i,spec.blockSize));
    }
    if(p.latency()!=r.latency)throw std::runtime_error("Latency changed during transient history");
    for(auto* channel:{&r.output,&r.rightOutput})for(auto& x:*channel){
        if(!std::isfinite(x)||!std::isfinite(static_cast<float>(x)))throw std::runtime_error("Nonfinite transient history output");
        x=static_cast<float>(x);
    }
}
// Coherent one-cycle fundamental RMS amplitude ratio, with reported latency only.
// Not a fitted time constant or an assertion of instantaneous gain.
inline double transientCycleGain(const TransientProbe& p,std::size_t start,const std::vector<double>& output){
    constexpr auto tau=2*std::numbers::pi_v<double>;
    double is=0,ic=0,os=0,oc=0;
    for(std::size_t i=0;i<p.period;++i){
        const auto s=std::sin(tau*i/p.period),c=std::cos(tau*i/p.period);
        auto x=p.input[start+i],y=output[start+i+p.latency];
        is+=x*s;ic+=x*c;os+=y*s;oc+=y*c;
    }
    return 20*std::log10(std::max(1e-15,std::hypot(os,oc))/std::max(1e-15,std::hypot(is,ic)));
}
}
