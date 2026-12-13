// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <iostream>
struct Square final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v=v+.5*v*v;}
    std::size_t latency()const override{return 0;}
};
int main(){
    try{
        Square p;auto s=opa::parseSettings({"48000","127","16384","-6","1000","imd-pair-map","0","0","1","4","500","1000","3","10","5"});
        opa::ImdSweepJob job(s);if(job.size()!=6||job.output(false).find("imd_sweep_kind=4")==std::string::npos)return 1;
        while(!job.advance(p)){}
        auto result=job.output(true);if(result.find("imd_end=1")==std::string::npos||job.completed()!=6)return 2;
        auto tables=opa::measurementTables(result,{});if(tables.empty()||tables.front().id!="imd_pair_cell")return 3;
        std::istringstream in(result);std::string line;int seen=0,checked=0;
        while(std::getline(in,line))if(line.starts_with("imd_pair_cell=")){
            auto v=line.substr(14);std::replace(v.begin(),v.end(),',',' ');std::istringstream row(v);
            int x,y,n2,n3,n,excluded,latency;double f1,f2,r2,r3,total,a,b;
            if(!(row>>x>>y>>f1>>f2>>r2>>r3>>total>>n2>>n3>>n>>excluded>>a>>b>>latency)||x>=y||f1>=f2)return 4;
            auto amp=s.peak/2;
            if(n2==2&&y-x!=3){if(std::abs(r2-.5*amp)>1e-7)return 5;++checked;}
            if(r3>1e-7)return 6;++seen;
        }
        bool rejected=false;try{auto too=s;too.imdStart=20;too.imdStop=20000;too.imdDivisions=12;opa::ImdSweepJob invalid(too);}catch(const std::invalid_argument&){rejected=true;}
        return seen>=3&&checked>0&&rejected?0:7;
    }catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 8;}
}
