// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/dynamics_extended.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <iostream>
struct Gain final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v*=.5;}
    std::size_t latency()const override{return 0;}
};
int main(){
    try{
        Gain g;auto ramp=opa::measureDynamicCapture(g,{48000,127},1000,-60,0,.1,.1,.1,0,true);
        if(ramp.points.size()!=300||ramp.fit.valid)return 1;
        for(auto q:ramp.points)if(std::abs(q.gain+6.020599913279624)>1e-9)return 2;
        auto step=opa::measureDynamicCapture(g,{48000,127},1000,-36,-6,.1,.1,.2,0,false);
        if(step.points.size()!=400||step.attack>=0||step.release>=0)return 3;
        std::vector<opa::DynamicSample> curves;
        auto value=[](double x){auto q=x+24;auto z=q<=-3?0.:q>=3?q:(q+3)*(q+3)/12;return -.75*z+2.;};
        for(int i=-59;i<=-1;++i)curves.push_back({0.,double(i),i+value(i),value(i),1});
        for(int i=-1;i>=-59;--i)curves.push_back({0.,double(i),i+value(i),value(i),2});
        auto fit=opa::fitCompressor(curves,-60,0);
        if(!fit.valid||std::abs(fit.threshold+24)>.01||std::abs(fit.ratio-4)>.01||std::abs(fit.knee-6)>.01||fit.error>1e-9)return 4;
        for(auto& p:curves)if(p.segment==2)p.gain+=3;
        if(opa::fitCompressor(curves,-60,0).valid)return 5;
        auto settings=opa::parseSettings({"48000","127","4096","-18","1000","dynamics-step","-36","-6","0.1","0.1","0.2","0"});
        std::ostringstream out;opa::emitMeasurement(g,false,settings,out);
        auto tables=opa::measurementTables(out.str(),{});if(tables.empty()||tables.front().id!="dynamic_sample"||out.str().find("dynamic_capture_end=1")==std::string::npos)return 6;
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 7;}
}
