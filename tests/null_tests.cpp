// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/null_test.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <algorithm>
struct Delay final:opa::Processor {
    std::vector<double> delay=std::vector<double>(17);std::size_t pos=0;
    void prepare(opa::ProcessSpec)override{}
    void reset()override{std::fill(delay.begin(),delay.end(),0.);pos=0;}
    void process(std::span<double> b)override{for(auto& x:b){std::swap(x,delay[pos]);pos=(pos+1)%delay.size();}}
    std::size_t latency()const override{return delay.size();}
};
int main(int argc,char** argv){
    try{
        if(argc!=2)return 1;
        namespace fs=std::filesystem;
        auto dir=fs::path(argv[1]);fs::remove_all(dir);fs::create_directories(dir);
        opa::ProcessSpec spec{48000,127};
        auto input=opa::makeNullSignal(spec,.5,1000,opa::NullSignal::white,.25);
        auto repeat=opa::makeNullSignal(spec,.5,1000,opa::NullSignal::white,.25);
        if(input.samples!=repeat.samples)return 1;
        opa::ReferenceGain gain(.5),other(.25),unity(1);
        auto a=opa::captureNull(gain,spec,input),same=opa::captureNull(gain,spec,input),b=opa::captureNull(other,spec,input);
        auto perfect=opa::compareNull(input,a,same);
        if(!perfect.raw.perfect||!perfect.selected.perfect)return 1;
        auto diff=opa::compareNull(input,a,b,true,false);
        if(std::abs(diff.raw.relativeDb+6.020599913279624)>1e-10||std::abs(diff.gainFactor-2)>1e-12||!diff.matched.perfect||diff.selected.perfect)return 1;
        if(!opa::compareNull(input,a,b,true,true).selected.perfect)return 1;
        Delay delay;auto dry=opa::captureNull(unity,spec,input),delayed=opa::captureNull(delay,spec,input);
        auto aligned=opa::compareNull(input,dry,delayed);
        if(aligned.raw.perfect||!aligned.aligned.perfect||!aligned.selected.perfect||delayed.latency!=17)return 1;
        auto unaligned=opa::compareNull(input,dry,delayed,false,false);
        if(unaligned.selected.perfect)return 1;
        opa::writeNullAudio(dir/"capture.bin",delayed);
        auto reread=opa::readNullAudio(dir/"capture.bin");
        if(reread.samples!=delayed.samples||reread.latency!=17)return 1;
        opa::writeFloatWav(dir/"residual.wav",input.rate,aligned.residual);
        if(fs::file_size(dir/"residual.wav")!=56+4*input.samples.size())return 1;
        std::ifstream f(dir/"residual.wav",std::ios::binary);char magic[4]{};f.read(magic,4);if(std::string(magic,4)!="RIFF")return 1;f.close();
        auto silence=input;std::fill(silence.samples.begin(),silence.samples.end(),0.);
        auto silent=opa::captureNull(unity,spec,silence);
        if(!opa::compareNull(silence,silent,silent).selected.referenceSilent)return 1;
        fs::remove_all(dir);std::cout<<"Null accuracy passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
