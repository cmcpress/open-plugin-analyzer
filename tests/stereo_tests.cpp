// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/stereo.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <cmath>
#include <numbers>
#include <sstream>
#include <iostream>
struct DelayRight final:opa::Processor{
    double saved=0;
    void prepare(opa::ProcessSpec)override{}
    void reset()override{saved=0;}
    void process(std::span<double>)override{}
    bool supportsStereo()const override{return true;}
    void processStereo(std::span<double>,std::span<double> r)override{for(auto& x:r)std::swap(x,saved);}
    std::size_t latency()const override{return 0;}
};
struct Mono final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}
    void reset()override{}
    void process(std::span<double>)override{}
    std::size_t latency()const override{return 0;}
};
int main(){
    try{
        DelayRight d;auto result=opa::measureStereoResponse(d,{48000,127},.5,4096);
        for(std::size_t k=0;k<result.paths[0].size();++k){
            auto expected=std::polar(1.,-2*std::numbers::pi*k/4096.);
            if(std::abs(result.paths[0][k]-1.)>1e-9||std::abs(result.paths[3][k]-expected)>1e-9||std::abs(result.paths[1][k])>1e-9||std::abs(result.paths[2][k])>1e-9)return 1;
        }
        Mono m;bool rejected=false;
        try{opa::measureStereoResponse(m,{48000,127},.5,4096);}catch(const std::runtime_error&){rejected=true;}
        if(!rejected)return 2;
        opa::ReferenceGain gain(.5);std::ostringstream out;
        opa::emitMeasurement(gain,false,opa::parseSettings({"48000","127","4096","-18","1000","stereo"}),out);
        auto tables=opa::measurementTables(out.str(),{});
        if(out.str().find("stereo_end=1")==std::string::npos||tables.empty()||tables[0].id!="stereo_point"||tables[0].csv.find("phase_valid")==std::string::npos)return 3;
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 4;}
}
