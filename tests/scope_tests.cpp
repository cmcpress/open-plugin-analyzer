// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/scope.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <iostream>
struct Delay final:opa::Processor{
    std::vector<double> z=std::vector<double>(17);std::size_t at=0;
    void prepare(opa::ProcessSpec)override{}void reset()override{std::fill(z.begin(),z.end(),0);at=0;}
    void process(std::span<double> x)override{for(auto& v:x){auto old=z[at];z[at]=v;at=(at+1)%z.size();v=old*.5;}}
    std::size_t latency()const override{return z.size();}
};
struct Memory final:opa::Processor{
    double prev=0;
    void prepare(opa::ProcessSpec)override{}void reset()override{prev=0;}
    void process(std::span<double> x)override{for(auto& v:x){prev=.8*prev+.2*v;v=prev;}}
    std::size_t latency()const override{return 0;}
};
int main(){
    try{
        Delay delay;
        for(int shape=0;shape<4;++shape){
            auto s=opa::captureScope(delay,{48000,127},997,.5,shape,4,0);
            if(s.period!=48||s.input.size()!=192||s.latency!=17)return 1;
            double max=0;for(std::size_t i=0;i<s.input.size();++i){max=std::max(max,std::abs(s.input[i]));if(std::abs(s.output[i]-.5*s.input[i])>1e-12)return 2;}
            if(std::abs(max-.5)>1e-12)return 3;
        }
        Memory memory;auto s=opa::captureScope(memory,{48000,127},1000,.5,0,4,0);
        double area=0;for(std::size_t i=1;i<s.input.size();++i)area+=(s.output[i]+s.output[i-1])*.5*(s.input[i]-s.input[i-1]);
        if(std::abs(area)<.01)return 4;
        std::ostringstream out;opa::emitMeasurement(delay,false,opa::parseSettings({"48000","127","4096","-6","1000","scope","1","2","0"}),out);
        auto tables=opa::measurementTables(out.str(),{});if(tables.empty()||tables.front().id!="scope_sample"||out.str().find("scope_end=1")==std::string::npos)return 5;
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 6;}
}
