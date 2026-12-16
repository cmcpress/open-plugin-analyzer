// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/dynamics_extended.hpp"
#include "opa/noise.hpp"
#include "opa/reverb.hpp"
#include "opa/deep_analysis.hpp"
#include <array>
#include <iostream>
#include <utility>
// A deterministic linear FIR with reported delay and genuine pre-latency tap.
// Mimics a fixed-block DSP which returns silence on an unsupported short block.
class FixedBlockFir final:public opa::Processor {
    std::array<double,112> ring{};
    std::size_t cursor=0,block=0;
public:
    void prepare(opa::ProcessSpec s)override{block=s.blockSize;}
    void reset()override{ring.fill(0);cursor=0;}
    std::size_t latency()const override{return 111;}
    void process(std::span<double> x)override{
        bool shortBlock=x.size()!=block;
        for(auto& v:x){
            ring[cursor]=v;
            auto y=.75*ring[(cursor+1)%ring.size()]+.25*ring[(cursor+2)%ring.size()];
            cursor=(cursor+1)%ring.size();v=shortBlock?0.:y;
        }
    }
};
static void check(bool ok,const char* label){if(!ok)throw std::runtime_error(label);}
int main(){try{
    for(auto block:{512u,127u}){
        opa::ProcessSpec spec{48000,block};FixedBlockFir p;
        auto h=opa::measureHarmonics(p,spec,1000,std::pow(10.,-18./20),65536);
        double omega=2*std::numbers::pi*h.tone.frequencyHz/spec.sampleRate;
        double expected=20*std::log10(std::hypot(.75+.25*std::cos(omega),.25*std::sin(omega)));
        std::cout<<"block "<<block<<" THD+N "<<h.thdnRatio<<" gain "<<h.tone.gainDb<<'\n';
        check(h.thdnRatio<1e-9&&h.tone.thdRatio<1e-9&&std::abs(h.tone.gainDb-expected)<1e-8,"linear FIR harmonic accuracy");
        auto d=opa::measureDynamicCapture(p,spec,1000,-36,-6,.25,.5,1,0,false);
        check(d.attack<0&&d.release<0&&std::abs(d.recovered-d.base)<1e-8,"linear FIR step timing");
        auto ramp=opa::measureDynamicCapture(p,spec,1000,-36,-6,.25,.5,1,0,true);
        check(!ramp.fit.valid&&ramp.points.size()==1750&&std::abs(ramp.points.back().gain-ramp.points[ramp.points.size()-2].gain)<.01,"linear FIR ramp endpoint");
        auto noise=opa::measureNoise(p,spec,8192,8,0,true,1000,.125,.25);
        check(noise.rms<1e-12,"linear FIR driven noise");
        auto silence=opa::measureNoise(p,spec,8192,8,0,false,1000,.125,.25);
        check(silence.rms==0,"linear FIR silence");
        auto legacy=opa::measureDynamics(p,spec,1000,-36,-6,.25,.5,1);
        check(legacy.attackMs<0&&legacy.releaseMs<0,"linear FIR legacy step timing");
        auto ir=opa::captureReverb(p,spec,.5,1,.25,0);
        check(ir.stimulusOrigin&&ir.latency==111&&ir.impulse.size()==48111,"full IR origin and length");
        check(ir.impulse[110]==.125f&&ir.impulse[111]==.375f,"measured pre-latency tap");
        std::ostringstream wire;opa::emitReverb(ir,wire);
        check(opa::reverbField(wire.str(),"reverb_version")=="2"&&opa::decodeReverbRaw(wire.str(),48111)==ir.impulse,"IR wire roundtrip");
        auto response=opa::measureResponse(p,spec,.5,65536);
        std::vector<double> causal(65536);
        for(std::size_t i=0;i<ir.impulse.size();++i)causal[i]=ir.impulse[i]/ir.peak;
        auto spectrum=opa::fft(causal);
        for(std::size_t k:{100u,1365u,10000u})
            check(std::abs(20*std::log10(std::abs(spectrum[k]))-response.points[k].db)<1e-9,"IR and signed impulse response agreement");
        auto swept=opa::captureReverb(p,spec,.5,1,.1,0,2);
        check(swept.impulse.size()==48111&&swept.impulse[110]>.08&&swept.impulse[111]>.25,"sweep preserves real delay and pre-latency");
        auto file=std::filesystem::temp_directory_path()/"opa-causal-ir-test.wav";
        opa::writeIrWav(file,ir,{false,false,true});
        check(std::filesystem::file_size(file)==56+48111*4,"causal WAV must not duplicate latency");
        std::filesystem::remove(file);
        // Exercise the dataset writer with a nonzero latency, checking actual raw float32 values.
        auto root=std::filesystem::temp_directory_path()/"opa-causal-deep-ir-test";
        std::filesystem::remove_all(root);std::filesystem::create_directory(root);
        auto jobs=opa::deepAnalysisPlan(opa::parseSettings({"48000",std::to_string(block),"65536","-6.020599913279624","1000"}),-6.020599913279624,"core");
        auto job=std::find_if(jobs.begin(),jobs.end(),[](const auto& j){return j.id=="reverb";});
        std::uint64_t used=0;
        check(job!=jobs.end()&&opa::exportDeepAnalysis(p,*job,root/"ir",used)=="complete","Deep IR export");
        std::ifstream wav(root/"ir"/"ir-path-0.wav",std::ios::binary);
        wav.seekg(56+110*4);auto readFloat=[&](){std::uint32_t bits=0;for(int i=0;i<4;++i)bits|=static_cast<std::uint32_t>(wav.get())<<(8*i);return std::bit_cast<float>(bits);};
        check(readFloat()==.125f&&readFloat()==.375f,"Deep IR preserves unnormalized pre-latency samples");wav.close();
        std::ifstream metadata(root/"ir"/"ir-metadata.csv");std::string meta((std::istreambuf_iterator<char>(metadata)),{});
        check(meta.find("48111,stimulus_launch,output_amplitude")!=std::string::npos,"Deep IR time origin metadata");
        metadata.close();std::filesystem::remove_all(root);
    }
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
