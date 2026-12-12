// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include <cmath>
#include <numbers>
#include <algorithm>
#include <utility>
#include <vector>
#include <iostream>
#include <stdexcept>
class Delay final : public opa::Processor {
    std::vector<double> ring=std::vector<double>(17);std::size_t i=0;
public:
    void prepare(opa::ProcessSpec)override{}
    void reset()override{std::fill(ring.begin(),ring.end(),0.0);i=0;}
    void process(std::span<double> b)override{for(auto& x:b){std::swap(x,ring[i]);i=(i+1)%ring.size();}}
    std::size_t latency()const override{return ring.size();}
};
class OnePole final : public opa::Processor {
    double z=0;
public:
    void prepare(opa::ProcessSpec)override{}
    void reset()override{z=0;}
    void process(std::span<double> b)override{for(auto& x:b){z=0.25*x+0.75*z;x=z;}}
    std::size_t latency()const override{return 0;}
};
class SettlingEQ final:public opa::Processor {
    int count=0;double z=0;
public:
    void prepare(opa::ProcessSpec)override{}
    void reset()override{count=0;z=0;}
    void process(std::span<double> b)override{for(auto& x:b){if(std::abs(x)>1e-5)++count;else if(count<64)count=0;double y=x;if(count>=64)y=x+.8*z;z=x;x=y;}}
    std::size_t latency()const override{return 0;}
};
class Quadratic final:public opa::Processor{
public:
    void prepare(opa::ProcessSpec)override{}
    void reset()override{}
    void process(std::span<double> b)override{for(auto& x:b)x=x+x*x;}
    std::size_t latency()const override{return 0;}
};
class Cubic final:public opa::Processor {
public:
    void prepare(opa::ProcessSpec)override{}
    void reset()override{}
    void process(std::span<double> b)override{for(auto& x:b)x=x*x*x+0.02;}
    std::size_t latency()const override{return 0;}
};
static void near(double a,double b,double tol){if(!std::isfinite(a)||std::abs(a-b)>tol)throw std::runtime_error("response accuracy");}
int main() {
    try {
        for(auto block:{1u,127u,512u,1024u}) {
            opa::ReferenceGain p(0.5);
            auto r=opa::measureTone(p,{48000,block},1000,0.5,4096);
            if(std::abs(r.gainDb-20*std::log10(0.5))>1e-9||r.thdRatio>1e-10||r.latencySamples!=0)
                throw std::runtime_error("reference gain measurement");
        }
        opa::ReferenceGain p(1);
        bool rejected=false;
        try {opa::measureTone(p,{48000,0},1000,0.5);} catch(const std::invalid_argument&) {rejected=true;}
        if(!rejected) throw std::runtime_error("invalid block size accepted");
        auto gain=opa::measureResponse(p,{48000,127},0.1,4096);
        near(gain.points[80].db,0,1e-9);near(gain.points[80].phaseDegrees,0,1e-9);
        Delay d;auto delay=opa::measureResponse(d,{48000,127},0.5,4096);
        if(delay.latencySamples!=17)throw std::runtime_error("delay latency");
        for(auto k:{1,80,1000,2047}){
            near(delay.points[k].db,0,1e-8);
            near(delay.points[k].unwrappedDegrees,-360.0*17*k/4096,1e-7);
        }
        OnePole lp;auto lowpass=opa::measureResponse(lp,{48000,512},0.1,4096);
        for(auto k:{1,80,1000,2047}){
            auto w=2*std::numbers::pi*k/4096;
            near(lowpass.points[k].db,20*std::log10(0.25/std::hypot(1-0.75*std::cos(w),0.75*std::sin(w))),1e-8);
            near(lowpass.points[k].phaseDegrees,-std::atan2(0.75*std::sin(w),1-0.75*std::cos(w))*180/std::numbers::pi,1e-8);
        }
        SettlingEQ settling;
        auto impulse=opa::measureResponse(settling,{48000,512},.1,4096);
        near(impulse.points[100].db,0,1e-7);
        auto steady=opa::measureSteadyResponse(settling,{48000,512},.1);
        if(steady.points.size()<150)throw std::runtime_error("Insufficient stepped sine points");
        for(auto& q:steady.points){auto w=2*std::numbers::pi*q.hz/48000;near(q.db,20*std::log10(std::hypot(1+.8*std::cos(w),.8*std::sin(w))),1e-6);}
        auto delayed=opa::measureSteadyResponse(d,{48000,127},.1);
        for(auto& q:delayed.points){near(q.db,0,1e-7);near(q.unwrappedDegrees,-360*q.hz*17/48000,1e-6);}
        auto broad=opa::measureBroadbandResponse(lp,{48000,127},.1);
        for(auto& q:broad.points){auto w=2*std::numbers::pi*q.hz/48000;near(q.db,20*std::log10(.25/std::hypot(1-.75*std::cos(w),.75*std::sin(w))),1e-7);}
        auto broadDelay=opa::measureBroadbandResponse(d,{48000,127},.1);
        for(auto& q:broadDelay.points){near(q.db,0,1e-7);near(q.unwrappedDegrees,-360*q.hz*17/48000,1e-6);}
        // Coherent, non-colliding bins 73 and 431. With A=B=.2,
        // quadratic sum/difference amplitudes are AB, cubic IM3 is 3A^2B/4.
        constexpr double f1=48000.*73/4096,f2=48000.*431/4096;
        Quadratic quadratic;auto q=opa::measureImd(quadratic,{48000,127},f1,f2,1,.4,4096);
        near(q.ratio2,.2,1e-9);near(q.ratio3,0,1e-9);
        opa::ReferenceGain linear(1);auto clean=opa::measureImd(linear,{48000,127},f1,f2,1,.4,4096);
        near(clean.total,0,1e-9);
        Cubic cubic;auto intermod=opa::measureImd(cubic,{48000,127},f1,f2,1,.4,4096);
        for(auto& x:intermod.products)if(x.order==3&&x.m==2&&x.n==-1)near(x.dbfs,20*std::log10(.006),1e-7);
        auto h=opa::measureHarmonics(cubic,{48000,127},1000,0.5,4096);
        near(h.tone.thdRatio,1.0/3,1e-9);near(h.thdnRatio,1.0/3,1e-9);
        near(h.residualRatio,0,1e-9);near(h.dc,0.02,1e-10);
        if(h.harmonics.size()<3||h.spectrum.empty()||h.waveform.empty())throw std::runtime_error("Missing tone data");
        near(h.harmonics[2].dbc,20*std::log10(1.0/3),1e-8);
        for(auto& q:h.waveform)near(q.output,q.input*q.input*q.input+0.02,1e-10);
        auto dh=opa::measureHarmonics(d,{48000,512},1000,0.5,4096);
        for(auto& q:dh.waveform)near(q.input,q.output,1e-10);
        auto high=opa::measureHarmonics(p,{48000,512},20000,0.5,4096);
        if(high.harmonics.size()!=1)throw std::runtime_error("Unexpected out-of-band harmonic");
        near(high.thdnRatio,0,1e-9);
        std::cout<<"Processor checks passed\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}
