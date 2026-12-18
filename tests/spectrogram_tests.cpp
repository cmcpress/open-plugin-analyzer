// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/spectrogram.hpp"
#include "opa/probe_measurement.hpp"
#include <iostream>
struct Cubic final:opa::Processor{
    void prepare(opa::ProcessSpec)override{} void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v=v*v*v;}
    std::size_t latency()const override{return 0;}
};
struct Gain final:opa::Processor{
    void prepare(opa::ProcessSpec)override{} void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v*=.5;}
    std::size_t latency()const override{return 0;}
};
int main(){
    try{
        Gain g;Cubic c;
        auto s=opa::measureSpectrogram(g,{48000,127},.5,1000,1001,2,2048,4,0,false);
        auto i=s.frames/2;auto peak=std::max_element(s.db.begin()+i*s.bins(),s.db.begin()+(i+1)*s.bins());auto k=peak-(s.db.begin()+i*s.bins());
        if(std::abs(k*s.rate/s.fftSize-1000.5)>s.rate/s.fftSize||std::abs(*peak-20*std::log10(.25))>1.5)return 1;
        std::ostringstream wire;opa::emitSpectrogram(s,wire);auto read=opa::parseSpectrogram(wire.str());if(read.db!=s.db||read.frames!=s.frames)return 2;
        bool rejected=false;try{opa::parseSpectrogram(wire.str().substr(0,wire.str().size()-19));}catch(...){rejected=true;}if(!rejected)return 3;
        std::ostringstream csv;opa::writeSpectrogramCsv(read,csv);if(csv.str().find("dbfs_peak_0_Hz")==std::string::npos)return 4;
        auto alias=opa::measureSpectrogram(c,{48000,512},.8,9000,10000,3,1024,4,0,false);
        auto j=alias.frames/2;auto tone=alias.excitation(alias.time(j));auto carrier=std::llround(tone*alias.fftSize/alias.rate),fold=std::llround((48000-3*tone)*alias.fftSize/alias.rate);
        if(std::abs(alias.at(j,fold)-alias.at(j,carrier)+9.542425)<0.8){}else return 5;
        auto exp=opa::measureSpectrogram(g,{48000,512},.5,100,10000,2,1024,4,0,true);
        if(std::abs(exp.excitation(1)-1000)>1e-9)return 6;
        auto settings=opa::parseSettings({"48000","512","65536","-18","1000","spectrogram","20","20000","6","2048","4","0","1"});
        if(!settings.spectrogram||!settings.spectrogramExp||settings.spectrogramFft!=2048)return 7;
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 8;}
}
