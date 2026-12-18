// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/distortion_map.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <iostream>
struct Polynomial final:opa::Processor{
    void prepare(opa::ProcessSpec)override{} void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v=v+.5*v*v+.25*v*v*v;}
    std::size_t latency()const override{return 0;}
};
int main(){
    try{
        Polynomial p;std::ostringstream out;
        auto settings=opa::parseSettings({"48000","127","4096","-18","1000","distortion-map","500","16000","3","-20","0","10","0"});
        if(!settings.distortionMap)return 1;
        opa::emitMeasurement(p,false,settings,out);auto raw=out.str();
        auto tables=opa::measurementTables(raw,{});
        if(raw.find("distortion_map_end=1")==std::string::npos||tables.size()<3||tables[0].id!="distortion_map_cell"||tables[1].id!="distortion_map_harmonic")return 2;
        std::istringstream input(raw);std::string line;int cells=0,h2=0,missing=0;
        while(std::getline(input,line)){
            if(line.starts_with("distortion_map_cell=")){
                auto values=line.substr(20);std::replace(values.begin(),values.end(),',',' ');std::istringstream row(values);
                double db,hz,gain,thd,thdn;int ch,valid,carrier,orders;
                if(!(row>>db>>ch>>hz>>gain>>thd>>thdn>>valid>>carrier>>orders)||!carrier||ch!=0)return 3;
                double a=std::pow(10.,db/20.),fund=a+.1875*a*a*a;
                if(std::abs(gain-20*std::log10(fund/a))>1e-6)return 4;
                if(hz<7000){auto expected=std::hypot(.25*a*a,.0625*a*a*a)/fund;if(!valid||std::abs(thd-expected)>1e-7)return 5;}
                if(hz>=12000){if(valid||orders)return 6;++missing;}
                ++cells;
            }else if(line.starts_with("distortion_map_harmonic=")){
                auto values=line.substr(24);std::replace(values.begin(),values.end(),',',' ');std::istringstream row(values);
                double db,hz,output,absDb,relative;int ch,order,valid;
                if(!(row>>db>>ch>>hz>>order>>output>>absDb>>relative>>valid)||!valid)return 7;
                if(order==2&&hz<7000){double a=std::pow(10.,db/20.);if(std::abs(absDb-20*std::log10(.25*a*a))>1e-6)return 8;++h2;}
            }
        }
        bool rejected=false;try{std::ostringstream ignored;opa::emitDistortionMap(p,{48000,512},65536,20,20000,96,-100,0,1,0,ignored);}catch(const std::invalid_argument&){rejected=true;}
        return cells>30&&h2>10&&missing>0&&rejected?0:9;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 10;}
}
