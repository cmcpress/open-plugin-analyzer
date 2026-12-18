// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/hardware_capture.hpp"
#include <cmath>
#include <iostream>
#include <sstream>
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
        if(c.polarity!=1||c.repeatabilityDb>-250)return 2;
        auto neg=y;for(auto& v:neg)v=-v;auto inv=opa::estimateHardwareLoopback(s,neg);if(inv.polarity!=-1||inv.delay!=delay)return 3;
        auto unity=opa::relativeHardwareResponse(r,r);if(unity.points.size()!=r.points.size())return 4;for(auto q:unity.points)if(std::abs(q.db)>1e-12||std::abs(q.phaseDegrees)>1e-12)return 5;
        auto tone=opa::makeHardwareStimulus(48000,.1,opa::NullSignal::sine,2,1000);std::vector<double> ret(tone.samples.size());for(std::size_t i=delay;i<ret.size();++i)ret[i]=.5*tone.samples[i-delay];
        auto volt=opa::hardwareVoltageReference(tone,ret,delay,.775);if(std::abs(volt.outputOffsetDbu()-23.0102999566)>1e-7||std::abs(volt.inputOffsetDbu()-29.03089987)>1e-7)return 6;
        opa::HardwareProfile profile{"test | route",48000,-36,c,r,volt};std::stringstream stream;opa::writeHardwareProfile(stream,profile);auto restored=opa::readHardwareProfile(stream);if(restored.route!=profile.route||restored.response.points.size()!=r.points.size()||!restored.voltage||restored.calibration.delay!=delay||std::abs(restored.voltage->inputOffsetDbu()-volt.inputOffsetDbu())>1e-12)return 7;
        reject=false;try{std::istringstream bad("OPA-HARDWARE-CAL-1\n");opa::readHardwareProfile(bad);}catch(...){reject=true;}if(!reject)return 8;
        std::cout<<"Hardware pilot, delay, transfer, voltage and profile checks passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
