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
struct ProbeSettings { ProcessSpec spec{}; std::size_t fftSize=65536; double peak=0.5; double frequency=1000; bool sweep=false; bool dynamics=false; bool aliasing=false; bool performance=false; bool hammerstein=false; bool steady=false; bool broadband=false; double lowDb=-36, highDb=-6, settle=1, hold=1, release=2; };
inline ProbeSettings parseSettings(const std::vector<std::string>& args) {
    if(args.empty())return {};
    if(args.size()<4||(args.size()>6&&args.size()!=11))throw std::invalid_argument("Expected sample_rate block_size fft_size input_dbfs [frequency_hz] [sweep|dynamics [low high settle hold release]]");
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
    if(args.size()>=6&&args[5]!="sweep"&&args[5]!="dynamics"&&args[5]!="aliasing"&&args[5]!="performance"&&args[5]!="hammerstein"&&args[5]!="steady"&&args[5]!="broadband")throw std::invalid_argument("Unknown measurement option");
    ProbeSettings s{{rate,integer(args[1],65536)},integer(args[2],1048576),std::pow(10.0,db/20),hz};
    s.sweep=args.size()>=6&&args[5]=="sweep";s.dynamics=args.size()>=6&&args[5]=="dynamics";
    s.aliasing=args.size()>=6&&args[5]=="aliasing";
    s.performance=args.size()>=6&&args[5]=="performance";s.hammerstein=args.size()>=6&&args[5]=="hammerstein";s.steady=args.size()>=6&&args[5]=="steady";s.broadband=args.size()>=6&&args[5]=="broadband";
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
inline void emitMeasurement(Processor& p,bool linear,const ProbeSettings& s,std::ostream& out=std::cout) {
    out<<std::fixed<<std::setprecision(8);
    if(!linear){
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
        if(s.sweep){
            out<<"sweep_version=1\n";
            for(int db=-60;db<=0;db+=5){
                auto r=measureHarmonics(p,s.spec,s.frequency,std::pow(10.0,db/20.0),s.fftSize);
                out<<"sweep="<<db<<','<<r.tone.thdRatio<<','<<r.thdnRatio<<','<<r.tone.gainDb<<'\n';
            }
            out<<"sweep_end=1\n";return;
        }
        AliasResult alias;
        if(s.aliasing)alias=measureAliasing(p,s.spec,s.frequency,s.peak,s.fftSize);
        auto r=s.aliasing?std::move(alias.measured):measureHarmonics(p,s.spec,s.frequency,s.peak,s.fftSize);
        out<<"frequency_hz="<<r.tone.frequencyHz<<"\ngain_db="<<r.tone.gainDb
                 <<"\nthd_ratio="<<r.tone.thdRatio<<"\nthdn_ratio="<<r.thdnRatio
                 <<"\nresidual_ratio="<<r.residualRatio<<"\ndc="<<r.dc
                 <<"\nlatency_samples="<<r.tone.latencySamples<<"\ntone_version=1\n";
        for(auto& h:r.harmonics)out<<"harmonic="<<h.order<<','<<h.hz<<','<<h.dbfs<<','<<h.dbc<<'\n';
        for(auto& q:r.spectrum)out<<"spectrum="<<q.hz<<','<<q.dbfs<<'\n';
        for(auto& q:r.waveform)out<<"wave="<<q.milliseconds<<','<<q.input<<','<<q.output<<'\n';
        if(s.aliasing){
            out<<"alias_version=1\nalias_ratio="<<alias.candidateRatio<<"\nalias_ambiguous="<<alias.ambiguousCount<<'\n';
            for(auto& q:alias.candidates)out<<"alias="<<q.order<<','<<q.originalHz<<','<<q.foldedHz<<','<<q.dbc<<'\n';
            out<<"alias_end=1\n";
        }
        out<<"tone_end=1\n";
        return;
    }
    auto r=s.broadband?measureBroadbandResponse(p,s.spec,s.peak):s.steady?measureSteadyResponse(p,s.spec,s.peak):measureResponse(p,s.spec,s.peak,s.fftSize);
    emitResponse(r,s,out);
}
}
