// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/probe_measurement.hpp"
#include <clap/clap.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/latency.h>
#include <clap/ext/params.h>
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
    static const void* CLAP_ABI extension(const clap_host_t*,const char* id) {
        static const clap_host_thread_check_t tc{isMain,isAudio};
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
        }
        std::cout<<"params_end=1\n";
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
    void process(std::span<double> block) override {
        if(block.empty()||block.size()>in_[0].size())throw std::runtime_error("Invalid CLAP block size");
        for(uint32_t c=0;c<channels_;++c)for(std::size_t i=0;i<block.size();++i){
            in_[c][i]=static_cast<float>(block[i]);out_[c][i]=0;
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
        for(std::size_t i=0;i<block.size();++i)block[i]=out_[0][i];
        steady_+=static_cast<int64_t>(block.size());service();
    }
};
#ifdef _WIN32
int wmain(int argc,wchar_t** argv)
#else
int main(int argc,char** argv)
#endif
{
    try{
        if(argc<3){std::cerr<<"Usage: opa_clap_probe --scan PATH | --clap PATH [INDEX]\n";return 2;}
        auto mode=utf8(fs::path(argv[1]));
        if(mode!="--scan"&&mode!="--clap"&&mode!="--linear-clap"&&mode!="--params")throw std::invalid_argument("Unknown mode");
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
        ClapProcessor p(m,desc->id);
        std::vector<std::string> options;
        for(int i=4;i<argc;++i){
            auto arg=utf8(fs::path(argv[i]));
            if(arg=="--param"){
                if(i+2>=argc)throw std::invalid_argument("Expected parameter ID and value");
                auto idText=utf8(fs::path(argv[++i])),valueText=utf8(fs::path(argv[++i]));
                std::size_t ni=0,nv=0;auto id=std::stoull(idText,&ni);auto value=std::stod(valueText,&nv);
                if(ni!=idText.size()||nv!=valueText.size()||id>std::numeric_limits<clap_id>::max())
                    throw std::invalid_argument("Invalid parameter argument");
                p.setParam(static_cast<clap_id>(id),value);
            }else options.push_back(arg);
        }
        if(mode=="--params"){p.listParams();return 0;}
        opa::emitMeasurement(p,mode=="--linear-clap",opa::parseSettings(options));
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
