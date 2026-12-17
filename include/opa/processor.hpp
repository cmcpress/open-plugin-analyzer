// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstddef>
#include <span>
#include <vector>
#include <memory>
#include <stdexcept>
namespace opa {
struct ProcessSpec { double sampleRate=48000; std::size_t blockSize=512; };
struct ResetBreakdown { double flushSeconds=0,hostSeconds=0; unsigned fullCalls=0,lightCalls=0; };
class Processor {
public:
    virtual ~Processor()=default;
    virtual void prepare(ProcessSpec)=0;
    virtual void reset()=0;
    virtual ResetBreakdown lastResetBreakdown()const{return {};} 
    // In-place, mono input duplicated by a stereo adapter if needed.
    virtual void process(std::span<double> block)=0;
    virtual bool supportsStereo() const { return false; }
    virtual void processStereo(std::span<double>,std::span<double>){throw std::runtime_error("Stereo processing unavailable");}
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
// Same acquisition and full-band THD/THD+N mathematics, without
// allocating unused display spectrum, waveform or individual harmonic rows.
struct HarmonicMetrics { ToneResult tone; double thdnRatio; };
HarmonicMetrics measureHarmonicMetrics(Processor&,ProcessSpec,double requestedHz,double inputPeak,std::size_t fftSize=65536);
struct AliasPoint { std::size_t order; double originalHz, foldedHz, dbc; };
struct AliasResult {
    HarmonicResult measured;
    std::vector<AliasPoint> candidates;
    double candidateRatio=0;
    std::size_t ambiguousCount=0;
};
// Coherent single-tone harmonic foldback identification, orders 2 through 20.
AliasResult measureAliasing(Processor&,ProcessSpec,double requestedHz,double inputPeak,std::size_t fftSize=65536);
struct DynamicsPoint { double inputDb, outputDb, gainDb; };
struct EnvelopePoint { double ms, inputDb, outputDb, gainDb; };
struct DynamicsResult {
    double actualHz=0, attackMs=-1, releaseMs=-1, baselineGainDb=0, highGainDb=0, recoveredGainDb=0;
    std::size_t latencySamples=0;
    std::vector<DynamicsPoint> curve;
    std::vector<EnvelopePoint> envelope;
};
// Independent steady-state sine levels and a continuous low/high/low stepped tone.
// Timing is first 63.2% crossing in measured dB gain, or -1 when not observable.
DynamicsResult measureDynamics(Processor&,ProcessSpec,double requestedHz,
    double lowDb=-36,double highDb=-6,double settleSeconds=1.0,double holdSeconds=1.0,double releaseSeconds=2.0);
struct ResponsePoint { double hz, db, phaseDegrees, unwrappedDegrees; };
struct ResponseResult { std::size_t latencySamples; std::vector<ResponsePoint> points; };
// Difference of positive and negative impulses, after equal silence warmup.
// Raw phase includes reported latency; response is exact for time-invariant linear effects.
ResponseResult measureResponse(Processor&, ProcessSpec, double inputPeak, std::size_t fftSize=65536);
// Stepped coherent tones with continuous settling; measures fundamental response at the chosen peak.
ResponseResult measureSteadyResponse(Processor&,ProcessSpec,double inputPeak);
// Incremental periodic broadband excitation: all non-DC FFT bins have equal input magnitude.
class BroadbandResponse {
    ProcessSpec spec_;
    std::size_t latency_,offset_=0,settle_,n_;
    std::vector<double> signal_,output_,block_;
public:
    BroadbandResponse(Processor&,ProcessSpec,double peak,bool initialize=true);
    bool advance(Processor&,std::size_t maxSamples=8192);
    ResponseResult result()const;
};
ResponseResult measureBroadbandResponse(Processor&,ProcessSpec,double peak);
// Only measurement-domain unavailability may be skipped in a sweep.
enum class ImdUnavailableReason { toneBins=1, silentCarriers=2, ambiguousProducts=3, invalidPair=4 };
class ImdUnavailable:public std::runtime_error {
public:
    ImdUnavailableReason reason;
    ImdUnavailable(ImdUnavailableReason r,const char* message):std::runtime_error(message),reason(r){}
};
struct ImdProduct {int m,n,order;double hz,dbfs,dbc;};
struct ImdResult {
    double f1=0,f2=0,input1=0,input2=0,output1=0,output2=0,ratio2=0,ratio3=0,total=0,sidebandRatio=0;
    std::size_t latencySamples=0,excluded=0;
    std::vector<ImdProduct> products;
    std::vector<SpectrumPoint> spectrum;
};
// One coherent capture split into bounded batches; processing stays on the owning thread.
class ImdCapture {
    ProcessSpec spec_;
    long long k1_=0,k2_=0;
    std::size_t n_=0,warm_=0,offset_=0;
    bool includeSpectrum_=true;
    ImdResult result_;
    std::vector<double> signal_,block_,capture_;
public:
    ImdCapture(Processor&,ProcessSpec,double f1,double f2,double ratio,double level,std::size_t n,bool includeSpectrum);
    bool advance(Processor&,std::size_t maxSamples=32768);
    ImdResult finish(Processor&);
};
ImdResult measureImd(Processor&,ProcessSpec,double f1,double f2,double amplitudeRatio,double combinedPeak,std::size_t fftSize=65536,bool includeSpectrum=true);
struct PerformanceResult {
    double prepareMs=0,meanUs=0,p95Us=0,maxUs=0,deadlinePercent=0,realtimeFactor=0;
    std::size_t latencySamples=0;
    std::vector<double> blockUs;
};
PerformanceResult measurePerformance(Processor&,ProcessSpec,double inputPeak);
struct KernelPoint {std::size_t order;double hz,db,phaseDegrees;};
struct HammersteinResult {
    std::size_t latencySamples=0;
    double validationResidualRatio=0;
    std::vector<KernelPoint> points;
};
// Polynomial impulse identification of generalized Hammerstein branches 1..7.
// Scaled input u=x/inputPeak; branch kernels represent output for powers of u.
HammersteinResult measureHammerstein(Processor&,ProcessSpec,double inputPeak,std::size_t fftSize=65536);
// Serial measurement chain; stereo path preserves both channels through every stage. Owns its stages; bypassed stages are not processed.
class SerialChain final:public Processor {
    struct Stage {std::unique_ptr<Processor> processor;bool bypass=false;};
    std::vector<Stage> stages_;
public:
    void add(std::unique_ptr<Processor> p,bool bypass=false){
        if(!p||stages_.size()>=6)throw std::invalid_argument("Chain supports 1-6 non-null stages");
        stages_.push_back({std::move(p),bypass});
    }
    void prepare(ProcessSpec s)override{for(auto& stage:stages_)if(!stage.bypass)stage.processor->prepare(s);}
    void reset()override{for(auto& stage:stages_)if(!stage.bypass)stage.processor->reset();}
    void process(std::span<double> b)override{for(auto& stage:stages_)if(!stage.bypass)stage.processor->process(b);}
    bool supportsStereo()const override{for(auto& stage:stages_)if(!stage.bypass&&!stage.processor->supportsStereo())return false;return true;}
    void processStereo(std::span<double> l,std::span<double> r)override{if(l.size()!=r.size()||!supportsStereo())throw std::runtime_error("Every active chain stage must support stereo I/O");for(auto& stage:stages_)if(!stage.bypass)stage.processor->processStereo(l,r);}
    std::size_t latency()const override{std::size_t result=0;for(auto& stage:stages_)if(!stage.bypass){auto n=stage.processor->latency();if(n>static_cast<std::size_t>(-1)-result)throw std::runtime_error("Chain latency overflow");result+=n;}return result;}
};
class ReferenceGain final : public Processor {
    double gain_;
public:
    explicit ReferenceGain(double gain):gain_(gain){}
    void prepare(ProcessSpec) override {}
    void reset() override {}
    void process(std::span<double> block) override { for(auto& x:block) x*=gain_; }
    bool supportsStereo() const override {return true;}
    void processStereo(std::span<double> l,std::span<double> r) override {if(l.size()!=r.size())throw std::invalid_argument("Mismatched stereo blocks");process(l);process(r);}
    std::size_t latency() const override { return 0; }
};
}
