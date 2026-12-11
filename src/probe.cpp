// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/editor_session.hpp"
#include "opa/null_test.hpp"
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#ifdef OPA_WITH_VST3
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <memory>
static juce::File stateFile(const std::string& path){
    return juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(path.c_str()));
}
static void loadState(juce::AudioPluginInstance& plugin,const juce::File& file){
    if(!file.existsAsFile())return;
    juce::MemoryBlock bytes;
    if(file.getSize()>64*1024*1024||!file.loadFileAsData(bytes))throw std::runtime_error("Cannot read plugin state");
    if(bytes.getSize())plugin.setStateInformation(bytes.getData(),static_cast<int>(bytes.getSize()));
}
static void saveState(juce::AudioPluginInstance& plugin,const juce::File& file){
    juce::MemoryBlock bytes;plugin.getStateInformation(bytes);
    if(bytes.getSize()==0||bytes.getSize()>64*1024*1024||!file.replaceWithData(bytes.getData(),bytes.getSize()))
        throw std::runtime_error("Cannot save plugin state");
}
class EditorWindow final : public juce::DocumentWindow {
public:
    explicit EditorWindow(juce::AudioPluginInstance& plugin,juce::String title={})
        :DocumentWindow(title.isEmpty()?plugin.getName():title,juce::Colour(0xff20252d),juce::DocumentWindow::closeButton){
        auto* editor=plugin.createEditorIfNeeded();
        if(!editor)editor=new juce::GenericAudioProcessorEditor(plugin);
        setUsingNativeTitleBar(true);setContentOwned(editor,true);
        setResizable(editor->isResizable(),false);
        centreWithSize(juce::jmax(320,editor->getWidth()),juce::jmax(160,editor->getHeight()));
        setVisible(true);toFront(true);
    }
    void closeButtonPressed()override{setVisible(false);juce::MessageManager::getInstance()->stopDispatchLoop();}
};
class Vst3Processor final : public opa::Processor {
    std::unique_ptr<juce::AudioPluginInstance> instance_;
    juce::AudioBuffer<float> buffer_;
    bool prepared_=false;
    opa::ProcessSpec preparedSpec_{};
public:
    explicit Vst3Processor(std::unique_ptr<juce::AudioPluginInstance> instance):instance_(std::move(instance)){}
    ~Vst3Processor() override { if(prepared_) instance_->releaseResources(); }
    void prepare(opa::ProcessSpec spec) override {
        if(prepared_&&spec.sampleRate==preparedSpec_.sampleRate&&spec.blockSize==preparedSpec_.blockSize)return;
        if(prepared_) {flushEditorChanges();instance_->releaseResources();prepared_=false;}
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
        instance_->prepareToPlay(spec.sampleRate,static_cast<int>(spec.blockSize));prepared_=true;preparedSpec_=spec;
    }
    juce::AudioPluginInstance& instance(){return *instance_;}
    void flushEditorChanges(){if(prepared_){std::vector<double> silence(static_cast<std::size_t>(std::max(1,buffer_.getNumSamples())));process(silence);}}
    void reset() override {flushEditorChanges();instance_->reset();}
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
class SessionTimer final:private juce::Timer {
    opa::EditorSession& session;Vst3Processor& processor;EditorWindow& window;
    bool failed_=false;
    void timerCallback()override{
        try{if(session.takeRaise())window.toFront(true);if(session.tick(processor))return;}catch(const std::exception& e){failed_=true;std::cerr<<e.what()<<'\n';}
        stopTimer();juce::MessageManager::getInstance()->stopDispatchLoop();
    }
public:
    bool failed()const{return failed_;}
    SessionTimer(opa::EditorSession& s,Vst3Processor& p,EditorWindow& w):session(s),processor(p),window(w){startTimer(20);}
};
#endif
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
static std::string utf8(const wchar_t* value) {
    int size=WideCharToMultiByte(CP_UTF8,0,value,-1,nullptr,0,nullptr,nullptr);
    if(size<=0)throw std::runtime_error("Invalid UTF-16 argument");
    std::string s(static_cast<std::size_t>(size),'\0');
    WideCharToMultiByte(CP_UTF8,0,value,-1,s.data(),size,nullptr,nullptr);s.pop_back();return s;
}
int wmain(int argc,wchar_t** argv)
#else
int main(int argc,char** argv)
#endif
{
    try {
        std::vector<std::string> a;
        for(int i=1;i<argc;++i)
#ifdef _WIN32
            a.push_back(utf8(argv[i]));
#else
            a.emplace_back(argv[i]);
#endif
        if(a.empty())throw std::invalid_argument("Missing probe mode");
        auto mode=a[0];
        if(mode=="--reference"||mode=="--linear-reference"){
            opa::ReferenceGain gain(0.5);
            opa::emitMeasurement(gain,mode=="--linear-reference",opa::parseSettings(std::vector<std::string>(a.begin()+1,a.end())));return 0;
        }
#ifdef OPA_WITH_VST3
        if(mode=="--chain-vst3"||mode=="--steady-chain-vst3"||mode=="--capture-vst3"){
            bool capture=mode=="--capture-vst3";std::size_t first=capture?8:6;
            if(a.size()<first||(a.size()-first)%5!=0||(a.size()-first)/5>6)throw std::invalid_argument("Expected rate block fft dBFS frequency followed by --stage path index state|- bypass");
            juce::ScopedJuceInitialiser_GUI gui;
            juce::AudioPluginFormatManager manager;
            auto* format=new juce::VST3PluginFormat();manager.addFormat(format);
            auto settings=opa::parseSettings(std::vector<std::string>(a.begin()+1,a.begin()+6));
            settings.steady=mode=="--steady-chain-vst3";
            opa::SerialChain chain;
            for(std::size_t i=first;i<a.size();i+=5){
                if(a[i]!="--stage"||(a[i+4]!="0"&&a[i+4]!="1"))throw std::invalid_argument("Invalid chain stage");
                if(a[i+4]=="1")continue;
                juce::OwnedArray<juce::PluginDescription> types;
                format->findAllTypesForFile(types,stateFile(a[i+1]).getFullPathName());
                std::size_t used=0;auto index=std::stoi(a[i+2],&used);
                if(used!=a[i+2].size()||index<0||index>=types.size())throw std::runtime_error("Invalid VST3 chain plugin index");
                juce::String error;auto plugin=manager.createPluginInstance(*types[index],settings.spec.sampleRate,static_cast<int>(settings.spec.blockSize),error);
                if(!plugin)throw std::runtime_error("Chain plugin "+a[i+1]+": "+error.toStdString());
                if(a[i+3]!="-"){auto file=stateFile(a[i+3]);if(!file.existsAsFile())throw std::runtime_error("Chain state file missing");loadState(*plugin,file);}
                chain.add(std::make_unique<Vst3Processor>(std::move(plugin)));
            }
            if(capture){auto input=opa::readNullAudio(std::filesystem::u8path(a[6]));opa::writeNullAudio(std::filesystem::u8path(a[7]),opa::captureNull(chain,settings.spec,input));std::cout<<"capture_end=1\n";}
            else opa::emitMeasurement(chain,true,settings);return 0;
        }
        if(a.size()>=2&&(mode=="--scan"||mode=="--vst3"||mode=="--linear-vst3"||mode=="--edit-vst3"||mode=="--edit-vst3-smoke"||mode=="--set-vst3-param"||mode=="--session-vst3")) {
            juce::ScopedJuceInitialiser_GUI gui;
            juce::AudioPluginFormatManager manager;
            auto* format=new juce::VST3PluginFormat();
            manager.addFormat(format);
            juce::OwnedArray<juce::PluginDescription> types;
            auto path=juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(a[1].c_str()));
            format->findAllTypesForFile(types,path.getFullPathName());
            if(types.isEmpty())throw std::runtime_error("No VST3 types found");
            if(mode=="--scan"){
                for(int i=0;i<types.size();++i)std::cout<<i<<"\t"<<types[i]->name<<"\n";
                return 0;
            }
            int index=a.size()>=3?std::stoi(a[2]):0;
            if(index<0||index>=types.size())throw std::runtime_error("Plugin index out of range");
            bool sessionMode=mode=="--session-vst3";
            bool editing=mode=="--edit-vst3"||mode=="--edit-vst3-smoke",setting=mode=="--set-vst3-param";
            std::vector<std::string> options;
            std::string state;
            if(sessionMode){
                if(a.size()!=5)throw std::invalid_argument("Expected session directory and state path");state=a[4];
            }else if(editing||setting){
                if(a.size()!=(editing?4:6))throw std::invalid_argument("Expected plugin, index, state path and optionally parameter index/value");
                state=a[3];
            }else{
                for(std::size_t i=3;i<a.size();++i){
                    if(a[i]=="--state"){
                        if(++i>=a.size()||!state.empty())throw std::invalid_argument("Invalid state option");
                        state=a[i];
                    }else options.push_back(a[i]);
                }
            }
            auto settings=opa::parseSettings(options);
            juce::String error;
            auto instance=manager.createPluginInstance(*types[index],settings.spec.sampleRate,static_cast<int>(settings.spec.blockSize),error);
            if(!instance)throw std::runtime_error(error.toStdString());
            if(!state.empty()){
                if(!editing&&!setting&&!sessionMode&&!stateFile(state).existsAsFile())throw std::runtime_error("Requested plugin state missing");
                loadState(*instance,stateFile(state));
            }
            if(sessionMode){
                Vst3Processor p(std::move(instance));
                p.prepare(settings.spec);
                opa::EditorSession session(std::filesystem::u8path(a[3]));
                {EditorWindow window(p.instance(),stateFile(a[3]).getChildFile("title").loadFileAsString().trim());SessionTimer timer(session,p,window);session.ready();
                 juce::MessageManager::getInstance()->runDispatchLoop();if(timer.failed())throw std::runtime_error("Editor session failed");}
                p.flushEditorChanges();saveState(p.instance(),stateFile(state));std::cout<<"state_saved=1\n";return 0;
            }
            if(editing){
                {EditorWindow window(*instance);
                 if(mode=="--edit-vst3-smoke")juce::Timer::callAfterDelay(150,[]{juce::MessageManager::getInstance()->stopDispatchLoop();});
                 juce::MessageManager::getInstance()->runDispatchLoop();}
                saveState(*instance,stateFile(state));std::cout<<"state_saved=1\n";return 0;
            }
            if(setting){
                auto idx=std::stoi(a[4]);auto v=std::stod(a[5]);
                auto& parameters=instance->getParameters();
                if(idx<0||idx>=parameters.size()||!std::isfinite(v)||v<0||v>1)
                    throw std::invalid_argument("Invalid normalized VST3 parameter");
                auto* parameter=parameters[idx];parameter->beginChangeGesture();
                parameter->setValueNotifyingHost(static_cast<float>(v));parameter->endChangeGesture();
                // VST3 parameter changes can be queued until the next processing block.
                instance->setRateAndBufferSizeDetails(48000,512);
                instance->prepareToPlay(48000,512);
                juce::AudioBuffer<float> silence(juce::jmax(instance->getTotalNumInputChannels(),instance->getTotalNumOutputChannels()),512);
                silence.clear();juce::MidiBuffer midi;instance->processBlock(silence,midi);instance->releaseResources();
                saveState(*instance,stateFile(state));std::cout<<"state_saved=1\n";return 0;
            }
            Vst3Processor p(std::move(instance));
            opa::emitMeasurement(p,mode=="--linear-vst3",settings);return 0;
        }
#endif
        throw std::invalid_argument("Usage: opa_probe --reference | --linear-reference | --scan PATH | --vst3 PATH [INDEX] | --linear-vst3 PATH [INDEX]; measurement commands accept rate block fft dBFS");
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
