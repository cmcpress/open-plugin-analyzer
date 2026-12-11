// SPDX-License-Identifier: AGPL-3.0-only
#include <clap/clap.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/thread-check.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#ifdef OPA_TEST_CLAP_GUI
#include <clap/ext/gui.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <X11/Xlib.h>
#endif
#endif
#include <cstring>
#include <new>
static const char* const features[]={CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,CLAP_PLUGIN_FEATURE_STEREO,nullptr};
static const clap_plugin_descriptor_t desc={CLAP_VERSION,"org.openpluginanalyzer.gain","OPA Reference CLAP Gain",
    "OpenPluginAnalyzer","https://github.com/cmcpress/open-plugin-analyzer","","","0.0.4","Fixed half-amplitude reference",features};
struct State{clap_plugin_t plugin{};const clap_host_t* host=nullptr;const clap_host_thread_check_t* threads=nullptr;double gain=0.5,shape=0.;float previous[2]={};
#ifdef OPA_TEST_CLAP_GUI
#ifdef _WIN32
    HWND window=nullptr;
#else
    Display* display=nullptr;Window window=0;
#endif
#endif
};
static State& s(const clap_plugin_t* p){return *static_cast<State*>(p->plugin_data);}
static bool CLAP_ABI init(const clap_plugin_t* p){
    auto& st=s(p);st.threads=static_cast<const clap_host_thread_check_t*>(st.host->get_extension(st.host,CLAP_EXT_THREAD_CHECK));
    return st.threads&&st.threads->is_main_thread(st.host);
}
static void CLAP_ABI destroy(const clap_plugin_t* p){delete &s(p);}
static bool CLAP_ABI activate(const clap_plugin_t* p,double,uint32_t,uint32_t){return s(p).threads->is_main_thread(s(p).host);}
static void CLAP_ABI noop(const clap_plugin_t*){}
static void CLAP_ABI reset(const clap_plugin_t* p){s(p).previous[0]=s(p).previous[1]=0.f;}
static bool CLAP_ABI start(const clap_plugin_t* p){return s(p).threads->is_audio_thread(s(p).host);}
static clap_process_status CLAP_ABI process(const clap_plugin_t* p,const clap_process_t* data){
    if(!s(p).threads->is_audio_thread(s(p).host)||data->audio_inputs_count!=1||data->audio_outputs_count!=1)return CLAP_PROCESS_ERROR;
    for(uint32_t c=0;c<2;++c)for(uint32_t i=0;i<data->frames_count;++i)
        {auto x=data->audio_inputs[0].data32[c][i];data->audio_outputs[0].data32[c][i]=(x+static_cast<float>(s(p).shape)*s(p).previous[c])*static_cast<float>(s(p).gain);s(p).previous[c]=x;}
    return CLAP_PROCESS_CONTINUE;
}
static uint32_t CLAP_ABI portsCount(const clap_plugin_t*,bool){return 1;}
static bool CLAP_ABI portsGet(const clap_plugin_t*,uint32_t i,bool input,clap_audio_port_info_t* info){
    if(i)return false;
    *info={};info->id=input?0:1;std::strcpy(info->name,input?"Input":"Output");
    info->flags=CLAP_AUDIO_PORT_IS_MAIN;info->channel_count=2;info->port_type=CLAP_PORT_STEREO;
    info->in_place_pair=input?1:0;return true;
}
static uint32_t CLAP_ABI paramCount(const clap_plugin_t*){return 2;}
static bool CLAP_ABI paramInfo(const clap_plugin_t*,uint32_t i,clap_param_info_t* info){
    if(i>1)return false;
    *info={};info->id=i?8:7;info->flags=CLAP_PARAM_IS_AUTOMATABLE;
    std::strcpy(info->name,i?"Shape":"Gain");info->min_value=0;info->max_value=1;info->default_value=i?0.:.5;return true;
}
static bool CLAP_ABI paramValue(const clap_plugin_t* p,clap_id id,double* value){if(id!=7&&id!=8)return false;*value=id==7?s(p).gain:s(p).shape;return true;}
static bool CLAP_ABI toText(const clap_plugin_t*,clap_id id,double v,char* out,uint32_t size){return (id==7||id==8)&&size&&std::snprintf(out,size,"%.6f",v)>=0;}
static bool CLAP_ABI fromText(const clap_plugin_t*,clap_id id,const char* text,double* v){if(id!=7&&id!=8)return false;char* end=nullptr;*v=std::strtod(text,&end);return end!=text&&*end==0;}
static void CLAP_ABI flush(const clap_plugin_t* p,const clap_input_events_t* in,const clap_output_events_t*){
    for(uint32_t i=0;i<in->size(in);++i){
        auto* h=in->get(in,i);
        if(h&&h->space_id==CLAP_CORE_EVENT_SPACE_ID&&h->type==CLAP_EVENT_PARAM_VALUE&&h->size>=sizeof(clap_event_param_value_t)){
            auto* e=reinterpret_cast<const clap_event_param_value_t*>(h);
            if(e->value>=0&&e->value<=1){if(e->param_id==7)s(p).gain=e->value;else if(e->param_id==8)s(p).shape=e->value;}
        }
    }
}
#ifdef OPA_TEST_CLAP_GUI
static bool CLAP_ABI guiApi(const clap_plugin_t*,const char* api,bool floating){
#ifdef _WIN32
    return !floating&&std::strcmp(api,CLAP_WINDOW_API_WIN32)==0;
#else
    return !floating&&std::strcmp(api,CLAP_WINDOW_API_X11)==0;
#endif
}
static bool CLAP_ABI guiCreate(const clap_plugin_t* p,const char* api,bool floating){
    if(!guiApi(p,api,floating))return false;
#ifndef _WIN32
    s(p).display=XOpenDisplay(nullptr);return s(p).display!=nullptr;
#else
    return true;
#endif
}
static void CLAP_ABI guiDestroy(const clap_plugin_t* p){
    auto& st=s(p);
#ifdef _WIN32
    if(st.window)DestroyWindow(st.window);st.window=nullptr;
#else
    if(st.display){if(st.window)XDestroyWindow(st.display,st.window);XCloseDisplay(st.display);}
    st.display=nullptr;st.window=0;
#endif
}
static bool CLAP_ABI guiSize(const clap_plugin_t*,uint32_t* w,uint32_t* h){*w=320;*h=160;return true;}
static bool CLAP_ABI guiParent(const clap_plugin_t* p,const clap_window_t* parent){
    auto& st=s(p);
#ifdef _WIN32
    st.window=CreateWindowExW(0,L"STATIC",L"OPA native reference",WS_CHILD|WS_VISIBLE|SS_CENTER,
        0,0,320,160,static_cast<HWND>(parent->win32),nullptr,GetModuleHandleW(nullptr),nullptr);
#else
    st.window=XCreateSimpleWindow(st.display,parent->x11,0,0,320,160,0,0,0x355b60);XSync(st.display,False);
#endif
    return st.window!=0;
}
static bool CLAP_ABI guiShow(const clap_plugin_t* p){
    auto& st=s(p);if(!st.window)return false;
#ifdef _WIN32
    ShowWindow(st.window,SW_SHOW);
#else
    XMapWindow(st.display,st.window);XSync(st.display,False);
#endif
    return true;
}
static bool CLAP_ABI guiHide(const clap_plugin_t* p){
    auto& st=s(p);if(!st.window)return false;
#ifdef _WIN32
    ShowWindow(st.window,SW_HIDE);
#else
    XUnmapWindow(st.display,st.window);XSync(st.display,False);
#endif
    return true;
}
static const clap_plugin_gui_t nativeGui=[]{
    clap_plugin_gui_t g{};g.is_api_supported=guiApi;g.create=guiCreate;g.destroy=guiDestroy;
    g.get_size=guiSize;g.set_parent=guiParent;g.show=guiShow;g.hide=guiHide;return g;
}();
#endif
static bool CLAP_ABI stateSave(const clap_plugin_t* p,const clap_ostream_t* out){
    double v[2]={s(p).gain,s(p).shape};auto* bytes=reinterpret_cast<const char*>(v);
    for(std::size_t i=0;i<sizeof(v);){
        auto n=out->write(out,bytes+i,sizeof(v)-i);if(n<=0)return false;i+=static_cast<std::size_t>(n);
    }return true;
}
static bool CLAP_ABI stateLoad(const clap_plugin_t* p,const clap_istream_t* in){
    double v[2]={};auto* bytes=reinterpret_cast<char*>(v);
    for(std::size_t i=0;i<sizeof(v);){
        auto n=in->read(in,bytes+i,sizeof(v)-i);if(n<=0)return false;i+=static_cast<std::size_t>(n);
    }
    for(auto x:v)if(!std::isfinite(x)||x<0||x>1)return false;s(p).gain=v[0];s(p).shape=v[1];return true;
}
static const void* CLAP_ABI extension(const clap_plugin_t*,const char* id){
    static const clap_plugin_audio_ports_t ports{portsCount,portsGet};
    static const clap_plugin_params_t params{paramCount,paramInfo,paramValue,toText,fromText,flush};
    static const clap_plugin_state_t state{stateSave,stateLoad};
    if(std::strcmp(id,CLAP_EXT_STATE)==0)return &state;
    if(std::strcmp(id,CLAP_EXT_PARAMS)==0)return &params;
#ifdef OPA_TEST_CLAP_GUI
    if(std::strcmp(id,CLAP_EXT_GUI)==0)return &nativeGui;
#endif
    return std::strcmp(id,CLAP_EXT_AUDIO_PORTS)==0?&ports:nullptr;
}
static uint32_t CLAP_ABI count(const clap_plugin_factory_t*){return 1;}
static const clap_plugin_descriptor_t* CLAP_ABI descriptor(const clap_plugin_factory_t*,uint32_t i){return i==0?&desc:nullptr;}
static const clap_plugin_t* CLAP_ABI create(const clap_plugin_factory_t*,const clap_host_t* host,const char* id){
    if(!host||std::strcmp(id,desc.id)!=0||!clap_version_is_compatible(host->clap_version))return nullptr;
    auto* st=new(std::nothrow) State;
    if(!st)return nullptr;
    st->host=host;st->plugin={&desc,st,init,destroy,activate,noop,start,noop,reset,process,extension,noop};
    return &st->plugin;
}
static bool CLAP_ABI entryInit(const char*){return true;}
static void CLAP_ABI entryDeinit(){}
static const void* CLAP_ABI factory(const char* id){
    static const clap_plugin_factory_t f{count,descriptor,create};
    return std::strcmp(id,CLAP_PLUGIN_FACTORY_ID)==0?&f:nullptr;
}
extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry={CLAP_VERSION,entryInit,entryDeinit,factory};
