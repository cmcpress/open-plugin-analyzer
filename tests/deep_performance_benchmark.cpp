// SPDX-License-Identifier: AGPL-3.0-only
// Opt-in synthetic benchmark. Not a real commercial-plugin throughput claim.
#include "opa/processor.hpp"
#include "opa/dsp.hpp"
#include "opa/null_test.hpp"
#include <chrono>
#include <iostream>
#include <iomanip>
#include <filesystem>
#include <bit>
using namespace opa;
using Clock=std::chrono::steady_clock;
static double passed(Clock::time_point t){return std::chrono::duration<double>(Clock::now()-t).count();}
int main(int argc,char** argv){
    if(argc!=2){std::cerr<<"Usage: opa_deep_performance_benchmark TEMP_WAV_PATH\n";return 2;}
    ProcessSpec spec{48000,512};ReferenceGain p(.5);p.prepare(spec);
    std::uint64_t hash=14695981039346656037ull;
    auto add=[&](double x){hash^=std::bit_cast<std::uint64_t>(x);hash*=1099511628211ull;};
    auto start=Clock::now();
    for(int k=0;k<80;++k){auto r=measureHarmonics(p,spec,1000.,.25,65536,20);add(r.tone.gainDb);add(r.thdnRatio);for(auto& point:r.harmonics){add(point.dbfs);add(point.dbc);}for(auto& point:r.waveform){add(point.input);add(point.output);}}
    std::cout<<std::setprecision(10)<<"harmonic_seconds="<<passed(start)<<" hash="<<std::hex<<hash<<std::dec<<"\n";
    auto a=makeNullSignal(spec,.25,1000,NullSignal::multitone,2);makeStereoNullSignal(a,96000);
    start=Clock::now();
    for(int k=0;k<50;++k)writeFloatWav(argv[1],a.rate,a.samples,a.right);
    std::cout<<"wav_seconds="<<passed(start)<<"\n";
    start=Clock::now();
#ifdef CACHED
    SineStimulusCache cache;SineCacheScope scope(cache);
#endif
    double sum=0;for(int k=0;k<400;++k){auto tone=sine(65536,137+(k%20),.25);sum+=tone[12345];}
    std::cout<<"tone_seconds="<<passed(start)<<" sum="<<std::setprecision(17)<<sum<<"\n";
}
