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
        auto measuredRatio=opa::effectiveCompressionCurve(settled);
        if(measuredRatio.size()!=60)throw std::runtime_error("Effective ratio interval count");
        for(const auto& q:measuredRatio){
            if(!q.ratioValid||!q.slopeValid)throw std::runtime_error("Settled reference ratio invalid");
            near(q.high-q.low,1.,1e-13,"Ratio interval width");
            near(q.mid,(q.low+q.high)*.5,1e-13,"Ratio interval midpoint");
            near(q.ratio,q.high<=-18?1.:4.,.18,"Measured hard-knee local ratio");
        }
        auto noComp=opa::measureStaticCompression(g,{48000,512},1000);
        if(!noComp.allSettled||noComp.fit.valid)throw std::runtime_error("Constant gain received compressor fit");
        for(const auto& q:opa::effectiveCompressionCurve(noComp)){
            if(!q.ratioValid)throw std::runtime_error("Constant gain local ratio invalid");
            near(q.ratio,1.,1e-8,"Constant gain local ratio");
        }
        auto gainRegression=opa::effectiveCompressionRegression(noComp);
        if(gainRegression.size()!=61||gainRegression.front().count!=3||gainRegression[1].count!=4||
           gainRegression[2].count!=5||gainRegression.back().count!=3)throw std::runtime_error("Regression window edges");
        for(const auto& q:gainRegression){
            if(!q.ratioValid)throw std::runtime_error("Gain regression invalid");
            near(q.ratio,1.,1e-8,"Gain local regression");
            near(q.upRmse,0.,1e-8,"Gain regression residual");
        }
        for(const auto& q:opa::effectiveCompressionRegression(settled)){
            if(q.high<=-18)near(q.ratio,1.,.05,"Measured regression below knee");
            if(q.low>=-18)near(q.ratio,4.,.15,"Measured regression above knee");
        }
        // Same static engine, caller-specified range and dwell. A gain stage
        // stops early in adaptive mode and runs to the cap in fixed mode.
        opa::StaticObservation shortPolicy{-30,-18,3,.3,1.2,.02,true};
        std::size_t progressed=0;
        auto quick=opa::measureStaticCompression(g,{48000,127},1000,shortPolicy,[&](auto done,auto total){
            if(total!=10||done!=++progressed)throw std::runtime_error("Static plateau progress");
        });
        if(progressed!=10||quick.points.size()!=10||!quick.allSettled)throw std::runtime_error("Custom static grid");
        near(quick.points.front().input,-30,1e-12,"Custom low");
        near(quick.points[4].input,-18,1e-12,"Custom high");
        for(const auto& q:quick.points)if(q.termination!=0||q.observationWindows!=quick.minWindows||q.observationWindows>=quick.maxWindows)
            throw std::runtime_error("Adaptive early termination");
        shortPolicy.adaptive=false;
        auto fixed=opa::measureStaticCompression(g,{48000,127},1000,shortPolicy);
        for(const auto& q:fixed.points)if(q.termination!=2||q.observationWindows!=fixed.maxWindows||!q.settled)
            throw std::runtime_error("Fixed dwell termination");
        auto delayedStatic=opa::measureStaticCompression(d,{48000,127},1000,shortPolicy);
        if(delayedStatic.latencyWindows!=1||delayedStatic.points.front().dwell<=fixed.points.front().dwell)
            throw std::runtime_error("Reported latency not accounted for");
        // A measurable slow transition exhausts a short budget but resolves
        // with a longer adaptive dwell. This tests actual extension, not an
        // artificial success flag or a fitted estimate.
        ReferenceCompressor slowPlateau(.35,.35);
        opa::StaticObservation budget{-18,-12,3,.3,.4,.02,true};
        auto unresolved=opa::measureStaticCompression(slowPlateau,{48000,127},1000,budget);
        if(unresolved.allSettled||std::none_of(unresolved.points.begin(),unresolved.points.end(),[](auto q){return q.termination==1&&!q.settled;}))
            throw std::runtime_error("Short static cap should leave unresolved points");
        budget.maxSeconds=6.;
        auto resolved=opa::measureStaticCompression(slowPlateau,{48000,127},1000,budget);
        if(!resolved.allSettled||std::none_of(resolved.points.begin(),resolved.points.end(),[&](auto q){return q.observationWindows>resolved.minWindows;}))
            throw std::runtime_error("Adaptive static extension did not settle");
        for(const auto& q:opa::effectiveCompressionCurve(resolved))near(q.ratio,4.,.2,"Extended static effective ratio");
        budget.maxSeconds=.4;budget.adaptive=false;
        auto fixedUnresolved=opa::measureStaticCompression(slowPlateau,{48000,127},1000,budget);
        if(std::none_of(fixedUnresolved.points.begin(),fixedUnresolved.points.end(),[](auto q){return q.termination==3&&!q.settled;}))
            throw std::runtime_error("Fixed dwell should retain unresolved points");
        auto extendedStep=opa::measureDynamicCapture(slowPlateau,{48000,127},1000,-30,-6,1,4,4,0,false,.03);
        if(!extendedStep.heldSettled||!extendedStep.recoveredSettled||extendedStep.attack<0||extendedStep.release<0||
            extendedStep.attackStatus!=0||extendedStep.releaseStatus!=0||extendedStep.stabilityTolerance!=.03||extendedStep.heldDrift>.03||extendedStep.recoveredDrift>.03)
            throw std::runtime_error("Custom step observation");
        near(extendedStep.attack,350,8,"Custom attack");
        near(extendedStep.release,350,8,"Custom release");
        // Analytic soft knee: differential ratio must change across the
        // knee, without reducing the curve to a single fitted number.
        auto synthetic=[](const auto& law){
            opa::StaticCompression r;
            for(int direction=1;direction<=2;++direction)
                for(int i=0;i<=60;++i){
                    const double x=direction==1?-60.+i:-double(i),y=law(x);
                    r.points.push_back({direction,x,y,y-x,.5,0.,true});
                }
            return r;
        };
        auto softKnee=synthetic([](double x){const auto q=x+18.;
            return x-.75*(q<=-4?0.:q>=4?q:(q+4)*(q+4)/16.);});
        auto soft=opa::effectiveCompressionCurve(softKnee);
        for(const auto& q:soft){
            auto expected=1./(1.-.75*std::clamp((q.mid+22.)/8.,0.,1.));
            if(!q.ratioValid)throw std::runtime_error("Soft knee ratio invalid");
            near(q.ratio,expected,1e-10,"Soft-knee local ratio");
        }
        for(const auto& q:opa::effectiveCompressionCurve(synthetic([](double x){return 2*x;})))
            near(q.ratio,.5,1e-10,"Expander ratio");
        auto verifyInvalid=[&](opa::StaticCompression curve,opa::EffectiveRatioStatus reason,bool slopeValid){
            auto result=opa::effectiveCompressionCurve(curve);
            if(result.empty()||result.front().status!=reason||result.front().ratioValid||result.front().ratio!=0||result.front().slopeValid!=slopeValid)
                throw std::runtime_error("Invalid effective compression status");
        };
        auto linear=synthetic([](double x){return x;});
        // Independent noisy analytic fit: the five-point OLS slope is
        // unchanged for symmetric +/- perturbations; RMSE exposes them.
        auto noisy=synthetic([](double x){return x*.5;});
        for(auto& q:noisy.points)if(q.input==-32||q.input==-28)q.output+=.04;
        auto noisyWindow=opa::effectiveCompressionRegression(noisy)[30];
        near(noisyWindow.ratio,2.,1e-10,"Symmetric noise regression ratio");
        near(noisyWindow.upRmse,std::sqrt(.000384),1e-10,"Noise regression residual");
        auto notSettled=linear;notSettled.points[0].settled=false;
        verifyInvalid(notSettled,opa::EffectiveRatioStatus::unsettled,false);
        auto invalidWindow=opa::effectiveCompressionRegression(notSettled);
        if(invalidWindow.front().ratioValid||invalidWindow.front().status!=opa::EffectiveRatioStatus::unsettled||
           !invalidWindow[3].ratioValid)throw std::runtime_error("Regression local validity window");
        if(!opa::effectiveCompressionCurve(notSettled)[1].ratioValid)throw std::runtime_error("Local invalidity leaked to valid interval");
        auto branchLevel=linear;branchLevel.points.back().output+=.2;
        verifyInvalid(branchLevel,opa::EffectiveRatioStatus::branchLevelMismatch,false);
        auto branchSlope=linear;branchSlope.points.back().output+=.12;
        verifyInvalid(branchSlope,opa::EffectiveRatioStatus::branchSlopeMismatch,false);
        verifyInvalid(synthetic([](double){return -300.;}),opa::EffectiveRatioStatus::outputFloor,false);
        verifyInvalid(synthetic([](double){return -12.;}),opa::EffectiveRatioStatus::nearFlat,true);
        verifyInvalid(synthetic([](double x){return .01*x-12.;}),opa::EffectiveRatioStatus::nearFlat,true);
        verifyInvalid(synthetic([](double x){return -x-70.;}),opa::EffectiveRatioStatus::nonMonotonic,true);
        ReferenceCompressor verySlow(4.,4.);
        auto shortStep=opa::measureDynamicCapture(verySlow,{48000,127},1000,-36,-6,.5,.5,1,0,false);
        if(shortStep.heldSettled||shortStep.attack>=0||shortStep.release>=0||shortStep.attackStatus!=2||shortStep.releaseStatus!=2)throw std::runtime_error("Unsettled timing reported");
        auto unsettled=opa::measureStaticCompression(verySlow,{48000,512},1000);
        if(unsettled.fit.valid||unsettled.allSettled)throw std::runtime_error("Slow compressor received settled fit");
        auto slowRatios=opa::effectiveCompressionCurve(unsettled);
        if(std::none_of(slowRatios.begin(),slowRatios.end(),[](const auto& q){return !q.ratioValid&&q.status==opa::EffectiveRatioStatus::unsettled;}))
            throw std::runtime_error("Slow compressor emitted unqualified local ratios");
        std::cout<<"Effective compression curve: 60 intervals; hard/soft knee, linear, expansion and invalid statuses passed\n";
        std::cout<<"Static compressor threshold / ratio / knee: "<<settled.fit.threshold<<" / "<<settled.fit.ratio<<" / "<<settled.fit.knee<<"\n";
        std::cout<<"Dynamics accuracy passed: "<<comp.attackMs<<" / "<<comp.releaseMs<<" ms\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}

