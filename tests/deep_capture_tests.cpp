// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/deep_capture.hpp"
int main(){try{
    opa::ProcessSpec s{48000,127};opa::ReferenceGain g(.5);g.prepare(s);
    auto r=opa::captureDeepPair(g,s,.25,opa::NullSignal::pink);
    if(r.input.right.empty()||r.input.samples.size()!=r.output.samples.size()||r.preroll%127||r.active!=96000||r.output.latency)return 1;
    for(std::size_t i=0;i<r.input.samples.size();++i)
        if(r.output.samples[i]!=.5*r.input.samples[i]||r.output.right[i]!=.5*r.input.right[i])return 2;
    if(!std::all_of(r.input.samples.begin(),r.input.samples.begin()+r.preroll,[](double x){return x==0;}))return 3;
    auto o=opa::parseDeepOptions({"48000","127","4096","-18","1000","dataset","0","0, 0.5, 1"});
    if(o.values.size()!=3||o.values[1]!=.5)return 4;
    bool rejected=false;try{opa::parseDeepOptions({"48000","127","4096","-18","1000","dataset","0","0,0"});}catch(...){rejected=true;}
    if(!rejected)return 5;return 0;
}catch(...){return 6;}}
