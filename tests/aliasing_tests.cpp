// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
struct Cubic final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}
    void reset()override{}
    void process(std::span<double> b)override{for(auto& x:b)x=x*x*x;}
    std::size_t latency()const override{return 0;}
};
static void near(double a,double b,double tol){if(!std::isfinite(a)||std::abs(a-b)>tol)throw std::runtime_error("Alias accuracy mismatch");}
int main(){
    try{
        constexpr std::size_t n=4096;
        constexpr double rate=48000;
        constexpr std::size_t bin=853; // odd, so no collisions among the first 20 orders
        double hz=rate*bin/n;
        Cubic cubic;
        auto r=opa::measureAliasing(cubic,{rate,127},hz,.5,n);
        near(r.candidateRatio,1./3,1e-9);
        bool found=false;
        for(auto& p:r.candidates)if(p.order==3){
            found=true;near(p.originalHz,3*hz,1e-9);near(p.foldedHz,rate-3*hz,1e-9);
            near(p.dbc,20*std::log10(1./3),1e-8);
        }
        if(!found||r.ambiguousCount)throw std::runtime_error("Missing third-order foldback");
        opa::ReferenceGain gain(.5);
        auto linear=opa::measureAliasing(gain,{rate,512},hz,.5,n);
        near(linear.candidateRatio,0,1e-9);
        auto collision=opa::measureAliasing(cubic,{rate,512},rate/4,.5,n);
        if(collision.ambiguousCount==0||!collision.candidates.empty())throw std::runtime_error("Ambiguous bins were counted");
        std::cout<<"Alias foldback accuracy passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
