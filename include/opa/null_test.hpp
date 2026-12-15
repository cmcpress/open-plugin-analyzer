// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <filesystem>
#include <string>
#include <optional>
#include <array>
#include <cstdint>
namespace opa {
struct NullAudio {
    unsigned rate=48000;
    std::size_t latency=0;
    std::vector<double> samples;
    std::vector<double> right; // Empty for legacy mono.
};
constexpr std::size_t maxNullSamples=4000000;
enum class NullSignal { sine, sweep, multitone, white, pink, impulse };
NullAudio makeNullSignal(ProcessSpec,double peak,double hz,NullSignal,double seconds=2,std::uint32_t seed=0xabc12345u);
NullAudio captureNull(Processor&,ProcessSpec,const NullAudio&);
void writeNullAudio(const std::filesystem::path&,const NullAudio&);
NullAudio readNullAudio(const std::filesystem::path&);
void writeFloatWav(const std::filesystem::path&,unsigned rate,std::span<const double>,std::span<const double> right={});
void makeStereoNullSignal(NullAudio&,std::size_t activeSamples);
NullAudio nullBasis(const NullAudio&,int basis);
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
NullResult compareNull(const NullAudio& input,const NullAudio& a,const NullAudio& b,bool align=true,bool match=false,std::optional<double> linkedGain={});
struct StereoNullSummary {std::array<NullMetrics,4> raw,aligned,selected;double gain=1;bool gainValid=false;};
StereoNullSummary compareStereoNull(const NullAudio&,const NullAudio&,const NullAudio&,bool align,bool match);
std::string nullMetricsText(const NullAudio&,const NullAudio&,const NullAudio&,const NullResult&);
}
