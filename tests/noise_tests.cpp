// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/noise.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <random>
#include <iostream>
struct Fixture final:opa::Processor{
    std::mt19937 gen{42};std::normal_distribution<double> noise{0.,.001};bool stochastic=true;std::size_t i=0;
    void prepare(opa::ProcessSpec)override{}void reset()override{gen.seed(42);noise.reset();i=0;}
    void process(std::span<double> x)override{for(auto& v:x){auto a=v;v=.5*a+.1*a*a*a+.01*std::sin(2*std::numbers::pi*64*i/48000.)+.002+(stochastic?noise(gen):0.);++i;}}
    std::size_t latency()const override{return 0;}
};
struct Polynomial final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v=.5*v+.2*v*v*v;}
    std::size_t latency()const override{return 0;}
};
int main(){try{
    Fixture p;auto silent=opa::measureNoise(p,{48000,127},8192,32,0,false,1000,.5,.1);
    if(std::abs(silent.dc-.002)>.0004||std::abs(silent.rms-std::hypot(.01/std::sqrt(2.),.001))>.0003)return 1;
    auto k=std::max_element(silent.psd.begin(),silent.psd.end())-silent.psd.begin();if(std::abs(k*48000./8192-64)>48000./8192)return 2;
    Polynomial q;auto driven=opa::measureNoise(q,{48000,127},4096,8,0,true,1000,.5,.1);
    if(driven.rms>1e-12||std::abs(driven.carrier-(.25+.2*.125*.75))>1e-9)return 3;
    struct White final:opa::Processor{
        std::mt19937 gen{7};std::normal_distribution<double> n{0.,.001};
        void prepare(opa::ProcessSpec)override{}void reset()override{gen.seed(7);n.reset();}
        void process(std::span<double> x)override{for(auto& v:x)v=.5*v+n(gen);}
        std::size_t latency()const override{return 0;}
    } w;
    auto noisy=opa::measureNoise(w,{48000,127},4096,32,0,true,1000,.5,.1);
    if(!noisy.snrValid||std::abs(noisy.rms-.001)>.00005||std::abs(noisy.snr-20*std::log10(.25/std::sqrt(2.)/.001))>.6)return 4;
    std::ostringstream out;opa::emitMeasurement(q,false,opa::parseSettings({"48000","127","4096","-18","1000","noise","0","4","0","0.1"}),out);
    auto tables=opa::measurementTables(out.str(),{});if(tables.size()<2||tables.front().id!="noise_summary"||out.str().find("noise_end=1")==std::string::npos)return 5;
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 6;}}
