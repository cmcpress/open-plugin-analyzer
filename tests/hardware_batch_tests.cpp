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
    return 0;
}catch(...){return 6;}}
