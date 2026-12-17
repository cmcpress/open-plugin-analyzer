// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <chrono>
#include <cstdint>
namespace opa {
using DeepClock=std::chrono::steady_clock;
inline double deepSeconds(DeepClock::time_point start){
    return std::chrono::duration<double>(DeepClock::now()-start).count();
}
struct DeepTiming {
    double setup=0,process=0,stimulus=0,compute=0,output=0;
    std::uint64_t samples=0,blocks=0;
    double audioSeconds=0,prepareSeconds=0,resetSeconds=0;
    std::uint64_t prepareCalls=0,resetCalls=0;
    ResetBreakdown resetDetail;
};
// Instrument the actual adapter calls without changing state/reset, block boundaries or DSP.
class TimedDeepProcessor final:public Processor{
    Processor& inner_; DeepTiming& time_; double rate_;
public:
    TimedDeepProcessor(Processor& p,DeepTiming& t,double rate):inner_(p),time_(t),rate_(rate){}
    void prepare(ProcessSpec s)override{auto start=DeepClock::now();inner_.prepare(s);auto elapsed=deepSeconds(start);time_.setup+=elapsed;time_.prepareSeconds+=elapsed;++time_.prepareCalls;rate_=s.sampleRate;}
    void reset()override{auto start=DeepClock::now();inner_.reset();auto elapsed=deepSeconds(start);time_.setup+=elapsed;time_.resetSeconds+=elapsed;++time_.resetCalls;auto d=inner_.lastResetBreakdown();time_.resetDetail.flushSeconds+=d.flushSeconds;time_.resetDetail.hostSeconds+=d.hostSeconds;time_.resetDetail.fullCalls+=d.fullCalls;time_.resetDetail.lightCalls+=d.lightCalls;}
    void process(std::span<double> b)override{auto start=DeepClock::now();inner_.process(b);time_.process+=deepSeconds(start);account(b.size());}
    void processStereo(std::span<double> l,std::span<double> r)override{auto start=DeepClock::now();inner_.processStereo(l,r);time_.process+=deepSeconds(start);account(l.size());}
    std::size_t latency()const override{return inner_.latency();}
    bool supportsStereo()const override{return inner_.supportsStereo();}
private:
    void account(std::size_t frames){time_.samples+=frames;++time_.blocks;if(rate_>0)time_.audioSeconds+=frames/rate_;}
};
}
