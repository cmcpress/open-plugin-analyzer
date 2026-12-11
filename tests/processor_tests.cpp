// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
int main() {
    try {
        for(auto block:{1u,127u,512u,1024u}) {
            opa::ReferenceGain p(0.5);
            auto r=opa::measureTone(p,{48000,block},1000,0.5,4096);
            if(std::abs(r.gainDb-20*std::log10(0.5))>1e-9||r.thdRatio>1e-10||r.latencySamples!=0)
                throw std::runtime_error("reference gain measurement");
        }
        opa::ReferenceGain p(1);
        bool rejected=false;
        try {opa::measureTone(p,{48000,0},1000,0.5);} catch(const std::invalid_argument&) {rejected=true;}
        if(!rejected) throw std::runtime_error("invalid block size accepted");
        std::cout<<"Processor checks passed\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}
