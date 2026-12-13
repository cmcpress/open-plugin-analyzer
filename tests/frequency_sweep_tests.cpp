// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/frequency_sweep.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <sstream>
#include <iostream>
struct CubicSide final:opa::Processor{
    void prepare(opa::ProcessSpec)override{} void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v=v*v*v;}
    bool supportsStereo()const override{return true;}
    void processStereo(std::span<double> l,std::span<double> r)override{for(std::size_t i=0;i<l.size();++i){auto m=(l[i]+r[i])*.5,s=(l[i]-r[i])*.5;auto y=s*s*s;l[i]=m+y;r[i]=m-y;}}
    std::size_t latency()const override{return 0;}
};
int main(){
    try{
        CubicSide p;std::ostringstream out;
        opa::emitMeasurement(p,false,opa::parseSettings({"48000","127","4096","-6","1000","frequency-sweep","200","18000","6","2"}),out);
        auto raw=out.str();if(raw.find("frequency_sweep_end=1")==std::string::npos)return 1;
        auto tables=opa::measurementTables(raw,{});if(tables.size()<2||tables[0].id!="frequency_sweep"||tables[1].id!="frequency_harmonic")return 2;
        std::istringstream input(raw);std::string line;int mid=0,side=0,unobservable=0;
        while(std::getline(input,line))if(line.rfind("frequency_sweep=",0)==0){
            auto values=line.substr(16);std::replace(values.begin(),values.end(),',',' ');std::istringstream row(values);
            int ch,thdv,carrier,orders;double hz,gain,thd,thdn;
            if(!(row>>ch>>hz>>gain>>thd>>thdn>>thdv>>carrier>>orders))return 3;
            if(ch==3){++mid;if(std::abs(gain)>1e-7||thdn>1e-7)return 4;}
            if(ch==4){++side;if(hz<7000&&std::abs(thd-1./3)>1e-7)return 5;}
            if(hz>=12000){++unobservable;if(thdv||orders)return 6;}
        }
        return mid>20&&mid==side&&unobservable>0?0:7;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 8;}
}
