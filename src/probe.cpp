// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#ifdef OPA_WITH_VST3
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <memory>
class Vst3Processor final : public opa::Processor {
    std::unique_ptr<juce::AudioPluginInstance> instance_;
    juce::AudioBuffer<float> buffer_;
    bool prepared_=false;
public:
    explicit Vst3Processor(std::unique_ptr<juce::AudioPluginInstance> instance):instance_(std::move(instance)){}
    ~Vst3Processor() override { if(prepared_) instance_->releaseResources(); }
    void prepare(opa::ProcessSpec spec) override {
        if(prepared_) {instance_->releaseResources();prepared_=false;}
        auto layout=instance_->getBusesLayout();
        if(layout.inputBuses.isEmpty()||layout.outputBuses.isEmpty())
            throw std::runtime_error("Audio effect with input and output required");
        for(auto& bus:layout.inputBuses) bus=juce::AudioChannelSet::disabled();
        for(auto& bus:layout.outputBuses) bus=juce::AudioChannelSet::disabled();
        layout.inputBuses.getReference(0)=juce::AudioChannelSet::stereo();
        layout.outputBuses.getReference(0)=juce::AudioChannelSet::stereo();
        if(!instance_->setBusesLayout(layout)) {
            layout.inputBuses.getReference(0)=juce::AudioChannelSet::mono();
            layout.outputBuses.getReference(0)=juce::AudioChannelSet::mono();
            if(!instance_->setBusesLayout(layout)) throw std::runtime_error("Unsupported bus layout");
        }
        instance_->setRateAndBufferSizeDetails(spec.sampleRate,static_cast<int>(spec.blockSize));
        instance_->setNonRealtime(true);
        instance_->setProcessingPrecision(juce::AudioProcessor::singlePrecision);
        buffer_.setSize(std::max(instance_->getTotalNumInputChannels(),instance_->getTotalNumOutputChannels()),static_cast<int>(spec.blockSize));
        instance_->prepareToPlay(spec.sampleRate,static_cast<int>(spec.blockSize));prepared_=true;
    }
    void reset() override {instance_->reset();}
    std::size_t latency() const override {return static_cast<std::size_t>(std::max(0,instance_->getLatencySamples()));}
    void process(std::span<double> block) override {
        buffer_.setSize(buffer_.getNumChannels(),static_cast<int>(block.size()),false,false,true);
        buffer_.clear();
        for(int c=0;c<instance_->getTotalNumInputChannels();++c)
            for(std::size_t i=0;i<block.size();++i) buffer_.setSample(c,static_cast<int>(i),static_cast<float>(block[i]));
        juce::MidiBuffer midi;
        instance_->processBlock(buffer_,midi);
        for(std::size_t i=0;i<block.size();++i) block[i]=buffer_.getSample(0,static_cast<int>(i));
    }
};
#endif
static void print(const opa::ToneResult& r) {
    std::cout<<std::fixed<<std::setprecision(8)<<"frequency_hz="<<r.frequencyHz
             <<"\ngain_db="<<r.gainDb<<"\nthd_ratio="<<r.thdRatio
             <<"\nlatency_samples="<<r.latencySamples<<"\n";
}
int main(int argc,char** argv) {
    try {
        if(argc==2 && std::string(argv[1])=="--reference") {
            opa::ReferenceGain gain(0.5);
            print(opa::measureTone(gain,{},1000,0.5));return 0;
        }
#ifdef OPA_WITH_VST3
        if(argc>=3 && (std::string(argv[1])=="--scan"||std::string(argv[1])=="--vst3")) {
            juce::ScopedJuceInitialiser_GUI gui;
            juce::AudioPluginFormatManager manager;
            auto* format=new juce::VST3PluginFormat();
            manager.addFormat(format);
            juce::OwnedArray<juce::PluginDescription> types;
            auto path=juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[2]));
            format->findAllTypesForFile(types,path.getFullPathName());
            if(types.isEmpty()) throw std::runtime_error("No VST3 types found");
            if(std::string(argv[1])=="--scan") {
                for(int i=0;i<types.size();++i) std::cout<<i<<"\t"<<types[i]->name<<"\n";
                return 0;
            }
            int index=argc>=4?std::stoi(argv[3]):0;
            if(index<0||index>=types.size()) throw std::runtime_error("Plugin index out of range");
            juce::String error;
            auto instance=manager.createPluginInstance(*types[index],48000,512,error);
            if(!instance) throw std::runtime_error(error.toStdString());
            Vst3Processor p(std::move(instance));
            print(opa::measureTone(p,{},1000,0.5));return 0;
        }
#endif
        std::cerr<<"Usage: opa_probe --reference";
#ifdef OPA_WITH_VST3
        std::cerr<<" | --scan PATH | --vst3 PATH [INDEX]";
#endif
        std::cerr<<"\n";return 2;
    } catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}
