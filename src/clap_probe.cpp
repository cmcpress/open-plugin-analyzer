// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/editor_session.hpp"
#include "opa/null_test.hpp"
#include "opa/deep_matrix.hpp"
#include "opa/deep_validation.hpp"
#include <map>
#include <memory>
#ifdef OPA_CLAP_GUI
#include <juce_gui_basics/juce_gui_basics.h>
#include <clap/ext/gui.h>
#include <clap/ext/timer-support.h>
#include <map>
#include <chrono>
#include <functional>
#include <memory>
#include <cstdint>
#endif
#include <clap/clap.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/latency.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>
#include <fstream>
#include <cstdint>
#include <cmath>
#include <limits>
#include <clap/ext/render.h>
#include <clap/ext/thread-check.h>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif
namespace fs=std::filesystem;
static std::string utf8(const fs::path& p) {
    auto s=p.u8string();return std::string(s.begin(),s.end());
}
class Module {
#ifdef _WIN32
    HMODULE handle_=nullptr;
#else
    void* handle_=nullptr;
#endif
    bool initialized_=false;
    void close() noexcept {
        if(initialized_)entry->deinit();
#ifdef _WIN32
        if(handle_)FreeLibrary(handle_);
#else
        if(handle_)dlclose(handle_);
#endif
    }
public:
    const clap_plugin_entry_t* entry=nullptr;
    const clap_plugin_factory_t* factory=nullptr;
    explicit Module(const fs::path& raw) {
        auto p=fs::absolute(raw);
        try {
#ifdef _WIN32
            handle_=LoadLibraryW(p.c_str());
            if(handle_)entry=reinterpret_cast<const clap_plugin_entry_t*>(GetProcAddress(handle_,"clap_entry"));
#else
            handle_=dlopen(p.c_str(),RTLD_NOW|RTLD_LOCAL);
            if(handle_)entry=static_cast<const clap_plugin_entry_t*>(dlsym(handle_,"clap_entry"));
#endif
            if(!entry||!clap_version_is_compatible(entry->clap_version))
                throw std::runtime_error("Unable to load compatible CLAP entry");
            if(!entry->init(utf8(p).c_str()))throw std::runtime_error("CLAP entry initialization failed");
            initialized_=true;
            factory=static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
            if(!factory)throw std::runtime_error("No CLAP plugin factory");
        }catch(...){close();throw;}
    }
    ~Module(){close();}
    Module(const Module&)=delete;
    Module& operator=(const Module&)=delete;
};
class ClapProcessor final : public opa::Processor {
    Module& module_;
    const clap_plugin_t* plugin_=nullptr;
    clap_host_t host_{};
    std::atomic_bool callback_{false},restart_{false};
    std::thread::id main_=std::this_thread::get_id();
    bool audio_=false,active_=false,started_=false;
    uint32_t channels_=0;
    int64_t steady_=0;
    std::vector<std::vector<float>> in_,out_;
    std::vector<float*> inPtrs_,outPtrs_;
    clap_input_events_t inputEvents_{};
    clap_output_events_t outputEvents_{};
    struct AudioScope {
        bool& value;explicit AudioScope(bool& v):value(v){value=true;}~AudioScope(){value=false;}
    };
    static ClapProcessor& self(const clap_host_t* h){return *static_cast<ClapProcessor*>(h->host_data);}
    static bool CLAP_ABI isMain(const clap_host_t* h) {
        auto& s=self(h);return std::this_thread::get_id()==s.main_&&!s.audio_;
    }
    static bool CLAP_ABI isAudio(const clap_host_t* h) {
        auto& s=self(h);return std::this_thread::get_id()==s.main_&&s.audio_;
    }
#ifdef OPA_CLAP_GUI
    std::atomic_bool guiClosed_{false};
    std::atomic<uint64_t> resize_{0};
    struct TimerInfo { uint32_t period; std::chrono::steady_clock::time_point next; };
    std::map<clap_id,TimerInfo> timers_;
    clap_id nextTimer_=1;
    static bool CLAP_ABI registerTimer(const clap_host_t* h,uint32_t ms,clap_id* id){
        if(!id||!ms||!isMain(h))return false;
        auto& s=self(h);if(s.timers_.size()>=128)return false;
        *id=s.nextTimer_++;s.timers_[*id]={ms,std::chrono::steady_clock::now()+std::chrono::milliseconds(ms)};return true;
    }
    static bool CLAP_ABI unregisterTimer(const clap_host_t* h,clap_id id){return isMain(h)&&self(h).timers_.erase(id)>0;}
    static void CLAP_ABI hintsChanged(const clap_host_t*){}
    static bool CLAP_ABI resizeGui(const clap_host_t* h,uint32_t w,uint32_t height){
        if(!w||!height||w>4096||height>4096)return false;
        self(h).resize_.store((static_cast<uint64_t>(w)<<32)|height);return true;
    }
    static bool CLAP_ABI showHide(const clap_host_t*){return false;}
    static void CLAP_ABI closedGui(const clap_host_t* h,bool){self(h).guiClosed_.store(true);}
#endif
    static const void* CLAP_ABI extension(const clap_host_t*,const char* id) {
        static const clap_host_thread_check_t tc{isMain,isAudio};
#ifdef OPA_CLAP_GUI
        static const clap_host_gui_t gui{hintsChanged,resizeGui,showHide,showHide,closedGui};
        static const clap_host_timer_support_t timers{registerTimer,unregisterTimer};
        if(std::strcmp(id,CLAP_EXT_GUI)==0)return &gui;
        if(std::strcmp(id,CLAP_EXT_TIMER_SUPPORT)==0)return &timers;
#endif
        return std::strcmp(id,CLAP_EXT_THREAD_CHECK)==0?&tc:nullptr;
    }
    static void CLAP_ABI requestRestart(const clap_host_t* h){self(h).restart_.store(true);}
    static void CLAP_ABI requestProcess(const clap_host_t*){}
    static void CLAP_ABI requestCallback(const clap_host_t* h){self(h).callback_.store(true);}
    static uint32_t CLAP_ABI eventCount(const clap_input_events_t*){return 0;}
    static const clap_event_header_t* CLAP_ABI eventGet(const clap_input_events_t*,uint32_t){return nullptr;}
    static bool CLAP_ABI eventPush(const clap_output_events_t*,const clap_event_header_t*){return true;}
    void service(){
        for(int i=0;i<16&&callback_.exchange(false);++i)plugin_->on_main_thread(plugin_);
        if(restart_.load())throw std::runtime_error("Plugin requested restart; measurement invalidated");
    }
    void stop() noexcept {
        if(started_){AudioScope a(audio_);plugin_->stop_processing(plugin_);started_=false;}
        if(active_){plugin_->deactivate(plugin_);active_=false;}
    }
    void destroy() noexcept {if(plugin_){stop();plugin_->destroy(plugin_);plugin_=nullptr;}}
public:
    ClapProcessor(Module& m,const char* id):module_(m) {
        host_.clap_version=CLAP_VERSION;host_.host_data=this;host_.name="OpenPluginAnalyzer";
        host_.vendor="OpenPluginAnalyzer";host_.url="https://github.com/cmcpress/open-plugin-analyzer";
        host_.version="0.0.4";host_.get_extension=extension;host_.request_restart=requestRestart;
        host_.request_process=requestProcess;host_.request_callback=requestCallback;
        inputEvents_.size=eventCount;inputEvents_.get=eventGet;outputEvents_.try_push=eventPush;
        try {
            plugin_=m.factory->create_plugin(m.factory,&host_,id);
            if(!plugin_||!plugin_->init(plugin_))throw std::runtime_error("CLAP plugin initialization failed");
            service();
        }catch(...){destroy();throw;}
    }
    ~ClapProcessor() override{destroy();}
#ifdef OPA_CLAP_GUI
    const clap_plugin_t* native()const{return plugin_;}
    bool guiClosed()const{return guiClosed_.load();}
    uint64_t takeResize(){return resize_.exchange(0);}
    void pumpGui(){
        // Service callbacks and timers on the GUI/main thread.
        service();
        auto* ext=static_cast<const clap_plugin_timer_support_t*>(plugin_->get_extension(plugin_,CLAP_EXT_TIMER_SUPPORT));
        if(!ext)return;
        auto now=std::chrono::steady_clock::now();std::vector<clap_id> due;
        for(auto& [id,t]:timers_)if(t.next<=now){t.next=now+std::chrono::milliseconds(t.period);due.push_back(id);}
        for(auto id:due)if(timers_.contains(id))ext->on_timer(plugin_,id);
    }
#endif
    bool hasState()const{return plugin_->get_extension(plugin_,CLAP_EXT_STATE)!=nullptr;}
    void loadState(const fs::path& path){
        auto* ext=static_cast<const clap_plugin_state_t*>(plugin_->get_extension(plugin_,CLAP_EXT_STATE));
        if(!ext)throw std::runtime_error("CLAP plugin has no state extension");
        if(active_)stop();
        constexpr uintmax_t limit=64*1024*1024;
        auto size=fs::file_size(path);
        if(size>limit)throw std::runtime_error("CLAP state exceeds 64 MiB");
        std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Cannot open CLAP state");
        clap_istream_t stream{};stream.ctx=&in;
        stream.read=[](const clap_istream_t* s,void* data,uint64_t n)->int64_t{
            if(n>64*1024*1024)return -1;
            auto& f=*static_cast<std::ifstream*>(s->ctx);
            f.read(static_cast<char*>(data),static_cast<std::streamsize>(n));
            return f.bad()?-1:static_cast<int64_t>(f.gcount());
        };
        if(!ext->load(plugin_,&stream)||in.bad())throw std::runtime_error("CLAP state load failed");
        // Loading while inactive may request reactivation; next prepare uses new settings.
        restart_.store(false);service();
    }
    void saveState(const fs::path& path){
        auto* ext=static_cast<const clap_plugin_state_t*>(plugin_->get_extension(plugin_,CLAP_EXT_STATE));
        if(!ext)throw std::runtime_error("CLAP plugin has no state extension");
        stop();
        // Let queued GUI parameter changes reach the inactive parameter extension before serialization.
        if(auto* par=params())par->flush(plugin_,&inputEvents_,&outputEvents_);
        service();
        std::vector<char> bytes;
        clap_ostream_t stream{};stream.ctx=&bytes;
        stream.write=[](const clap_ostream_t* s,const void* data,uint64_t n)->int64_t{
            auto& b=*static_cast<std::vector<char>*>(s->ctx);
            if(n>64*1024*1024-b.size())return -1;
            if(n==0)return 0;
            try{auto* p=static_cast<const char*>(data);b.insert(b.end(),p,p+static_cast<std::size_t>(n));}
            catch(...){return -1;}
            return static_cast<int64_t>(n);
        };
        if(!ext->save(plugin_,&stream))throw std::runtime_error("CLAP state save failed");
        auto tmp=path;tmp+=".tmp";
        try{
            {std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
             if(!bytes.empty())out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
             out.close();if(!out)throw std::runtime_error("Cannot write CLAP state");}
#ifdef _WIN32
            if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
                throw std::runtime_error("Cannot replace CLAP state");
#else
            fs::rename(tmp,path);
#endif
        }catch(...){std::error_code ec;fs::remove(tmp,ec);throw;}
    }
    const clap_plugin_params_t* params()const{
        return static_cast<const clap_plugin_params_t*>(plugin_->get_extension(plugin_,CLAP_EXT_PARAMS));
    }
    void listParams()const{
        auto* ext=params();std::cout<<std::setprecision(17);
        if(ext)for(uint32_t i=0;i<ext->count(plugin_);++i){
            clap_param_info_t info{};double value=0;
            if(!ext->get_info(plugin_,i,&info)||!ext->get_value(plugin_,info.id,&value)||
               (info.flags&(CLAP_PARAM_IS_READONLY|CLAP_PARAM_IS_HIDDEN)))continue;
            std::string name=info.name;
            for(auto& c:name)if(c=='\t'||c=='\n'||c=='\r')c=' ';
            std::cout<<"param="<<info.id<<'\t'<<info.min_value<<'\t'<<info.max_value<<'\t'<<value<<'\t'<<name<<'\n';
            if((info.flags&CLAP_PARAM_IS_STEPPED)&&std::isfinite(info.min_value)&&std::isfinite(info.max_value)&&
               info.min_value==std::trunc(info.min_value)&&info.max_value==std::trunc(info.max_value)&&info.max_value>=info.min_value&&info.max_value-info.min_value<=15&&std::abs(info.min_value)<1e9&&std::abs(info.max_value)<1e9){
                for(double mode=info.min_value;mode<=info.max_value;++mode){
                    auto label=parameterText(info.id,mode);for(auto& c:label)if(c=='\t'||c=='\n'||c=='\r')c=' ';
                    std::cout<<"param_choice="<<info.id<<'\t'<<mode<<'\t'<<label<<'\n';
                }
            }
        }
        std::cout<<"params_end=1\n";
    }
    double readParam(clap_id id)const{
        auto* ext=params();double value=0;
        if(!ext||!ext->get_value(plugin_,id,&value)||!std::isfinite(value))throw std::runtime_error("Cannot read parameter");return value;
    }
    std::string parameterText(clap_id id,double value)const{
        auto* ext=params();char buffer[256]{};
        if(!ext||!ext->value_to_text||!ext->value_to_text(plugin_,id,value,buffer,sizeof(buffer)))return {};
        buffer[sizeof(buffer)-1]=0;return buffer;
    }
    void writeDeepParams(const fs::path& path)const{
        std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(17)<<"id,name,value\n";
        if(auto* ext=params())for(uint32_t i=0;i<ext->count(plugin_);++i){
            clap_param_info_t info{};double value=0;
            if(ext->get_info(plugin_,i,&info)&&!(info.flags&(CLAP_PARAM_IS_READONLY|CLAP_PARAM_IS_HIDDEN))&&ext->get_value(plugin_,info.id,&value)&&std::isfinite(value))
                out<<info.id<<','<<opa::csvCell(info.name)<<','<<value<<'\n';
        }
        opa::deepWrite(path,out.str());
    }
    void setParam(clap_id id,double value){
        auto* ext=params();
        if(!ext||active_)throw std::runtime_error("CLAP parameter editing requires inactive parameter extension");
        clap_param_info_t info{};bool found=false;
        for(uint32_t i=0;i<ext->count(plugin_);++i)
            if(ext->get_info(plugin_,i,&info)&&info.id==id){found=true;break;}
        if(!found||(info.flags&(CLAP_PARAM_IS_READONLY|CLAP_PARAM_IS_HIDDEN))||
           !std::isfinite(value)||value<info.min_value||value>info.max_value||
           ((info.flags&CLAP_PARAM_IS_STEPPED)&&std::trunc(value)!=value))
            throw std::invalid_argument("Invalid CLAP parameter value");
        clap_event_param_value_t event{};
        event.header.size=sizeof(event);event.header.space_id=CLAP_CORE_EVENT_SPACE_ID;
        event.header.type=CLAP_EVENT_PARAM_VALUE;event.param_id=id;event.cookie=info.cookie;
        event.note_id=-1;event.port_index=-1;event.channel=-1;event.key=-1;event.value=value;
        clap_input_events_t events{};
        events.ctx=&event;
        events.size=[](const clap_input_events_t*) -> uint32_t{return 1;};
        events.get=[](const clap_input_events_t* e,uint32_t i) -> const clap_event_header_t*{
            return i==0?&static_cast<const clap_event_param_value_t*>(e->ctx)->header:nullptr;
        };
        ext->flush(plugin_,&events,&outputEvents_);
        service();
        double actual=0;
        if(!ext->get_value(plugin_,id,&actual)||!std::isfinite(actual)||std::abs(actual-value)>1e-6*std::max(1.,std::abs(value)))
            throw std::runtime_error("Plugin did not accept parameter value");
    }
    void prepare(opa::ProcessSpec spec) override {
        stop();
        auto* ports=static_cast<const clap_plugin_audio_ports_t*>(plugin_->get_extension(plugin_,CLAP_EXT_AUDIO_PORTS));
        clap_audio_port_info_t input{},output{};
        if(!ports||ports->count(plugin_,true)!=1||ports->count(plugin_,false)!=1||
           !ports->get(plugin_,0,true,&input)||!ports->get(plugin_,0,false,&output)||
           input.channel_count!=output.channel_count||(input.channel_count!=1&&input.channel_count!=2))
            throw std::runtime_error("CLAP probe supports one matching mono or stereo input/output port");
        channels_=input.channel_count;
        in_.assign(channels_,std::vector<float>(spec.blockSize));
        out_.assign(channels_,std::vector<float>(spec.blockSize));
        inPtrs_.clear();outPtrs_.clear();
        for(uint32_t c=0;c<channels_;++c){inPtrs_.push_back(in_[c].data());outPtrs_.push_back(out_[c].data());}
        if(auto* render=static_cast<const clap_plugin_render_t*>(plugin_->get_extension(plugin_,CLAP_EXT_RENDER))) {
            if(render->has_hard_realtime_requirement(plugin_)||!render->set(plugin_,CLAP_RENDER_OFFLINE))
                throw std::runtime_error("Plugin does not support offline rendering");
        }
        if(!plugin_->activate(plugin_,spec.sampleRate,1,static_cast<uint32_t>(spec.blockSize)))
            throw std::runtime_error("CLAP activation failed");
        active_=true;
        {AudioScope a(audio_);started_=plugin_->start_processing(plugin_);}
        if(!started_)throw std::runtime_error("CLAP start_processing failed");
        steady_=0;service();
    }
    void reset() override {
        {AudioScope a(audio_);plugin_->reset(plugin_);}
        steady_=0;service();
    }
    std::size_t latency() const override {
        auto* l=static_cast<const clap_plugin_latency_t*>(plugin_->get_extension(plugin_,CLAP_EXT_LATENCY));
        return l?l->get(plugin_):0;
    }
    bool supportsStereo() const override {return channels_==2;}
    void processStereo(std::span<double> l,std::span<double> r) override {
        if(!supportsStereo()||l.size()!=r.size())throw std::runtime_error("Invalid CLAP stereo block/layout");
        processChannels(l,r);
    }
    void process(std::span<double> block) override {processChannels(block,{});}
private:
    void processChannels(std::span<double> block,std::span<double> right){
        if(block.empty()||block.size()>in_[0].size())throw std::runtime_error("Invalid CLAP block size");
        for(uint32_t c=0;c<channels_;++c)for(std::size_t i=0;i<block.size();++i){
            in_[c][i]=static_cast<float>(c==1&&!right.empty()?right[i]:block[i]);out_[c][i]=0;
        }
        clap_audio_buffer_t input{},output{};
        input.data32=inPtrs_.data();output.data32=outPtrs_.data();
        input.channel_count=output.channel_count=channels_;
        clap_process_t p{};p.steady_time=steady_;p.frames_count=static_cast<uint32_t>(block.size());
        p.audio_inputs=&input;p.audio_outputs=&output;p.audio_inputs_count=p.audio_outputs_count=1;
        p.in_events=&inputEvents_;p.out_events=&outputEvents_;
        clap_process_status status;
        {AudioScope a(audio_);status=plugin_->process(plugin_,&p);}
        if(status==CLAP_PROCESS_ERROR)throw std::runtime_error("CLAP processing failed");
        for(std::size_t i=0;i<block.size();++i){block[i]=out_[0][i];if(!right.empty())right[i]=out_[1][i];}
        steady_+=static_cast<int64_t>(block.size());service();
    }
};
#ifdef OPA_CLAP_GUI
class ClapWindow final:public juce::DocumentWindow {
public:
    bool closed=false;
    explicit ClapWindow(const juce::String& name):DocumentWindow(name,juce::Colour(0xff20252d),closeButton){
        setUsingNativeTitleBar(true);setContentOwned(new juce::Component(),true);setResizable(false,false);
    }
    void closeButtonPressed()override{closed=true;}
};
class ClapGuiSession final:private juce::Timer {
    ClapProcessor& p_;opa::EditorSession& session_;
    const clap_plugin_gui_t* gui_;
    std::unique_ptr<ClapWindow> window_;
    bool created_=false;
    bool failed_=false;
    void timerCallback()override{
        try{
            p_.pumpGui();
            if(session_.takeRaise()){if(window_)window_->toFront(true);else gui_->show(p_.native());}
            if(window_){auto size=p_.takeResize();if(size)window_->setContentComponentSize(static_cast<int>(size>>32),static_cast<int>(size&0xffffffff));}
            if(!p_.guiClosed()&&(!window_||!window_->closed)&&session_.tick(p_))return;
        }catch(const std::exception& e){failed_=true;std::cerr<<e.what()<<'\n';}
        stopTimer();juce::MessageManager::getInstance()->stopDispatchLoop();
    }
public:
    ClapGuiSession(ClapProcessor& p,opa::EditorSession& session,const juce::String& title={}):p_(p),session_(session),
        gui_(static_cast<const clap_plugin_gui_t*>(p.native()->get_extension(p.native(),CLAP_EXT_GUI))){
        if(!gui_)throw std::runtime_error("Plugin has no native CLAP GUI; use parameter controls");
#if JUCE_WINDOWS
        const char* api=CLAP_WINDOW_API_WIN32;
#else
        const char* api=CLAP_WINDOW_API_X11;
#endif
        auto* plugin=p_.native();
        bool floating=!gui_->is_api_supported(plugin,api,false);
        if(floating&&!gui_->is_api_supported(plugin,api,true))throw std::runtime_error("Native window API unsupported");
        if(!gui_->create(plugin,api,floating))throw std::runtime_error("CLAP GUI creation failed");
        created_=true;
        try{
            if(floating)gui_->suggest_title(plugin,title.isEmpty()?plugin->desc->name:title.toRawUTF8());
            else{
                uint32_t w=0,h=0;
                if(!gui_->get_size(plugin,&w,&h)||!w||!h||w>4096||h>4096)throw std::runtime_error("Invalid native editor size");
                window_=std::make_unique<ClapWindow>(title.isEmpty()?juce::String::fromUTF8(plugin->desc->name):title);
                window_->setContentComponentSize(static_cast<int>(w),static_cast<int>(h));
                window_->centreWithSize(window_->getWidth(),window_->getHeight());window_->setVisible(true);window_->toFront(true);
                clap_window_t parent{};parent.api=api;
#if JUCE_WINDOWS
                parent.win32=window_->getWindowHandle();
#else
                parent.x11=static_cast<clap_xwnd>(reinterpret_cast<std::uintptr_t>(window_->getWindowHandle()));
#endif
                if(!gui_->set_parent(plugin,&parent))throw std::runtime_error("CLAP GUI parent rejected");
            }
            if(!gui_->show(plugin))throw std::runtime_error("CLAP GUI show failed");
            session_.ready();startTimer(20);
        }catch(...){gui_->destroy(plugin);created_=false;throw;}
    }
    ~ClapGuiSession()override{stopTimer();if(created_){if(!p_.guiClosed())gui_->hide(p_.native());gui_->destroy(p_.native());}}
    bool failed()const{return failed_;}
};
#endif
#ifdef OPA_CLAP_CHAIN_LIBRARY
#include "opa/clap_chain.hpp"
namespace opa {
std::unique_ptr<Processor> makeClapChainStage(ClapModuleCache& cache,const fs::path& raw,unsigned index,const fs::path& state){
    auto path=fs::absolute(raw).lexically_normal();
    auto& entry=cache[path];if(!entry)entry=std::make_shared<Module>(path);
    auto module=std::static_pointer_cast<Module>(entry);
    if(index>=module->factory->get_plugin_count(module->factory))throw std::runtime_error("Invalid CLAP chain index");
    auto* desc=module->factory->get_plugin_descriptor(module->factory,index);
    if(!desc||!desc->id||!clap_version_is_compatible(desc->clap_version))throw std::runtime_error("Invalid CLAP chain descriptor");
    auto p=std::make_unique<ClapProcessor>(*module,desc->id);
    if(!state.empty())p->loadState(state);
    return p;
}
}
#else
#ifdef _WIN32
int wmain(int argc,wchar_t** argv)
#else
int main(int argc,char** argv)
#endif
{
    try{
        if(argc<3){std::cerr<<"Usage: opa_clap_probe --scan PATH | --clap PATH [INDEX]\n";return 2;}
        auto mode=utf8(fs::path(argv[1]));
        if(mode=="--chain-clap"||mode=="--steady-chain-clap"||mode=="--broadband-chain-clap"||mode=="--capture-clap"){
            bool capture=mode=="--capture-clap";int first=capture?9:7;
            if(argc<first||(argc-first)%5!=0||(argc-first)/5>6)throw std::invalid_argument("Expected rate block fft dBFS frequency followed by --stage path index state|- bypass");
            std::vector<std::string> options;for(int i=2;i<7;++i)options.push_back(utf8(fs::path(argv[i])));
            auto settings=opa::parseSettings(options);
            settings.steady=mode=="--steady-chain-clap";settings.broadband=mode=="--broadband-chain-clap";
            std::map<fs::path,std::unique_ptr<Module>> modules;
            opa::SerialChain chain;
            for(int i=first;i<argc;i+=5){
                auto marker=utf8(fs::path(argv[i])),bypass=utf8(fs::path(argv[i+4]));
                if(marker!="--stage"||(bypass!="0"&&bypass!="1"))throw std::invalid_argument("Invalid chain stage");
                if(bypass=="1")continue;
                auto path=fs::absolute(fs::path(argv[i+1])).lexically_normal();
                auto& module=modules[path];if(!module)module=std::make_unique<Module>(path);
                auto indexText=utf8(fs::path(argv[i+2]));std::size_t used=0;auto index=std::stoul(indexText,&used);
                if(used!=indexText.size()||index>=module->factory->get_plugin_count(module->factory))throw std::runtime_error("Invalid CLAP chain plugin index");
                auto* desc=module->factory->get_plugin_descriptor(module->factory,static_cast<uint32_t>(index));
                if(!desc||!desc->id||!clap_version_is_compatible(desc->clap_version))throw std::runtime_error("Invalid chain descriptor");
                auto p=std::make_unique<ClapProcessor>(*module,desc->id);
                if(utf8(fs::path(argv[i+3]))!="-")p->loadState(fs::path(argv[i+3]));
                chain.add(std::move(p));
            }
            if(capture){auto input=opa::readNullAudio(fs::path(argv[7]));opa::writeNullAudio(fs::path(argv[8]),opa::captureNull(chain,settings.spec,input));std::cout<<"capture_end=1\n";}
            else opa::emitMeasurement(chain,true,settings);return 0;
        }
        if(mode!="--scan"&&mode!="--clap"&&mode!="--linear-clap"&&mode!="--params"&&mode!="--session-clap"&&mode!="--save-clap-state"&&mode!="--deep-clap"&&mode!="--validate-clap")throw std::invalid_argument("Unknown mode");
#ifdef OPA_CLAP_GUI
        std::unique_ptr<juce::ScopedJuceInitialiser_GUI> guiInit;
        if(mode=="--session-clap")guiInit=std::make_unique<juce::ScopedJuceInitialiser_GUI>();
#endif
        Module m{fs::path(argv[2])};
        auto count=m.factory->get_plugin_count(m.factory);
        if(mode=="--scan"){
            for(uint32_t i=0;i<count;++i)if(auto* d=m.factory->get_plugin_descriptor(m.factory,i))
                std::cout<<i<<'\t'<<d->name<<'\t'<<d->id<<'\n';
            return count?0:1;
        }
        std::size_t consumed=0;
        auto index=argc>=4?std::stoul(utf8(fs::path(argv[3])),&consumed):0;
        if(index>=count||(argc>=4&&consumed!=utf8(fs::path(argv[3])).size()))throw std::invalid_argument("Invalid plugin index");
        auto* desc=m.factory->get_plugin_descriptor(m.factory,static_cast<uint32_t>(index));
        if(!desc||!desc->id||!clap_version_is_compatible(desc->clap_version))throw std::runtime_error("Invalid descriptor");
        if(mode=="--validate-clap"){
            std::vector<std::string> args;for(int i=4;i<argc;++i)args.push_back(utf8(fs::path(argv[i])));
            auto v=opa::parseDeepValidation(args);ClapProcessor point(m,desc->id);
            if(!v.options.state.empty())point.loadState(v.options.state);
            for(auto& [id,value]:v.options.overrides)point.setParam(opa::deepId(id),value);
            point.prepare(v.spec);
            opa::exportDeepValidation(point,v,desc->id,OPA_APP_VERSION,[&]{
                if(point.hasState())point.saveState(v.folder/"replica.opa-state");
                point.writeDeepParams(v.folder/"replica-parameters.csv");
            });return 0;
        }
        if(mode=="--deep-clap"){
            std::vector<std::string> args;for(int i=4;i<argc;++i)args.push_back(utf8(fs::path(argv[i])));
            auto matrix=opa::parseDeepMatrix(args);
            for(auto& o:matrix.children)if(o.tryLightReset)throw std::invalid_argument("Light reset is VST3 only");
            opa::DeepMatrixRun batch(matrix,opa::deepMatrixIdentity(matrix,"CLAP",utf8(fs::path(argv[2])),static_cast<unsigned>(index),desc->id,OPA_APP_VERSION,"default"));
            for(std::size_t condition=0;condition<matrix.children.size();++condition){
            auto o=matrix.children[condition];
            if(o.tryLightReset)throw std::invalid_argument("Light reset is VST3 only");
            opa::DeepDataset ds(o,"CLAP",utf8(fs::path(argv[2])),static_cast<unsigned>(index),desc->name?desc->name:"",OPA_APP_VERSION,desc->id,"default",batch.callback(condition));
            o.state=ds.baseState();
            for(std::size_t i=ds.completedPoints();i<o.pointCount();++i){
                ClapProcessor point(m,desc->id);
                if(!o.state.empty())point.loadState(o.state);
                for(auto& [id,v]:o.overrides)point.setParam(opa::deepId(id),v);
                auto controls=o.controls(i);std::vector<double> actual;
                for(auto [id,value]:controls)point.setParam(id,value);
                for(auto [id,value]:controls){
                    auto v=point.readParam(id);
                    if(std::abs(v-value)>1e-6*std::max(1.,std::abs(value)))throw std::runtime_error("Parameter combination not accepted");
                    actual.push_back(v);
                }
                auto dir=ds.beginPoint();std::string state;
                if(point.hasState()){state="state.opa-state";point.saveState(dir/state);}
                point.writeDeepParams(dir/"parameters.csv");point.prepare(o.settings.spec);
                if(o.oversamplingParameter!="-"){
                    auto id=opa::deepId(o.oversamplingParameter);
                    auto value=point.readParam(id);
                    if(std::abs(value-actual.back())>1e-6*std::max(1.,std::abs(actual.back())))throw std::runtime_error("Oversampling mode changed during activation");
                    std::ostringstream record;record.imbue(std::locale::classic());record<<std::setprecision(17)
                        <<"parameter_id,requested_value,actual_value,display_text,activated_sample_rate_hz\n"
                        <<id<<','<<o.oversamplingValue<<','<<value<<','<<opa::csvCell(point.parameterText(id,value))<<','<<o.settings.spec.sampleRate<<'\n';
                    opa::deepWrite(dir/"oversampling-mode.csv",record.str());
                }
                auto check=[&]{for(std::size_t j=0;j<controls.size();++j){
                    auto v=point.readParam(controls[j].first);
                    if(std::abs(v-actual[j])>1e-6*std::max(1.,std::abs(actual[j])))throw std::runtime_error("Parameter changed during capture");
                }};
                ds.capturePoint(point,dir,actual,state,check);
            }
            ds.finish();batch.childFinished(ds,condition);
            }
            batch.finish();return 0;
        }
        ClapProcessor p(m,desc->id);
        std::vector<std::string> options;
        int firstOption=4;
        fs::path savePath,loadPath,imdProgress;
        std::vector<std::pair<clap_id,double>> paramChanges;
        if(mode=="--session-clap"){if(argc<5)throw std::invalid_argument("Missing session directory");firstOption=5;}
        for(int i=firstOption;i<argc;++i){
            auto arg=utf8(fs::path(argv[i]));
            if(arg=="--imd-progress-dir"){
                if(i+1>=argc||!imdProgress.empty())throw std::invalid_argument("Invalid IMD progress directory");imdProgress=fs::path(argv[++i]);
            }else if(arg=="--state"||arg=="--save-state"){
                if(i+1>=argc)throw std::invalid_argument("Missing state path");
                auto& target=arg=="--state"?loadPath:savePath;
                if(!target.empty())throw std::invalid_argument("Duplicate state option");
                target=fs::path(argv[++i]);
            }else if(arg=="--param"){
                if(i+2>=argc)throw std::invalid_argument("Expected parameter ID and value");
                auto idText=utf8(fs::path(argv[++i])),valueText=utf8(fs::path(argv[++i]));
                std::size_t ni=0,nv=0;auto id=std::stoull(idText,&ni);auto value=std::stod(valueText,&nv);
                if(ni!=idText.size()||nv!=valueText.size()||id>std::numeric_limits<clap_id>::max())
                    throw std::invalid_argument("Invalid parameter argument");
                paramChanges.emplace_back(static_cast<clap_id>(id),value);
            }else options.push_back(arg);
        }
        if(!loadPath.empty())p.loadState(loadPath);
        for(auto [id,value]:paramChanges)p.setParam(id,value);
        if(mode=="--save-clap-state"){if(savePath.empty())throw std::invalid_argument("Missing --save-state");p.saveState(savePath);std::cout<<"state_saved=1\n";return 0;}
        if(mode=="--params"){p.listParams();return 0;}
        if(mode=="--session-clap"){
#ifdef OPA_CLAP_GUI
            opa::EditorSession session{fs::path(argv[4])};
            bool failed=false;
            {auto title=juce::File(juce::String::fromUTF8(utf8(fs::path(argv[4])).c_str())).getChildFile("title").loadFileAsString().trim();ClapGuiSession window(p,session,title);
             juce::MessageManager::getInstance()->runDispatchLoop();failed=window.failed();}
            if(failed)return 1;
            if(!savePath.empty()){
                if(p.hasState()){p.saveState(savePath);std::cout<<"state_saved=1\n";}
                else std::cout<<"state_unsupported=1\n";
            }
            return 0;
#else
            throw std::runtime_error("CLAP GUI requires desktop build");
#endif
        }
        opa::emitOfflineMeasurement(p,mode=="--linear-clap",opa::parseSettings(options),imdProgress);
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}

#endif // OPA_CLAP_CHAIN_LIBRARY

