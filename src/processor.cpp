// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>
namespace opa {
ToneResult measureTone(Processor& p, ProcessSpec spec,double hz,double inputPeak,
                       std::size_t n,std::size_t harmonics) {
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       spec.blockSize==0||spec.blockSize>65536||!std::has_single_bit(n)||n<64||n>1048576||
       !std::isfinite(hz)||hz<=0||hz>=spec.sampleRate/4||
       !std::isfinite(inputPeak)||inputPeak<=0||inputPeak>1||harmonics<2)
        throw std::invalid_argument("Invalid measurement settings");
    auto bin=static_cast<std::size_t>(std::llround(hz*n/spec.sampleRate));
    if(bin==0||bin>(n-1)/4) throw std::invalid_argument("Frequency not resolvable for THD");
    p.prepare(spec); p.reset();
    auto latency=p.latency();
    if(latency>static_cast<std::size_t>(spec.sampleRate*10)) throw std::runtime_error("Latency exceeds 10 seconds");
    // Run a continuous coherent tone, discard >=1 second and reported latency.
    const auto warmup=static_cast<std::size_t>(std::ceil(spec.sampleRate))+latency;
    std::vector<double> result(n), block(spec.blockSize);
    for(std::size_t offset=0;offset<warmup+n;) {
        const auto count=std::min(spec.blockSize,warmup+n-offset);
        for(std::size_t i=0;i<count;++i)
            block[i]=inputPeak*std::sin(2*std::numbers::pi*static_cast<double>(bin)*
                static_cast<double>((offset+i)%n)/static_cast<double>(n));
        p.process(std::span<double>(block.data(),count));
        for(std::size_t i=0;i<count;++i) {
            if(!std::isfinite(block[i])) throw std::runtime_error("Non-finite plugin output");
            if(offset+i>=warmup) result[offset+i-warmup]=block[i];
        }
        offset+=count;
    }
    auto s=fft(result);
    auto fundamental=peak(s,bin);
    return {spec.sampleRate*bin/n,20*std::log10(fundamental/inputPeak),
            thd(s,bin,harmonics),latency};
}
ResponseResult measureResponse(Processor& p,ProcessSpec spec,double inputPeak,std::size_t n) {
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       spec.blockSize==0||spec.blockSize>65536||!std::has_single_bit(n)||n<64||n>1048576||
       !std::isfinite(inputPeak)||inputPeak<=0||inputPeak>1)
        throw std::invalid_argument("Invalid response settings");
    p.prepare(spec);
    const auto latency=p.latency();
    if(latency>=n)throw std::runtime_error("FFT capture too short for reported latency");
    // Start the impulse on a block boundary after at least one second of silence.
    auto warmup=((static_cast<std::size_t>(std::ceil(spec.sampleRate))+spec.blockSize-1)/spec.blockSize)*spec.blockSize;
    std::vector<double> impulse(n),block(spec.blockSize);
    for(double sign:{1.0,-1.0}) {
        p.reset();
        for(std::size_t offset=0;offset<warmup+n;) {
            auto count=std::min(spec.blockSize,warmup+n-offset);
            std::fill(block.begin(),block.end(),0.0);
            if(offset==warmup)block[0]=sign*inputPeak;
            p.process(std::span<double>(block.data(),count));
            for(std::size_t i=0;i<count;++i){
                if(!std::isfinite(block[i]))throw std::runtime_error("Non-finite plugin output");
                if(offset+i>=warmup)impulse[offset+i-warmup]+=sign*block[i]/(2*inputPeak);
            }
            offset+=count;
        }
    }
    if(p.latency()!=latency)throw std::runtime_error("Plugin latency changed during measurement");
    auto spectrum=fft(impulse);
    ResponseResult r{latency,{}};
    r.points.reserve(n/2+1);
    double prev=0,unwrapped=0;
    for(std::size_t k=0;k<=n/2;++k) {
        auto phase=std::arg(spectrum[k])*180/std::numbers::pi;
        if(k==0)unwrapped=phase;
        else unwrapped+=std::remainder(phase-prev,360.0);
        prev=phase;
        auto db=20*std::log10(std::max(1e-12,std::abs(spectrum[k])));
        r.points.push_back({spec.sampleRate*k/n,db,phase,unwrapped});
    }
    return r;
}
}
