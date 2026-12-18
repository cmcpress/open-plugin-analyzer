// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include <array>
#include <cmath>
struct Matrix final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}void reset()override{}void process(std::span<double>)override{}
    bool supportsStereo()const override{return true;}std::size_t latency()const override{return 7;}
    void processStereo(std::span<double> l,std::span<double> r)override{for(std::size_t i=0;i<l.size();++i){double x=l[i],y=r[i];l[i]=x+2*y;r[i]=3*x+4*y;}}
};
struct Mono final:opa::Processor{void prepare(opa::ProcessSpec)override{}void reset()override{}void process(std::span<double>)override{}std::size_t latency()const override{return 99;}};
int main(){
    opa::SerialChain chain;chain.add(std::make_unique<Matrix>());chain.add(std::make_unique<Matrix>());chain.add(std::make_unique<Mono>(),true);chain.prepare({48000,512});
    std::array<double,2> l{1,0},r{0,1};if(!chain.supportsStereo()||chain.latency()!=14)return 1;chain.processStereo(l,r);
    if(l[0]!=7||l[1]!=10||r[0]!=15||r[1]!=22)return 2;
    chain.add(std::make_unique<Mono>());chain.prepare({48000,512});if(chain.supportsStereo())return 3;
    try{chain.processStereo(l,r);return 4;}catch(const std::runtime_error&){}
    return 0;
}
