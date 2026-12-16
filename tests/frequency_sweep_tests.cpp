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
struct LowPass final:opa::Processor{
    double previous=0,alpha=.1;
    void prepare(opa::ProcessSpec s)override{alpha=1-std::exp(-2*std::numbers::pi*700/s.sampleRate);}
    void reset()override{previous=0;}
    void process(std::span<double> x)override{for(auto& v:x){previous+=alpha*(v-previous);v=previous;}}
    std::size_t latency()const override{return 0;}
};
static int adaptiveCount(opa::Processor& p,bool adaptive){
    std::ostringstream out;std::size_t seen=0;
    opa::emitFrequencySweep(p,{48000,127},.25,16384,100,9600,3,0,out,-1,nullptr,adaptive,
        [&](std::size_t completed,std::size_t limit){if(completed!=seen+1||completed>limit)throw std::runtime_error("invalid cell progress");seen=completed;});
    std::istringstream input(out.str());std::string line;int declared=0,rows=0;double previous=0;
    while(std::getline(input,line)){
        if(line.starts_with("frequency_sweep_points="))declared=std::stoi(line.substr(23));
        if(line.starts_with("frequency_sweep=")){
            auto values=line.substr(16);std::replace(values.begin(),values.end(),',',' ');std::istringstream r(values);
            int channel;double hz;if(!(r>>channel>>hz)||hz<=previous)throw std::runtime_error("unsorted adaptive samples");
            previous=hz;++rows;
        }
    }
    if(rows!=declared||rows!=static_cast<int>(seen)||rows<=0||out.str().find("frequency_sweep_end=1")==std::string::npos)
        throw std::runtime_error("Incomplete adaptive sweep");
    if(adaptive&&(rows>96||out.str().find("frequency_sampling=adaptive")==std::string::npos))throw std::runtime_error("Adaptive metadata missing");
    return rows;
}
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
        if(!(mid>20&&mid==side&&unobservable>0))return 7;
        opa::ReferenceGain gain(.5);LowPass lowpass;
        auto standard=adaptiveCount(gain,false),flat=adaptiveCount(gain,true),varying=adaptiveCount(lowpass,true);
        std::cout<<"standard="<<standard<<" adaptive_flat="<<flat<<" adaptive_lowpass="<<varying<<"\n";
        if(!(flat<standard&&varying>flat&&varying<=96))return 9;
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 8;}
}

