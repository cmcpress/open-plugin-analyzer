// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/hardware_batch.hpp"
#include "opa/hardware_null.hpp"
#include "opa/hardware_sweep.hpp"
#include <chrono>
#include "opa/probe_measurement.hpp"
#include <sstream>
#include <cmath>
int main(){try{
    opa::ProcessSpec spec{48000,127};auto settings=opa::parseSettings({"48000","127","4096","-18","1000","scope","0","4","0"});
    opa::HardwareBatch plan(spec);opa::HardwareDiscard buf;std::ostream sink(&buf);opa::emitMeasurement(plan,false,settings,sink);
    auto sent=plan.takePlan();if(sent.size()<48000)return 1;
    auto received=sent;for(auto& x:received)x*=.5;
    opa::HardwareBatch replay(spec,sent,received);std::ostringstream out;opa::emitMeasurement(replay,false,settings,out);replay.verify();
    opa::ReferenceGain g(.5);std::ostringstream expected;opa::emitMeasurement(g,false,settings,expected);
    if(out.str()!=expected.str())return 2;
    bool rejected=false;try{opa::HardwareBatch tooLoud(spec);std::vector<double> x{.5};tooLoud.process(x);}catch(...){rejected=true;}if(!rejected)return 3;
    rejected=false;try{opa::HardwareBatch mismatch(spec,sent,received);std::vector<double> x{.1};mismatch.process(x);}catch(...){rejected=true;}if(!rejected)return 4;
    rejected=false;try{opa::HardwareBatch huge(spec);std::vector<double> x(3000000);huge.process(x);}catch(...){rejected=true;}if(!rejected)return 5;
    auto stereoSettings=opa::parseSettings({"48000","127","4096","-18","1000","reverb","1","6","0.1"});
    opa::HardwareBatch sp(spec,true);opa::emitMeasurement(sp,false,stereoSettings,sink);auto sl=sp.takePlan(),sr=sp.takeRightPlan();if(sl.size()!=sr.size())return 7;
    auto yl=sl,yr=sr;for(std::size_t i=0;i<sl.size();++i){yl[i]=.1*sl[i]+.3*sr[i];yr[i]=.2*sl[i]+.4*sr[i];}
    opa::HardwareBatch stereoReplay(spec,sl,yl,sr,yr);std::ostringstream ir;opa::emitMeasurement(stereoReplay,false,stereoSettings,ir);stereoReplay.verify();
    for(int i=0;i<4;++i){auto v=opa::decodeReverbRaw(ir.str(),48000,i);if(std::abs(v[0]-std::pow(10.,-18./20.)*.1*(i+1))>1e-7)return 8;}
    rejected=false;try{opa::HardwareBatch stereo(spec,true);std::vector<double> l{.1},r{.5};stereo.processStereo(l,r);}catch(...){rejected=true;}if(!rejected)return 9;
    auto input=opa::makeNullSignal(spec,.125,1000,opa::NullSignal::sine,1);opa::makeStereoNullSignal(input,48000);
    auto np=opa::makeHardwareNullPlan(input,731,744,true);auto l=np.stimulus.samples,r=np.right;std::fill(l.begin(),l.end(),0.);std::fill(r.begin(),r.end(),0.);
    for(std::size_t i=731;i<l.size();++i)l[i]=.5*np.stimulus.samples[i-731];for(std::size_t i=744;i<r.size();++i)r[i]=.5*np.right[i-744];
    auto na=opa::hardwareNullReturn(np.stimulus,l,r,np.commonDelay,true);if(na.latency!=744||na.samples.size()!=input.samples.size()+744||na.right.size()!=na.samples.size())return 10;
    auto perfect=opa::compareStereoNull(input,na,na,true,false);for(auto m:perfect.selected)if(!m.perfect)return 11;
    auto nb=na;for(auto& v:nb.samples)v*=.5;for(auto& v:nb.right)v*=.5;auto matched=opa::compareStereoNull(input,na,nb,true,true);if(!matched.gainValid||std::abs(matched.gain-2)>1e-12)return 12;for(auto m:matched.selected)if(!m.perfect)return 13;
    rejected=false;try{input.right[0]=.5;opa::makeHardwareNullPlan(input,731,744,true);}catch(...){rejected=true;}if(!rejected)return 14;
    auto fs=opa::parseSettings({"48000","127","4096","-18","1000","frequency-sweep","1000","2000","6","0"});
    opa::HardwareSweepTask task(fs,false);std::optional<opa::HardwareSweepResult> result;std::size_t captured=0;
    for(int i=0;i<10000&&!result;++i){if(auto request=task.takeRequest()){for(auto& v:request->left)v*=.5;task.provide(std::move(*request));++captured;}result=task.takeResult();if(!result)std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    if(!result||!result->ok||captured!=task.total()||result->output.find("frequency_sweep_end=1")==std::string::npos)return 15;
    std::ostringstream reference;opa::emitMeasurement(g,false,fs,reference);if(result->output!=reference.str())return 16;
    opa::HardwareSweepTask cancelled(fs,false);cancelled.cancel("test cancelled");std::optional<opa::HardwareSweepResult> stopped;
    for(int i=0;i<1000&&!stopped;++i){stopped=cancelled.takeResult();if(!stopped)std::this_thread::sleep_for(std::chrono::milliseconds(1));}if(!stopped||stopped->ok)return 17;
    auto runSynthetic=[&](opa::ProbeSettings settings){opa::HardwareSweepTask job(settings,false);std::optional<opa::HardwareSweepResult> result;for(int i=0;i<10000&&!result;++i){if(auto request=job.takeRequest()){for(auto& v:request->left)v*=.5;job.provide(std::move(*request));}result=job.takeResult();if(!result)std::this_thread::sleep_for(std::chrono::milliseconds(1));}if(!result||!result->ok)throw std::runtime_error(result?result->error:"Synthetic hardware sweep timed out");return result->output;};
    auto map=opa::parseSettings({"48000","127","4096","-18","1000","distortion-map","1000","1500","6","-30","-15","15","0"});
    auto mapped=runSynthetic(map);std::ostringstream expectedMap;opa::emitMeasurement(g,false,map,expectedMap);if(mapped!=expectedMap.str())return 18;
    auto ls=opa::parseSettings({"48000","127","4096","-18","1000","sweep"});auto levels=runSynthetic(ls);std::ostringstream expectedLevels;opa::emitMeasurement(g,false,ls,expectedLevels,nullptr,-12);if(levels!=expectedLevels.str()||levels.find("sweep=-10,")!=std::string::npos)return 19;
    auto imd=opa::parseSettings({"48000","127","4096","-18","1000","imd-sweep","250","7000","4","0","20","20000","3","30","10"});auto imdWire=runSynthetic(imd);if(imdWire.find("imd_end=1")==std::string::npos||imdWire.find("imd_max_level_dbfs=-20")==std::string::npos)return 20;
    // Broadband hardware identification through the real segmented planner/replay.
    auto hs=opa::parseSettings({"48000","127","1024","-12","1000","hammerstein"});
    opa::HardwareSweepTask hammer(hs,false);
    std::optional<opa::HardwareSweepResult> fitted;std::size_t points=0;
    for(int i=0;i<10000&&!fitted;++i){
        if(auto request=hammer.takeRequest()){
            double previous=0;
            for(auto& v:request->left){
                auto x=v;
                // Independent known polynomial with one delayed branch.
                v=.5*x+.2*x*x+.3*previous*previous*previous+.001;
                previous=x;
            }
            hammer.provide(std::move(*request));++points;
        }
        fitted=hammer.takeResult();if(!fitted)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if(!fitted||!fitted->ok||points!=17||hammer.total()!=17)return 21;
    std::istringstream rows(fitted->output);std::string line;bool checked=false,validated=false;
    std::size_t fullBins=0;
    while(std::getline(rows,line)){
        if(line.starts_with("validation_residual_ratio=")){validated=std::stod(line.substr(line.find('=')+1))<1e-6;}
        if(line.starts_with("hardware_kernel_bin=")){
            ++fullBins;std::istringstream cells(line.substr(line.find('=')+1));std::vector<double> v;std::string cell;
            while(std::getline(cells,cell,','))v.push_back(std::stod(cell));
            if(v.size()!=16)return 22;
            if(v[0]==37){
                const auto h3=.3*std::pow(hs.peak,3),phase=-2*std::numbers::pi*37./1024.;
                if(std::abs(v[2]-.5*hs.peak)>1e-7||std::abs(v[3])>1e-7||
                   std::abs(v[4]-.2*hs.peak*hs.peak)>1e-7||std::abs(v[5])>1e-7||
                   std::abs(v[6]-h3*std::cos(phase))>1e-7||std::abs(v[7]-h3*std::sin(phase))>1e-7)return 23;
                for(std::size_t j=8;j<v.size();++j)if(std::abs(v[j])>1e-7)return 24;
                checked=true;
            }
        }
    }
    if(!validated||!checked||fullBins!=513)return 25;
    return 0;
}catch(...){return 6;}}
