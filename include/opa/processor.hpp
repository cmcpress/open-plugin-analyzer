// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstddef>
#include <span>
#include <vector>
namespace opa {
struct ProcessSpec { double sampleRate=48000; std::size_t blockSize=512; };
class Processor {
public:
    virtual ~Processor()=default;
    virtual void prepare(ProcessSpec)=0;
    virtual void reset()=0;
    // In-place, mono input duplicated by a stereo adapter if needed.
    virtual void process(std::span<double> block)=0;
    virtual std::size_t latency() const=0;
};
struct ToneResult { double frequencyHz; double gainDb; double thdRatio; std::size_t latencySamples; };
ToneResult measureTone(Processor&, ProcessSpec, double requestedHz, double inputPeak,
                       std::size_t fftSize=65536, std::size_t harmonics=10);
struct HarmonicPoint { std::size_t order; double hz, dbfs, dbc; };
struct WavePoint { double milliseconds, input, output; };
struct SpectrumPoint { double hz, dbfs; };
struct HarmonicResult {
    ToneResult tone;
    double thdnRatio, residualRatio, dc;
    std::vector<HarmonicPoint> harmonics;
    std::vector<WavePoint> waveform;
    std::vector<SpectrumPoint> spectrum;
};
HarmonicResult measureHarmonics(Processor&, ProcessSpec, double requestedHz, double inputPeak,
                                std::size_t fftSize=65536, std::size_t harmonics=10);
struct ResponsePoint { double hz, db, phaseDegrees, unwrappedDegrees; };
struct ResponseResult { std::size_t latencySamples; std::vector<ResponsePoint> points; };
// Difference of positive and negative impulses, after equal silence warmup.
// Raw phase includes reported latency; response is exact for time-invariant linear effects.
ResponseResult measureResponse(Processor&, ProcessSpec, double inputPeak, std::size_t fftSize=65536);
class ReferenceGain final : public Processor {
    double gain_;
public:
    explicit ReferenceGain(double gain):gain_(gain){}
    void prepare(ProcessSpec) override {}
    void reset() override {}
    void process(std::span<double> block) override { for(auto& x:block) x*=gain_; }
    std::size_t latency() const override { return 0; }
};
}
