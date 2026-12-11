// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include <cmath>
#include <iostream>
#include <algorithm>
struct Polynomial final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}
    void reset()override{}
    void process(std::span<double> b)override{for(auto& x:b)x=.5*x+.2*x*x+.1*x*x*x;}
    std::size_t latency()const override{return 0;}
};
static void near(double a,double b,double eps){if(!std::isfinite(a)||std::abs(a-b)>eps)throw std::runtime_error("Analytical mismatch");}
int main(){
    try{
        Polynomial p;auto r=opa::measureHammerstein(p,{48000,127},.5,4096);
        if(r.points.empty()||r.validationResidualRatio>1e-9)return 1;
        for(auto& k:r.points){
            if(k.order<=3)near(k.db,20*std::log10(k.order==1?.5:k.order==2?.1:.025),1e-7);
            else if(k.db>-180)return 1;
        }
        auto perf=opa::measurePerformance(p,{48000,512},.5);
        if(perf.blockUs.size()<64||perf.meanUs<0||perf.p95Us>perf.maxUs||perf.deadlinePercent<0||!std::isfinite(perf.realtimeFactor))return 1;
        opa::SerialChain chain;chain.add(std::make_unique<opa::ReferenceGain>(.5));chain.add(std::make_unique<opa::ReferenceGain>(.5));
        chain.add(std::make_unique<opa::ReferenceGain>(.01),true);
        near(opa::measureTone(chain,{48000,127},1000,.5,4096).gainDb,-12.041199826559248,1e-9);
        std::cout<<"Advanced analysis accuracy passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
