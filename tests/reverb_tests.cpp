// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/reverb.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <iostream>
struct Tail final:opa::Processor{
    double state=0,a=0;
    void prepare(opa::ProcessSpec s)override{a=std::pow(10.,-3./s.sampleRate);}
    void reset()override{state=0;}
    void process(std::span<double> x)override{for(auto& v:x){state=a*state+v;v=state;}}
    std::size_t latency()const override{return 0;}
};
struct Gain final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}void reset()override{}void process(std::span<double> x)override{for(auto& v:x)v*=.5;}
    std::size_t latency()const override{return 0;}
};
int main(){try{
    Tail tail;auto s=opa::captureReverb(tail,{48000,127},.5,3,.1,0);
    if(s.impulse.size()!=144000||s.bands.size()!=10||std::abs(s.impulse[0]-.5)>1e-7)return 1;
    for(auto q:s.bands[0].fit)if(std::abs(q.seconds-1.)>.005||q.r2<.999)return 2;
    Gain g;auto dry=opa::captureReverb(g,{48000,127},.5,1,.1,0);
    if(dry.bands[0].fit[0].seconds>=0||dry.bands[0].fit[1].seconds>=0||dry.bands[0].fit[2].seconds>=0)return 3;
    std::vector<double> constant(48000,.01);auto flat=opa::analyzeDecay(constant,48000,24,0);if(flat.fit[1].seconds>=0||flat.fit[2].seconds>=0)return 4;
    std::ostringstream wire;opa::emitReverb(s,wire);if(opa::decodeReverbRaw(wire.str(),s.impulse.size())!=s.impulse)return 5;
    bool rejected=false;try{opa::decodeReverbRaw(wire.str(),s.impulse.size()+1);}catch(...){rejected=true;}if(!rejected)return 6;
    std::ostringstream out;opa::emitMeasurement(g,false,opa::parseSettings({"48000","127","4096","-18","1000","reverb","1","0","0.1"}),out);
    auto tables=opa::measurementTables(out.str(),{});if(tables.size()<2||tables[0].id!="reverb_fit"||out.str().find("reverb_end=1")==std::string::npos)return 7;
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 8;}}
