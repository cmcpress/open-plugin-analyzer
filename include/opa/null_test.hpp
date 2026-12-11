// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <filesystem>
#include <string>
namespace opa {
struct NullAudio {
    unsigned rate=48000;
    std::size_t latency=0;
    std::vector<double> samples;
};
constexpr std::size_t maxNullSamples=4000000;
enum class NullSignal { sine, sweep, multitone, white, pink, impulse };
NullAudio makeNullSignal(ProcessSpec,double peak,double hz,NullSignal,double seconds=2);
NullAudio captureNull(Processor&,ProcessSpec,const NullAudio&);
void writeNullAudio(const std::filesystem::path&,const NullAudio&);
NullAudio readNullAudio(const std::filesystem::path&);
void writeFloatWav(const std::filesystem::path&,unsigned rate,std::span<const double>);
struct NullMetrics {
    double residualRms=0,referenceRms=0,peak=0,relativeDb=0;
    bool referenceSilent=false,perfect=false;
};
struct NullResult {
    NullMetrics raw,aligned,matched,selected;
    double gainFactor=1;
    bool gainFitAvailable=false,alignmentEnabled=true,matchingEnabled=false;
    std::vector<double> a,b,residual;
    std::vector<SpectrumPoint> spectrum;
};
NullResult compareNull(const NullAudio& input,const NullAudio& a,const NullAudio& b,bool align=true,bool match=false);
std::string nullMetricsText(const NullAudio&,const NullAudio&,const NullAudio&,const NullResult&);
}
