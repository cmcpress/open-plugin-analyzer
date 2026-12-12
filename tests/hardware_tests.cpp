// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/hardware_capture.hpp"
#include <cmath>
#include <iostream>
int main(){
    try{
        auto s=opa::makeHardwareStimulus(48000,.02,opa::NullSignal::white);
        std::vector<double> y(s.samples.size());constexpr std::size_t delay=731;
        for(std::size_t i=delay;i<y.size();++i)y[i]=.5*s.samples[i-delay];
        auto c=opa::estimateHardwareLoopback(s,y);
        if(c.delay!=delay||c.correlation<.999||std::abs(c.gainDb+6.020599913)>1e-7)return 1;
        auto r=opa::hardwareResponse(s,y,c.delay);
        if(r.points.size()<1000)return 1;
        for(auto& q:r.points)if(std::abs(q.db+6.020599913)>1e-7||std::abs(q.phaseDegrees)>1e-7)return 1;
        bool reject=false;try{opa::estimateHardwareLoopback(s,std::vector<double>(y.size()));}catch(...){reject=true;}
        if(!reject)return 1;
        reject=false;try{opa::makeHardwareStimulus(48000,1,opa::NullSignal::white);}catch(...){reject=true;}
        if(!reject)return 1;
        std::cout<<"Hardware pilot, delay and transfer checks passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
