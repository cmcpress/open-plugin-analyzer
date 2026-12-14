// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/hardware_batch.hpp"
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
    return 0;
}catch(...){return 6;}}
