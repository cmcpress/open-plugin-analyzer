// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/dynamics_extended.hpp"
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <algorithm>
#include <vector>
// Analytic reference fixture: recover the amplitude of the known 1 kHz
// sine, then smooth a hard-knee gain law in dB. Not a general compressor.
class ReferenceCompressor final:public opa::Processor {
    double rate=48000,gain=0,target=0;
    std::size_t expectedBlock=0; double attackTime=.020,releaseTime=.080;
    std::size_t index=0,period=48;
public:
    explicit ReferenceCompressor(double a=.020,double r=.080):attackTime(a),releaseTime(r){}
    void prepare(opa::ProcessSpec s)override{expectedBlock=s.blockSize;rate=s.sampleRate;period=static_cast<std::size_t>(std::llround(rate/1000));}
    void reset()override{index=0;gain=target=0;}
    void process(std::span<double> block)override{
        if(block.size()!=expectedBlock)throw std::runtime_error("Compressor received partial block");
        for(auto& x:block){
            auto sine=std::sin(2*std::numbers::pi*(index%period)/period);
            if(std::abs(sine)>1e-6){
                auto db=20*std::log10(std::max(1e-12,std::abs(x/sine)));
                target=-0.75*std::max(0.,db+18);
            }
            auto tau=target<gain?attackTime:releaseTime;
            gain=target+(gain-target)*std::exp(-1/(rate*tau));
            x*=std::pow(10.,gain/20);++index;
        }
    }
    std::size_t latency()const override{return 0;}
};
class Delay final:public opa::Processor{
    std::vector<double> ring=std::vector<double>(17);std::size_t pos=0;
public:
    void prepare(opa::ProcessSpec)override{}
    void reset()override{std::fill(ring.begin(),ring.end(),0.0);pos=0;}
    void process(std::span<double> block)override{for(auto& x:block){std::swap(x,ring[pos]);pos=(pos+1)%ring.size();}}
    std::size_t latency()const override{return 17;}
};
static void near(double a,double b,double tolerance,const char* label){
    if(!std::isfinite(a)||std::abs(a-b)>tolerance)throw std::runtime_error(label);
}
int main(){
    try{
        opa::ReferenceGain g(0.5);
        auto r=opa::measureDynamics(g,{48000,127},1000,-36,-6,.1,.1,.2);
        if(r.curve.size()!=31||r.envelope.empty()||r.attackMs!=-1||r.releaseMs!=-1)
            throw std::runtime_error("constant gain dynamics");
        for(auto& q:r.curve)near(q.gainDb,20*std::log10(.5),1e-8,"gain");
        Delay d;auto delayed=opa::measureDynamics(d,{48000,127},1000,-36,-6,.1,.1,.2);
        if(delayed.latencySamples!=17)throw std::runtime_error("latency");
        for(auto& q:delayed.envelope)near(q.gainDb,0,1e-8,"aligned delay gain");
        ReferenceCompressor c;
        auto comp=opa::measureDynamics(c,{48000,127},1000,-36,-6,.5,.5,1);
        near(comp.curve[21].outputDb,-18,1e-6,"threshold");
        near(comp.curve.back().outputDb,-13.5,.001,"4:1 ratio");
        near(comp.highGainDb,-9,.001,"high gain");
        near(comp.attackMs,20,2,"attack");
        near(comp.releaseMs,80,3,"release");
        auto extended=opa::measureDynamicCapture(c,{48000,512},1000,-36,-6,.5,.5,1,0,false);
        near(extended.attack,20,2,"extended attack");
        near(extended.release,80,3,"extended release");
        // A fast ramp can disagree or fit an artificial soft knee even though
        // the actual compressor has a hard knee. Settled measurement must
        // recover the known curve instead, at a non-power-of-two block size.
        ReferenceCompressor slow(.040,.300);
        auto fast=opa::measureDynamicCapture(slow,{48000,127},1000,-60,0,.25,1,1,0,true);
        auto settled=opa::measureStaticCompression(slow,{48000,127},1000);
        if(!settled.allSettled||!settled.fit.valid||settled.points.size()!=122)throw std::runtime_error("Missing settled fit");
        near(settled.fit.threshold,-18,.51,"static threshold");
        near(settled.fit.ratio,4,.12,"static ratio");
        near(settled.fit.knee,0,1.01,"static knee");
        if(settled.fit.branchDifference>.15||settled.fit.error>.1)throw std::runtime_error("Static fit residual");
        if(fast.fit.valid&&std::abs(fast.fit.knee)<1&&std::abs(fast.fit.ratio-4)<.12)
            throw std::runtime_error("Fast ramp did not reproduce misleading static fit");
        auto noComp=opa::measureStaticCompression(g,{48000,512},1000);
        if(!noComp.allSettled||noComp.fit.valid)throw std::runtime_error("Constant gain received compressor fit");
        ReferenceCompressor verySlow(4.,4.);
        auto shortStep=opa::measureDynamicCapture(verySlow,{48000,127},1000,-36,-6,.5,.5,1,0,false);
        if(shortStep.heldSettled||shortStep.attack>=0||shortStep.release>=0)throw std::runtime_error("Unsettled timing reported");
        auto unsettled=opa::measureStaticCompression(verySlow,{48000,512},1000);
        if(unsettled.fit.valid||unsettled.allSettled)throw std::runtime_error("Slow compressor received settled fit");
        std::cout<<"Static compressor threshold / ratio / knee: "<<settled.fit.threshold<<" / "<<settled.fit.ratio<<" / "<<settled.fit.knee<<"\n";
        std::cout<<"Dynamics accuracy passed: "<<comp.attackMs<<" / "<<comp.releaseMs<<" ms\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}

