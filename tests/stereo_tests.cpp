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
// Different Mid and Side filters; direct Side excitation has nonlinear level dependence.
struct MidSide final:opa::Processor{
    double prev=0;bool nonlinear=false;
    void prepare(opa::ProcessSpec)override{}
    void reset()override{prev=0;}
    void process(std::span<double>)override{}
    bool supportsStereo()const override{return true;}
    void processStereo(std::span<double> l,std::span<double> r)override{
        for(std::size_t i=0;i<l.size();++i){
            auto m=(l[i]+r[i])*.5,s=(l[i]-r[i])*.5;
            auto y=2*s-prev;prev=s;
            if(nonlinear)y=s*std::abs(s);
            l[i]=m+y;r[i]=m-y;
        }
    }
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
        MidSide ms;auto broad=opa::measureStereoBroadband(ms,{48000,127},.5,4096);
        for(std::size_t k=1;k<broad.paths[0].size();++k){
            auto side=2.-std::polar(1.,-2*std::numbers::pi*k/4096.);
            if(std::abs(broad.paths[4][k]-1.)>1e-8||std::abs(broad.paths[7][k]-side)>1e-8||std::abs(broad.paths[5][k])>1e-8||std::abs(broad.paths[6][k])>1e-8||std::abs(broad.paths[0][k]-(1.+side)*.5)>1e-8)return 5;
        }
        ms.nonlinear=true;auto non=opa::measureStereoBroadband(ms,{48000,127},.5,4096);
        // The direct Side response must differ from a linear transform of L/R runs.
        if(std::abs(non.paths[7][300]-(non.paths[0][300]-non.paths[1][300]-non.paths[2][300]+non.paths[3][300])*.5)<1e-4)return 6;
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
