// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/editor_session.hpp"
#include "opa/null_test.hpp"
#include "opa/deep_matrix.hpp"
#include "opa/deep_validation.hpp"
#include "opa/reset_qualification.hpp"
#ifdef OPA_MIXED_CHAIN
#include "opa/clap_chain.hpp"
#endif
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <algorithm>
#ifdef OPA_WITH_VST3
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#define JUCE_VST3HEADERS_INCLUDE_HEADERS_ONLY 1
#include <juce_audio_processors/format_types/juce_VST3Headers.h>
#include <algorithm>
#include <memory>
#include <cstring>
#include <functional>
#include <exception>
#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
static juce::File stateFile(const std::string& path){
    return juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(path.c_str()));
}
// Preserve opaque component/controller state plus host-visible automatable controls.
struct SavedParameter {int index;juce::String name;float value;};
using ParameterSnapshot=std::vector<SavedParameter>;
static constexpr int maxStateBytes=64*1024*1024;
static constexpr char stateMagic[]="OPAV3S02";
static ParameterSnapshot captureParameters(juce::AudioPluginInstance& plugin){
    ParameterSnapshot result;
    const auto& params=plugin.getParameters();
    for(int i=0;i<params.size();++i){
        auto* p=params[i];auto value=p->getValue();
        if(p->isAutomatable()&&!p->isMetaParameter()&&std::isfinite(value)&&value>=0.f&&value<=1.f)
            result.push_back({i,p->getName(256),value});
    }
    return result;
}
static void reportParameters(const char* action,const ParameterSnapshot& params){
    std::cout<<action<<"_count="<<params.size()<<'\n';
    for(std::size_t i=0;i<std::min<std::size_t>(params.size(),512);++i){
        auto& p=params[i];
        std::cout<<action<<"_parameter="<<p.index<<'|'<<p.name.replaceCharacters("\r\n","  ").toStdString()<<'|'<<std::setprecision(9)<<p.value<<'\n';
    }
}
static ParameterSnapshot loadState(juce::AudioPluginInstance& plugin,const juce::File& file){
    if(!file.existsAsFile())return {};
    juce::MemoryBlock bytes;
    if(file.getSize()>maxStateBytes||!file.loadFileAsData(bytes)||bytes.getSize()==0)throw std::runtime_error("Cannot read plugin state");
    if(bytes.getSize()<8||std::memcmp(bytes.getData(),stateMagic,8)!=0){
        plugin.setStateInformation(bytes.getData(),static_cast<int>(bytes.getSize()));
        std::cout<<"state_restore_legacy=1\n";return {};
    }
    juce::MemoryInputStream in(bytes,false);in.skipNextBytes(8);
    if(in.getNumBytesRemaining()<8)throw std::runtime_error("Truncated VST3 state envelope");
    auto rawSize=in.readInt(),count=in.readInt();
    if(rawSize<=0||count<0||count>65536||rawSize>in.getNumBytesRemaining())throw std::runtime_error("Invalid VST3 state envelope");
    juce::MemoryBlock raw(static_cast<std::size_t>(rawSize));
    if(in.read(raw.getData(),rawSize)!=rawSize)throw std::runtime_error("Truncated opaque state");
    ParameterSnapshot snapshot; snapshot.reserve(static_cast<std::size_t>(count));
    for(int i=0;i<count;++i){
        if(in.getNumBytesRemaining()<12)throw std::runtime_error("Truncated parameter snapshot");
        auto index=in.readInt();auto value=in.readFloat();auto length=in.readInt();
        if(index<0||!std::isfinite(value)||value<0||value>1||length<0||length>4096||length>in.getNumBytesRemaining())
            throw std::runtime_error("Invalid saved parameter");
        std::vector<char> name(static_cast<std::size_t>(length)+1,0);
        if(length&&in.read(name.data(),length)!=length)throw std::runtime_error("Truncated parameter name");
        snapshot.push_back({index,length?juce::String::fromUTF8(name.data(),length):juce::String{},value});
    }
    if(in.getNumBytesRemaining()!=0)throw std::runtime_error("Unexpected bytes in VST3 state envelope");
    plugin.setStateInformation(raw.getData(),rawSize);
    std::cout<<"state_restore_bytes="<<rawSize<<'\n';
    return snapshot;
}
static void saveState(juce::AudioPluginInstance& plugin,const juce::File& file,const ParameterSnapshot& snapshot){
    juce::MemoryBlock bytes;plugin.getStateInformation(bytes);
    if(bytes.getSize()==0||bytes.getSize()>maxStateBytes||snapshot.size()>65536)throw std::runtime_error("Cannot serialize plugin state");
    juce::MemoryOutputStream out;
    out.write(stateMagic,8);out.writeInt(static_cast<int>(bytes.getSize()));out.writeInt(static_cast<int>(snapshot.size()));
    out.write(bytes.getData(),bytes.getSize());
    for(auto& p:snapshot){
        auto length=p.name.getNumBytesAsUTF8();
        if(length>4096)throw std::runtime_error("Parameter name too long");
        out.writeInt(p.index);out.writeFloat(p.value);out.writeInt(static_cast<int>(length));out.write(p.name.toRawUTF8(),length);
    }
    if(out.getDataSize()>maxStateBytes||!file.replaceWithData(out.getData(),out.getDataSize()))throw std::runtime_error("Cannot save plugin state");
    std::cout<<"state_save_bytes="<<bytes.getSize()<<'\n';reportParameters("state_save",snapshot);
}
class EditorWindow final : public juce::DocumentWindow {
    bool background_;
    bool hideOnClose_=false;
#if JUCE_WINDOWS
    static bool outsideDesktop(HWND hwnd){
        RECT r{};if(!GetWindowRect(hwnd,&r))return false;
        RECT desktop{GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),0,0};
        desktop.right=desktop.left+GetSystemMetrics(SM_CXVIRTUALSCREEN);
        desktop.bottom=desktop.top+GetSystemMetrics(SM_CYVIRTUALSCREEN);
        RECT overlap{};return !IntersectRect(&overlap,&r,&desktop);
    }
    static bool parkWindow(HWND hwnd,bool frameChanged=false){
        RECT r{};if(!GetWindowRect(hwnd,&r))return false;
        if(!frameChanged&&outsideDesktop(hwnd))return true;
        // A mapped editor remains attached, without covering another app or
        // repeatedly moving the analyzer's foreground/Z-order.
        int x=GetSystemMetrics(SM_XVIRTUALSCREEN)-(r.right-r.left)-64;
        int y=GetSystemMetrics(SM_YVIRTUALSCREEN);
        return SetWindowPos(hwnd,nullptr,x,y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|(frameChanged?SWP_FRAMECHANGED:0))!=0;
    }
#endif
    void configureBackground(){
        if(!background_)return;
        setWantsKeyboardFocus(false);
        setBroughtToFrontOnMouseClick(false);
        setAlwaysOnTop(false);
#if JUCE_WINDOWS
        auto hwnd=static_cast<HWND>(getWindowHandle());
        if(!hwnd)throw std::runtime_error("Missing native measurement window");
        auto style=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        SetLastError(0);
        if(!SetWindowLongPtrW(hwnd,GWL_EXSTYLE,(style|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW)&~static_cast<LONG_PTR>(WS_EX_APPWINDOW))&&GetLastError()!=0)
            throw std::runtime_error("Cannot set background measurement window style");
        if(!parkWindow(hwnd,true))
            throw std::runtime_error("Cannot position measurement window offscreen");
#endif
    }
public:
    void keepBehind(){
        if(!background_)return;
#if JUCE_WINDOWS
        auto hwnd=static_cast<HWND>(getWindowHandle());
        if(hwnd&&!parkWindow(hwnd))throw std::runtime_error("Cannot keep measurement window offscreen");
#else
        toBack();
#endif
    }
    bool backgroundStyleOK()const{
#if JUCE_WINDOWS
        auto hwnd=static_cast<HWND>(getWindowHandle());
        if(!hwnd)return false;
        auto style=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
        return (style&WS_EX_NOACTIVATE)!=0&&(style&WS_EX_TOOLWINDOW)!=0&&(style&WS_EX_APPWINDOW)==0&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&outsideDesktop(hwnd);
#else
        return isVisible()&&isOnDesktop();
#endif
    }
    explicit EditorWindow(juce::AudioPluginInstance& plugin,juce::String title={},bool background=false,bool hideOnClose=false)
        :DocumentWindow(title.isEmpty()?plugin.getName():title,juce::Colour(0xff20252d),juce::DocumentWindow::closeButton),background_(background),hideOnClose_(hideOnClose){
        auto* editor=plugin.createEditorIfNeeded();
        if(!editor)editor=new juce::GenericAudioProcessorEditor(plugin);
        setUsingNativeTitleBar(true);setContentOwned(editor,true);
        setResizable(editor->isResizable(),false);
        centreWithSize(juce::jmax(320,editor->getWidth()),juce::jmax(160,editor->getHeight()));
        configureBackground();
        setVisible(true);
        if(background_)keepBehind();else toFront(true);
    }
    void closeButtonPressed()override{setVisible(false);if(!hideOnClose_)juce::MessageManager::getInstance()->stopDispatchLoop();}
};
class Vst3Processor final : public opa::Processor {
    std::unique_ptr<juce::AudioPluginInstance> instance_;
    juce::AudioBuffer<float> buffer_;
    bool prepared_=false;
    opa::ProcessSpec preparedSpec_{};
    ParameterSnapshot pending_;
    bool lightReset_=false;
    opa::ResetBreakdown resetDetail_;
public:
    explicit Vst3Processor(std::unique_ptr<juce::AudioPluginInstance> instance,const juce::File& state={}):instance_(std::move(instance)){
        if(state!=juce::File{})pending_=loadState(*instance_,state);
    }
    ~Vst3Processor() override { if(prepared_) instance_->releaseResources(); }
    void prepare(opa::ProcessSpec spec) override {
        if(prepared_&&spec.sampleRate==preparedSpec_.sampleRate&&spec.blockSize==preparedSpec_.blockSize)return;
        lightReset_=false;
        if(prepared_) {pending_=captureParameters(*instance_);flushEditorChanges();instance_->releaseResources();prepared_=false;}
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
        if(!pending_.empty()){
            auto& params=instance_->getParameters();
            for(auto& saved:pending_){
                if(saved.index>=params.size()||params[saved.index]->getName(256)!=saved.name)
                    throw std::runtime_error("VST3 parameter layout changed: "+saved.name.toStdString());
            }
            std::size_t changed=0;
            for(auto& saved:pending_){
                auto* parameter=params[saved.index];
                if(std::abs(parameter->getValue()-saved.value)>1e-6f)++changed;
                parameter->setValueNotifyingHost(saved.value);
            }
            flushEditorChanges();
            for(auto& saved:pending_)
                if(std::abs(params[saved.index]->getValue()-saved.value)>1e-5f)
                    throw std::runtime_error("VST3 parameter restore mismatch: "+saved.name.toStdString());
            std::cout<<"state_restore_corrected="<<changed<<'\n';reportParameters("state_restore",pending_);
            pending_.clear();
        }
    }
    juce::AudioPluginInstance& instance(){return *instance_;}
    void flushEditorChanges(){if(prepared_){std::vector<double> silence(static_cast<std::size_t>(std::max(1,buffer_.getNumSamples())));process(silence);}}
    // Only called synchronously by the offline Deep Capture owner thread; no
    // concurrent processBlock calls. JUCE's usual full reset remains default.
    bool nativeLightReset(){
        auto* component=static_cast<Steinberg::Vst::IComponent*>(instance_->getPlatformSpecificData());
        if(!component)return false;
        void* raw=nullptr;
        if(component->queryInterface(Steinberg::Vst::IAudioProcessor_iid,&raw)!=Steinberg::kResultOk||!raw)return false;
        auto* processor=static_cast<Steinberg::Vst::IAudioProcessor*>(raw);
        const auto stopped=processor->setProcessing(false);
        const auto started=processor->setProcessing(true);
        processor->release();
        return stopped==Steinberg::kResultOk&&started==Steinberg::kResultOk;
    }
    void fullReset(){flushEditorChanges();instance_->reset();}
    opa::ResetQualification qualifyLightReset(opa::ProcessSpec spec,const std::function<void()>& verify){
        lightReset_=false;
        auto before=captureParameters(*instance_);
        auto check=[&]{
            if(verify)verify();
            auto after=captureParameters(*instance_);
            if(after.size()!=before.size())throw std::runtime_error("Parameter layout changed during reset qualification");
            for(std::size_t i=0;i<before.size();++i)
                if(before[i].index!=after[i].index||before[i].name!=after[i].name||std::abs(before[i].value-after[i].value)>1e-6f)
                    throw std::runtime_error("Parameter changed during reset qualification");
        };
        auto result=opa::qualifyReset(*this,spec,[&]{fullReset();},[&]{flushEditorChanges();return nativeLightReset();},check);
        check();
        lightReset_=result.accepted();return result;
    }
    void reset() override {
        resetDetail_={};
        auto began=opa::DeepClock::now();flushEditorChanges();resetDetail_.flushSeconds=opa::deepSeconds(began);
        began=opa::DeepClock::now();
        if(lightReset_&&nativeLightReset())++resetDetail_.lightCalls;
        else {
            if(lightReset_){lightReset_=false;std::cerr<<"deep_light_reset_fallback=runtime-failure\n";}
            instance_->reset();++resetDetail_.fullCalls;
        }
        resetDetail_.hostSeconds=opa::deepSeconds(began);
    }
    opa::ResetBreakdown lastResetBreakdown()const override{return resetDetail_;}
    std::size_t latency() const override {return static_cast<std::size_t>(std::max(0,instance_->getLatencySamples()));}
    bool supportsStereo() const override {return prepared_&&instance_->getTotalNumInputChannels()==2&&instance_->getTotalNumOutputChannels()==2;}
    void processStereo(std::span<double> l,std::span<double> r) override {
        if(!supportsStereo()||l.size()!=r.size()||l.empty()||l.size()>preparedSpec_.blockSize)throw std::runtime_error("Invalid VST3 stereo block/layout");
        buffer_.setSize(2,static_cast<int>(l.size()),false,false,true);
        for(std::size_t i=0;i<l.size();++i){buffer_.setSample(0,static_cast<int>(i),static_cast<float>(l[i]));buffer_.setSample(1,static_cast<int>(i),static_cast<float>(r[i]));}
        juce::MidiBuffer midi;instance_->processBlock(buffer_,midi);
        for(std::size_t i=0;i<l.size();++i){l[i]=buffer_.getSample(0,static_cast<int>(i));r[i]=buffer_.getSample(1,static_cast<int>(i));}
    }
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
// Use the same native-editor and dispatched message-loop lifecycle as live measurements.
// Keeping windows alive during rendering is intentional: some plugins initialize DSP via their view.
class OfflineEditorRun final:private juce::Timer {
    std::function<void()> prime_, render_;
    std::exception_ptr error_;
    int ticks_=0;
    bool completed_=false;
    void timerCallback() override {
        try{
            prime_();
            if(++ticks_<8)return;
            stopTimer();
            render_();
            completed_=true;
        }catch(...){error_=std::current_exception();}
        stopTimer();
        juce::MessageManager::getInstance()->stopDispatchLoop();
    }
public:
    OfflineEditorRun(std::function<void()> prime,std::function<void()> render)
        :prime_(std::move(prime)),render_(std::move(render)){}
    void run(){
        startTimer(50);
        juce::MessageManager::getInstance()->runDispatchLoop();
        stopTimer();
        if(error_)std::rethrow_exception(error_);
        if(!completed_)throw std::runtime_error("Measurement cancelled before editor initialization completed");
    }
};
// JUCE's stopDispatchLoop is terminal for this MessageManager. A multi-point
// capture must keep one loop alive until the final point, not restart it.
class OfflineSweepRun final:private juce::Timer {
    std::function<bool()> step_;
    std::exception_ptr error_;
    bool completed_=false;
    void timerCallback() override {
        try{if(!step_())return;completed_=true;}
        catch(...){error_=std::current_exception();}
        stopTimer();
        juce::MessageManager::getInstance()->stopDispatchLoop();
    }
public:
    explicit OfflineSweepRun(std::function<bool()> step):step_(std::move(step)){}
    void run(){
        startTimer(50);
        juce::MessageManager::getInstance()->runDispatchLoop();
        stopTimer();
        if(error_)std::rethrow_exception(error_);
        if(!completed_)throw std::runtime_error("Capture interrupted before sweep completed");
    }
};
static void renderWithEditors(const std::vector<Vst3Processor*>& stages,opa::ProcessSpec spec,bool headless,bool showEditors,
                              const std::function<void()>& render){
    if(headless){std::cout<<"vst3_editor_compatibility=0\n";render();return;}
    std::vector<std::unique_ptr<EditorWindow>> windows;
    for(auto* p:stages){
        p->prepare(spec);
        reportParameters("editor_preopen",captureParameters(p->instance()));
        if(p->instance().hasEditor()){
            auto title="OPA measurement - "+p->instance().getName();
            windows.push_back(std::make_unique<EditorWindow>(p->instance(),title,!showEditors));
        }
    }
    std::cout<<"vst3_editor_compatibility=1\neditor_windows="<<windows.size()<<'\n';
    // Eight callbacks let native views attach, dispatch pending controller messages,
    // and process silent blocks before the actual measurement.
    OfflineEditorRun job([&]{for(auto& window:windows)window->keepBehind();for(auto* p:stages)p->flushEditorChanges();},[&]{
        std::cout<<"measurement_windows_background="<<!showEditors<<'\n';
#if JUCE_WINDOWS
        std::cout<<"measurement_windows_offscreen="<<!showEditors<<'\n';
#endif
        if(!showEditors){for(auto& window:windows){window->keepBehind();if(!window->backgroundStyleOK())throw std::runtime_error("Measurement editor is not attached as a visible background window");}}
        for(auto* p:stages)reportParameters("editor_ready",captureParameters(p->instance()));
        render();
    });
    job.run();
}
class ChainSessionTimer final:private juce::Timer{
    opa::EditorSession& session_;opa::SerialChain& chain_;std::vector<std::unique_ptr<EditorWindow>>& windows_;bool failed_=false;
    void timerCallback()override{
        try{if(session_.takeRaise())for(auto& w:windows_){w->setVisible(true);w->toFront(true);}if(session_.tick(chain_))return;}
        catch(const std::exception& e){failed_=true;std::cerr<<e.what()<<'\n';}
        stopTimer();juce::MessageManager::getInstance()->stopDispatchLoop();
    }
public:
    ChainSessionTimer(opa::EditorSession& s,opa::SerialChain& c,std::vector<std::unique_ptr<EditorWindow>>& w):session_(s),chain_(c),windows_(w){startTimer(20);}
    bool failed()const{return failed_;}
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
        bool headless=false,showEditors=false;
        std::filesystem::path imdProgress;
        if(auto flag=std::find(a.begin()+1,a.end(),"--imd-progress-dir");flag!=a.end()){
            if(flag+1==a.end())throw std::invalid_argument("Missing IMD progress directory");
            imdProgress=std::filesystem::u8path(*(flag+1));a.erase(flag,flag+2);
        }
        if(auto flag=std::find(a.begin()+1,a.end(),"--show-measurement-editors");flag!=a.end()){showEditors=true;a.erase(flag);}
        if(auto flag=std::find(a.begin()+1,a.end(),"--headless");flag!=a.end()){headless=true;a.erase(flag);}
        if(mode=="--reference"||mode=="--linear-reference"){
            opa::ReferenceGain gain(0.5);
            opa::emitOfflineMeasurement(gain,mode=="--linear-reference",opa::parseSettings(std::vector<std::string>(a.begin()+1,a.end())),imdProgress);return 0;
        }
#ifdef OPA_WITH_VST3
        if(mode=="--mixed-chain-tone"||mode=="--mixed-chain-linear"||mode=="--mixed-chain-capture"||mode=="--chain-session-vst3"){
            bool capture=mode=="--mixed-chain-capture",linear=mode=="--mixed-chain-linear",sessionMode=mode=="--chain-session-vst3";
            auto stageStart=std::find(a.begin()+1,a.end(),"--stage");
            auto first=static_cast<std::size_t>(stageStart-a.begin());
            if(first<6||(a.size()-first)%5||(a.size()-first)/5>6||(capture&&first!=8)||(sessionMode&&first!=7))throw std::invalid_argument("Invalid mixed chain arguments");
            auto settings=opa::parseSettings(std::vector<std::string>(a.begin()+1,(capture||sessionMode)?a.begin()+6:stageStart));
            juce::ScopedJuceInitialiser_GUI gui;juce::AudioPluginFormatManager manager;
            auto* format=new juce::VST3PluginFormat();manager.addFormat(format);
#ifdef OPA_MIXED_CHAIN
            opa::ClapModuleCache modules; // outlives all stage instances
#endif
            opa::SerialChain chain;std::vector<Vst3Processor*> vstStages;std::vector<juce::File> liveStates;
            for(std::size_t i=first;i<a.size();i+=5){
                if(a[i]!="--stage"||(a[i+4]!="0"&&a[i+4]!="1"))throw std::invalid_argument("Invalid chain stage");
                if(a[i+4]=="1")continue;
                std::size_t used=0;auto index=std::stoi(a[i+2],&used);if(index<0||used!=a[i+2].size())throw std::runtime_error("Invalid chain index");
                auto path=stateFile(a[i+1]);juce::File state;
                if(a[i+3]!="-"){state=stateFile(a[i+3]);if(!state.existsAsFile())throw std::runtime_error("Chain state file missing");}
                if(path.hasFileExtension("clap")){
                    if(sessionMode)throw std::runtime_error("Live multi-editor sessions currently support VST3 stages only");
#ifdef OPA_MIXED_CHAIN
                    chain.add(opa::makeClapChainStage(modules,std::filesystem::u8path(a[i+1]),static_cast<unsigned>(index),a[i+3]=="-"?std::filesystem::path{}:std::filesystem::u8path(a[i+3])));
#else
                    throw std::runtime_error("Mixed chain requires CLAP-enabled build");
#endif
                }else if(path.hasFileExtension("vst3")){
                    juce::OwnedArray<juce::PluginDescription> types;format->findAllTypesForFile(types,path.getFullPathName());
                    if(index>=types.size())throw std::runtime_error("Invalid VST3 chain index");
                    juce::String error;auto plugin=manager.createPluginInstance(*types[index],settings.spec.sampleRate,static_cast<int>(settings.spec.blockSize),error);
                    if(!plugin)throw std::runtime_error("Chain plugin "+a[i+1]+": "+error.toStdString());
                    auto stage=std::make_unique<Vst3Processor>(std::move(plugin),state);vstStages.push_back(stage.get());if(sessionMode)liveStates.push_back(stateFile(a[6]).getChildFile("stage-"+juce::String(static_cast<int>((i-first)/5))+".state"));chain.add(std::move(stage));
                }else throw std::runtime_error("Unsupported chain format");
            }
            if(sessionMode){
                if(vstStages.empty())throw std::runtime_error("No active VST3 stages");chain.prepare(settings.spec);
                opa::EditorSession session(std::filesystem::u8path(a[6]));
                {std::vector<std::unique_ptr<EditorWindow>> windows;for(std::size_t i=0;i<vstStages.size();++i){auto* p=vstStages[i];windows.push_back(std::make_unique<EditorWindow>(p->instance(),"OPA chain - "+juce::String(static_cast<int>(i+1))+" - "+p->instance().getName(),false,true));}
                ChainSessionTimer timer(session,chain,windows);session.ready();juce::MessageManager::getInstance()->runDispatchLoop();if(timer.failed())throw std::runtime_error("Chain session failed");
                for(std::size_t i=0;i<vstStages.size();++i){auto* p=vstStages[i];auto snapshot=captureParameters(p->instance());p->flushEditorChanges();saveState(p->instance(),liveStates[i],snapshot);}}
                std::cout<<"chain_state_saved=1\n";return 0;
            }
            renderWithEditors(vstStages,settings.spec,headless||vstStages.empty(),showEditors,[&]{
                if(capture){auto input=opa::readNullAudio(std::filesystem::u8path(a[6]));opa::writeNullAudio(std::filesystem::u8path(a[7]),opa::captureNull(chain,settings.spec,input));std::cout<<"capture_end=1\n";}
                else opa::emitOfflineMeasurement(chain,linear,settings,imdProgress);
            });return 0;
        }
        if(mode=="--chain-vst3"||mode=="--steady-chain-vst3"||mode=="--broadband-chain-vst3"||mode=="--capture-vst3"){
            bool capture=mode=="--capture-vst3";std::size_t first=capture?8:6;
            if(a.size()<first||(a.size()-first)%5!=0||(a.size()-first)/5>6)throw std::invalid_argument("Expected rate block fft dBFS frequency followed by --stage path index state|- bypass");
            juce::ScopedJuceInitialiser_GUI gui;
            juce::AudioPluginFormatManager manager;
            auto* format=new juce::VST3PluginFormat();manager.addFormat(format);
            auto settings=opa::parseSettings(std::vector<std::string>(a.begin()+1,a.begin()+6));
            settings.steady=mode=="--steady-chain-vst3";settings.broadband=mode=="--broadband-chain-vst3";
            opa::SerialChain chain;
            std::vector<Vst3Processor*> stages;
            for(std::size_t i=first;i<a.size();i+=5){
                if(a[i]!="--stage"||(a[i+4]!="0"&&a[i+4]!="1"))throw std::invalid_argument("Invalid chain stage");
                if(a[i+4]=="1")continue;
                juce::OwnedArray<juce::PluginDescription> types;
                format->findAllTypesForFile(types,stateFile(a[i+1]).getFullPathName());
                std::size_t used=0;auto index=std::stoi(a[i+2],&used);
                if(used!=a[i+2].size()||index<0||index>=types.size())throw std::runtime_error("Invalid VST3 chain plugin index");
                juce::String error;auto plugin=manager.createPluginInstance(*types[index],settings.spec.sampleRate,static_cast<int>(settings.spec.blockSize),error);
                if(!plugin)throw std::runtime_error("Chain plugin "+a[i+1]+": "+error.toStdString());
                juce::File file;
                if(a[i+3]!="-"){file=stateFile(a[i+3]);if(!file.existsAsFile())throw std::runtime_error("Chain state file missing");}
                auto stage=std::make_unique<Vst3Processor>(std::move(plugin),file);
                stages.push_back(stage.get());chain.add(std::move(stage));
            }
            renderWithEditors(stages,settings.spec,headless,showEditors,[&]{
                if(capture){auto input=opa::readNullAudio(std::filesystem::u8path(a[6]));opa::writeNullAudio(std::filesystem::u8path(a[7]),opa::captureNull(chain,settings.spec,input));std::cout<<"capture_end=1\n";}
                else opa::emitMeasurement(chain,true,settings);
            });return 0;
        }
        if(a.size()>=2&&(mode=="--scan"||mode=="--vst3"||mode=="--linear-vst3"||mode=="--edit-vst3"||mode=="--edit-vst3-smoke"||mode=="--set-vst3-param"||mode=="--session-vst3"||mode=="--params-vst3"||mode=="--deep-vst3"||mode=="--validate-vst3")) {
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
            if(mode=="--validate-vst3"){
                auto v=opa::parseDeepValidation(std::vector<std::string>(a.begin()+3,a.end()));
                if(!v.options.overrides.empty())throw std::invalid_argument("VST3 uses saved state");
                juce::String err;auto plugin=manager.createPluginInstance(*types[index],v.spec.sampleRate,static_cast<int>(v.spec.blockSize),err);
                if(!plugin)throw std::runtime_error(err.toStdString());
                Vst3Processor stage(std::move(plugin),v.options.state.empty()?juce::File{}:stateFile(opa::deepUtf8(v.options.state)));
                stage.prepare(v.spec);
                renderWithEditors({&stage},v.spec,headless,showEditors,[&]{
                    opa::exportDeepValidation(stage,v,types[index]->createIdentifierString().toStdString(),OPA_APP_VERSION,[&]{
                        auto snapshot=captureParameters(stage.instance());
                        saveState(stage.instance(),stateFile(opa::deepUtf8(v.folder/"replica.opa-state")),snapshot);
                    });
                });return 0;
            }
            if(mode=="--deep-vst3"){
                auto matrix=opa::parseDeepMatrix(std::vector<std::string>(a.begin()+3,a.end()));
                for(auto& child:matrix.children){
                    if(!child.overrides.empty())throw std::invalid_argument("VST3 uses saved state");
                    if(child.oversamplingParameter!="-"&&(child.oversamplingValue<0||child.oversamplingValue>1))throw std::invalid_argument("VST3 oversampling values are normalized (0-1)");
                }
                opa::DeepMatrixRun batch(matrix,opa::deepMatrixIdentity(matrix,"VST3",a[1],static_cast<unsigned>(index),types[index]->createIdentifierString().toStdString(),OPA_APP_VERSION,headless?"headless":showEditors?"visible-editor":"background-editor"));
                std::size_t condition=0,point=0;
                opa::DeepOptions o;
                std::unique_ptr<opa::DeepDataset> ds;
                auto startCondition=[&]{
                    o=matrix.children[condition];
                    ds=std::make_unique<opa::DeepDataset>(o,"VST3",a[1],static_cast<unsigned>(index),types[index]->name.toStdString(),OPA_APP_VERSION,types[index]->createIdentifierString().toStdString(),headless?"headless":showEditors?"visible-editor":"background-editor",batch.callback(condition));
                    o.state=ds->baseState();point=ds->completedPoints();
                };
                auto finishCondition=[&]{
                    ds->finish();batch.childFinished(*ds,condition);ds.reset();++condition;
                };
                startCondition();
                int ticks=0;
                bool controlsApplied=false;
                // Window must be destroyed before its owning processor.
                std::unique_ptr<Vst3Processor> processor;
                std::unique_ptr<EditorWindow> window;
                auto step=[&]() -> bool {
                    if(condition==matrix.children.size())return true;
                    if(!ds)startCondition();
                    if(point==o.pointCount()){finishCondition();return condition==matrix.children.size();}
                    if(!processor){
                        juce::String err;auto plugin=manager.createPluginInstance(*types[index],o.settings.spec.sampleRate,static_cast<int>(o.settings.spec.blockSize),err);
                        if(!plugin)throw std::runtime_error(err.toStdString());
                        processor=std::make_unique<Vst3Processor>(std::move(plugin),o.state.empty()?juce::File{}:stateFile(opa::deepUtf8(o.state)));
                        processor->prepare(o.settings.spec);
                        ticks=0;controlsApplied=false;
                        if(!headless){
                            reportParameters("editor_preopen",captureParameters(processor->instance()));
                            if(processor->instance().hasEditor())
                                window=std::make_unique<EditorWindow>(processor->instance(),"OPA measurement - "+processor->instance().getName(),!showEditors);
                            return false;
                        }
                    }
                    auto& stage=*processor;
                    if(!headless){
                        if(window)window->keepBehind();
                        stage.flushEditorChanges();
                        if(++ticks<8)return false;
                        if(window&&!showEditors&&!window->backgroundStyleOK())throw std::runtime_error("Measurement editor is not attached as a visible background window");
                        if(!controlsApplied)reportParameters("editor_ready",captureParameters(stage.instance()));
                    }
                    auto controls=o.controls(point);
                    if(!controlsApplied){
                        for(auto [id,value]:controls){
                            auto& ps=stage.instance().getParameters();
                            if(id>=static_cast<unsigned>(ps.size())||value<0||value>1)throw std::invalid_argument("Invalid VST3 sweep parameter");
                            auto* param=ps[static_cast<int>(id)];if(!param->isAutomatable()||param->isMetaParameter())throw std::invalid_argument("Parameter is not automatable");
                            param->beginChangeGesture();param->setValueNotifyingHost(static_cast<float>(value));param->endChangeGesture();stage.flushEditorChanges();
                        }
                        controlsApplied=true;
                        // Parameter readback alone does not prove that DSP has
                        // received controller updates. Yield to the native
                        // message loop and process silence before saving state
                        // or measuring. As at editor open, allow eight ticks.
                        if(!headless&&!controls.empty()){
                            std::cout<<"deep_controls_applied="<<point+1<<std::endl;
                            ticks=0;return false;
                        }
                    }
                    {
                        std::vector<double> actual;
                        std::vector<juce::AudioProcessorParameter*> paramsToCheck;
                        auto& ps=stage.instance().getParameters();
                        for(auto [id,value]:controls){
                            if(id>=static_cast<unsigned>(ps.size()))throw std::runtime_error("VST3 parameter layout changed during settling");
                            auto* param=ps[static_cast<int>(id)];
                            if(!param->isAutomatable()||param->isMetaParameter())throw std::runtime_error("VST3 parameter changed during settling");
                            paramsToCheck.push_back(param);
                        }
                        // Read both values only after all controls have applied and settled.
                        for(std::size_t i=0;i<controls.size();++i){
                            auto v=paramsToCheck[i]->getValue();
                            if(!std::isfinite(v)||std::abs(v-controls[i].second)>1e-5)throw std::runtime_error("Parameter combination not accepted");
                            actual.push_back(v);
                        }
                        auto verify=[&]{for(std::size_t i=0;i<actual.size();++i){
                            auto v=paramsToCheck[i]->getValue();
                            if(!std::isfinite(v)||std::abs(v-actual[i])>1e-5)throw std::runtime_error("Parameter changed during capture");
                        }};
                        if(!headless&&!controls.empty())std::cout<<"deep_controls_settled="<<point+1<<std::endl;
                        auto dir=ds->beginPoint();auto snapshot=captureParameters(stage.instance());
                        if(o.oversamplingParameter!="-"){
                            auto* modeParam=paramsToCheck.back();
                            std::ostringstream modeRecord;modeRecord.imbue(std::locale::classic());modeRecord<<std::setprecision(17)
                                <<"parameter_id,name,requested_value,actual_value,display_text,host_sample_rate_hz\n"
                                <<o.oversamplingParameter<<','<<opa::csvCell(modeParam->getName(256).toStdString())<<','<<o.oversamplingValue<<','<<actual.back()<<','
                                <<opa::csvCell(modeParam->getText(static_cast<float>(actual.back()),256).toStdString())<<','<<stage.instance().getSampleRate()<<'\n';
                            if(stage.instance().getSampleRate()!=o.settings.spec.sampleRate)throw std::runtime_error("VST3 host rate mismatch");
                            opa::deepWrite(dir/"oversampling-mode.csv",modeRecord.str());
                        }
                        saveState(stage.instance(),stateFile(opa::deepUtf8(dir/"state.opa-state")),snapshot);
                        std::ostringstream params;params.imbue(std::locale::classic());params<<std::setprecision(17)<<"id,name,value\n";
                        for(auto& row:snapshot)params<<row.index<<','<<opa::csvCell(row.name.toStdString())<<','<<row.value<<'\n';
                        opa::deepWrite(dir/"parameters.csv",params.str());
                        if(o.tryLightReset){
                            ds->resetQualificationProgress();
                            auto began=opa::DeepClock::now();
                            std::cout<<"deep_reset_qualifying="<<point+1<<std::endl;
                            auto result=stage.qualifyLightReset(o.settings.spec,verify);
                            std::ostringstream report;report.imbue(std::locale::classic());report<<std::setprecision(17)
                                <<"field,value\nstatus,"<<result.status<<"\nqualification_protocol,2"<<"\nmax_absolute_difference,"<<result.maxDifference
                                <<"\nqualification_seconds,"<<opa::deepSeconds(began)<<"\nfull_reset_calls,"<<result.fullCalls<<"\nfull_reset_seconds,"<<result.fullSeconds
                                <<"\nlight_reset_calls,"<<result.lightCalls<<"\nlight_reset_seconds,"<<result.lightSeconds<<"\n";
                            opa::deepWrite(dir/"reset-qualification.csv",report.str());
                            std::cout<<"deep_reset_qualification="<<result.status<<std::endl;
                        }
                        ds->capturePoint(stage,dir,actual,"state.opa-state",verify);
                    }
                    window.reset();processor.reset();
                    ++point;
                    if(point==o.pointCount())finishCondition();
                    return condition==matrix.children.size();
                };
                if(headless){while(!step()){}}
                else {OfflineSweepRun job(step);job.run();}
                batch.finish();return 0;
            }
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
            juce::File file;
            if(!state.empty()){
                file=stateFile(state);
                if(!editing&&!setting&&!sessionMode&&!file.existsAsFile())throw std::runtime_error("Requested plugin state missing");
            }
            Vst3Processor p(std::move(instance),file);
            if(mode=="--params-vst3"){
                p.prepare(settings.spec);std::cout<<std::setprecision(17);
                for(auto& row:captureParameters(p.instance())){
                    std::cout<<"param="<<row.index<<'\t'<<0<<'\t'<<1<<'\t'<<row.value<<'\t'<<row.name.replaceCharacters("\r\n\t","   ").toStdString()<<'\n';
                    auto* param=p.instance().getParameters()[row.index];
                    auto steps=param->getNumSteps();
                    if((param->isDiscrete()||param->isBoolean())&&steps>=2&&steps<=16)
                        for(int j=0;j<steps;++j){
                            auto value=static_cast<float>(j)/static_cast<float>(steps-1);
                            std::cout<<"param_choice="<<row.index<<'\t'<<value<<'\t'<<param->getText(value,256).replaceCharacters("\r\n\t","   ").toStdString()<<'\n';
                        }
                }
                std::cout<<"params_end=1\n";return 0;
            }
            if(sessionMode){
                p.prepare(settings.spec);
                opa::EditorSession session(std::filesystem::u8path(a[3]));
                {EditorWindow window(p.instance(),stateFile(a[3]).getChildFile("title").loadFileAsString().trim());SessionTimer timer(session,p,window);session.ready();
                 juce::MessageManager::getInstance()->runDispatchLoop();if(timer.failed())throw std::runtime_error("Editor session failed");
                 auto snapshot=captureParameters(p.instance());p.flushEditorChanges();saveState(p.instance(),file,snapshot);}
                std::cout<<"state_saved=1\n";return 0;
            }
            if(editing){
                p.prepare(settings.spec);
                {EditorWindow window(p.instance());
                 if(mode=="--edit-vst3-smoke")juce::Timer::callAfterDelay(150,[]{juce::MessageManager::getInstance()->stopDispatchLoop();});
                 juce::MessageManager::getInstance()->runDispatchLoop();
                 auto snapshot=captureParameters(p.instance());p.flushEditorChanges();saveState(p.instance(),file,snapshot);}
                std::cout<<"state_saved=1\n";return 0;
            }
            if(setting){
                p.prepare(settings.spec);
                auto idx=std::stoi(a[4]);auto value=std::stod(a[5]);
                auto& parameters=p.instance().getParameters();
                if(idx<0||idx>=parameters.size()||!std::isfinite(value)||value<0||value>1)
                    throw std::invalid_argument("Invalid normalized VST3 parameter");
                auto* parameter=parameters[idx];parameter->beginChangeGesture();
                parameter->setValueNotifyingHost(static_cast<float>(value));parameter->endChangeGesture();
                auto snapshot=captureParameters(p.instance());p.flushEditorChanges();
                saveState(p.instance(),file,snapshot);std::cout<<"state_saved=1\n";return 0;
            }
            renderWithEditors({&p},settings.spec,headless,showEditors,[&]{opa::emitOfflineMeasurement(p,mode=="--linear-vst3",settings,imdProgress);});return 0;
        }
#endif
        throw std::invalid_argument("Usage: opa_probe --reference | --linear-reference | --scan PATH | --vst3 PATH [INDEX] | --linear-vst3 PATH [INDEX]; measurement commands accept rate block fft dBFS");
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}

