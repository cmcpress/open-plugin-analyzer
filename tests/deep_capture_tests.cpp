// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/deep_capture.hpp"
#include "opa/deep_validation.hpp"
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
    if(!rejected)return 5;
    auto grid=opa::parseDeepOptions({"48000","127","4096","-18","1000","dataset","0","0.25,0.75","--axis","1","0,0.5","--levels","-24,-12","--training","sine,white","--seconds","0.25"});
    if(grid.pointCount()!=4||grid.controls(2)!=std::vector<std::pair<unsigned,double>>{{0,.75},{1,0}}||grid.levels.size()!=2||grid.seconds!=.25)return 7;
    auto shortPair=opa::captureDeepPair(g,s,.25,opa::NullSignal::sine,.25,3000.);
    if(shortPair.active!=12000)return 8;
    auto invalid=[&](std::vector<std::string> extra){
        auto args=std::vector<std::string>{"48000","127","4096","-18","1000","dataset","0","0,0.5,1"};
        args.insert(args.end(),extra.begin(),extra.end());
        try{opa::parseDeepOptions(args);return false;}catch(...){return true;}
    };
    if(!invalid({"--axis","0","0,1"})||!invalid({"--training","pink"})||!invalid({"--levels","1"})||!invalid({"--seconds","11"})||!invalid({"--axis","1","0,1,2,3,4,5,6,7,8,9,10,11"}))return 9;
    auto core=opa::deepAnalysisPlan(grid.settings,-18,"core"),full=opa::deepAnalysisPlan(grid.settings,-18,"full");
    if(core.size()!=8||full.size()!=24||!opa::deepAnalysisPlan(grid.settings,-18,"none").empty())return 10;
    for(auto& job:full)if(job.settings.fftSize!=16384||job.settings.spec.blockSize!=127||job.marker.empty())return 11;
    // Every preset must also parse at the supported extreme sample rates.
    for(double rate:{8000.,192000.}){auto spec=grid.settings;spec.spec.sampleRate=rate;spec.frequency=rate/3;auto tasks=opa::deepAnalysisPlan(spec,-18,"full");if(tasks.size()!=24)return 12;}
    if(!invalid({"--analysis","bogus"})||!invalid({"--axis","1","0,1,2","--analysis","full"}))return 13;
    auto replay=opa::replayDeepInput(g,s,r.input);
    if(replay.samples!=r.output.samples||replay.right!=r.output.right)return 14;
    auto metrics=opa::deepError(r.output.samples,replay.samples);
    if(!metrics.perfect||metrics.silent)return 15;
    replay.samples[0]=.125;
    if(opa::deepError(r.output.samples,replay.samples).peak!=.125)return 16;
    return 0;
}catch(...){return 6;}}
