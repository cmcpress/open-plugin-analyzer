// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/editor_session.hpp"
#include <iostream>
#include <iterator>
struct MutableGain final:opa::Processor{
    double gain=.5;std::size_t processed=0;bool muteFirst=false;int prepares=0;
    void prepare(opa::ProcessSpec)override{++prepares;}
    void reset()override{}
    void process(std::span<double> b)override{processed+=b.size();for(auto& x:b)x*=muteFirst&&prepares==1?0:gain;}
    std::size_t latency()const override{return 0;}
};
int main(int argc,char** argv){
    try{
        if(argc!=2)return 2;
        auto dir=opa::fs::path(argv[1]);opa::fs::remove_all(dir);opa::fs::create_directories(dir);
        opa::EditorSession session(dir);MutableGain p;session.ready();
        // A half-written staging file is invisible to the worker.
        {std::ofstream f(dir/"request.tmp");f<<"to";f.flush();if(!session.tick(p)||opa::fs::exists(dir/"response"))return 1;}
        opa::fs::remove(dir/"request.tmp");
        // BOM/CRLF compatibility and repeated real file publication/consumption.
        for(int i=0;i<20;++i){
            opa::publish(dir/"request",i%2?"\xef\xbb\xbftone 48000 512 4096 -18 1000\r\n":"tone 48000 512 4096 -18 1000\n");
            if(!session.tick(p))return 1;
            auto data=opa::consumeMailbox(dir/"response",1024*1024);
            if(!data||!data->starts_with("ok\n")||data->find("tone_end=1")==std::string::npos)return 1;
        }
        opa::publish(dir/"request","to");
        if(!session.tick(p))return 1;
        auto malformed=opa::consumeMailbox(dir/"response",1024*1024);
        if(!malformed||!malformed->starts_with("error\nIncomplete editor request"))return 1;
        for(double gain:{.5,.25}){
            p.gain=gain;opa::publish(dir/"request","tone 48000 512 4096 -18 1000\n");
            if(!session.tick(p))return 1;
            std::ifstream f(dir/"response");
            std::string s((std::istreambuf_iterator<char>(f)),{});f.close();
            if(!s.starts_with("ok\n")||s.find(gain==.5?"gain_db=-6.02059991":"gain_db=-12.04119983")==std::string::npos)
                throw std::runtime_error("Edited gain not reflected in session");
            opa::fs::remove(dir/"response");
        }
        for(double gain:{.5,.25}){
            p.gain=gain;opa::publish(dir/"request","linear 48000 512 4096 -18 1000 broadband\n");
            int ticks=0;while(!opa::fs::exists(dir/"response")&&ticks++<100)if(!session.tick(p))return 1;
            if(ticks<2||ticks>=100)return 1;
            std::ifstream f(dir/"response");std::string data((std::istreambuf_iterator<char>(f)),{});f.close();
            if(!data.starts_with("ok\n")||data.find("response_method=broadband")==std::string::npos||
                data.find(gain==.5?",-6.02059991,":",-12.04119983,")==std::string::npos)return 1;
            opa::fs::remove(dir/"response");
        }
        // Frequency sweep at a high tone pair has out-of-band candidates; a clean processor
        // must still return finite measured rows and incremental progress.
        p.muteFirst=true;p.prepares=0;
        opa::publish(dir/"request","tone 48000 512 4096 -18 1000 imd-frequency-sweep 60 7000 4\n");
        if(!session.tick(p))return 1;
        int sweepTicks=0;
        while(!opa::fs::exists(dir/"response")&&sweepTicks++<500)if(!session.tick(p))return 1;
        if(sweepTicks<2||sweepTicks>=500||!opa::fs::exists(dir/"imd-progress-1"))return 1;
        {
            std::ifstream f(dir/"response");std::string data((std::istreambuf_iterator<char>(f)),{});
            if(!data.starts_with("ok\n")||data.find("imd_end=1")==std::string::npos||
               data.find("imd_frequency=")==std::string::npos||data.find("imd_skipped_point=")==std::string::npos||data.find("imd_sweep_skipped=1")==std::string::npos||data.find("imd_partial=0")==std::string::npos)return 1;
        }
        opa::fs::remove(dir/"response");
        p.muteFirst=false;
        // Complete a small-map fixture (8 kHz; 4096 bins) using the same protocol as a real session.
        auto mapSettings=opa::parseSettings({"8000","512","4096","-18","1000","imd-map","60","800","4"});
        opa::ImdSweepJob map(mapSettings);
        if(map.size()!=325)return 1;
        while(!map.advance(p)){}
        auto mapData=map.output(true);
        if(map.validCount()!=325||mapData.find("imd_sweep_kind=3")==std::string::npos||
           mapData.find("imd_sweep_completed=325")==std::string::npos||mapData.find("imd_map=0,-6.000000000000e+01,")==std::string::npos||
           mapData.find("imd_map_column=24,")==std::string::npos)return 1;
        // A full-band constant-spacing grid includes both requested endpoints.
        auto full=opa::parseSettings({"48000","512","65536","-18","1000","imd-map","60","7000","1","4","20","20000","3","10","10"});
        opa::ImdSweepJob fullMap(full);auto grid=fullMap.output(false);
        if(fullMap.size()!=217||grid.find("imd_sweep_low_axis=1")==std::string::npos||
           grid.find("imd_map_column=0,2.000000000000e+01,3.000000000000e+01")==std::string::npos||
           grid.find("imd_map_column=30,2.000000000000e+04,2.001000000000e+04")==std::string::npos)return 1;
        for(int strategy:{1,2,3,4}){
            auto settings=opa::parseSettings({"48000","512","4096","-18","1000","imd-frequency-sweep","60","7000","1",std::to_string(strategy),"1000","2000","1","40","5"});
            opa::ImdSweepJob job(settings);if(job.size()!=2)return 1;
            while(!job.advance(p)){}
            if(job.validCount()!=2||job.output(true).find("imd_swept_frequency=")==std::string::npos)return 1;
        }
        auto invalid=opa::parseSettings({"48000","512","4096","-18","1000","imd-frequency-sweep","60","7000","1","2","20","40","1","10","5"});
        opa::ImdSweepJob invalidJob(invalid);while(!invalidJob.advance(p)){}
        if(invalidJob.validCount()!=0||invalidJob.output(true).find("imd_sweep_skipped=2")==std::string::npos)return 1;
        // Offline progress and final result exist independently of processor teardown.
        auto offlineDir=dir/"offline";opa::fs::create_directories(offlineDir);
        auto offlineSettings=opa::parseSettings({"48000","512","4096","-18","1000","imd-map","0","0","1","4","1000","2000","1","40","60"});
        opa::emitOfflineMeasurement(p,false,offlineSettings,offlineDir);
        if(!opa::fs::exists(offlineDir/"imd-progress-0")||!opa::fs::exists(offlineDir/"imd-progress-1"))return 1;
        {
            std::ifstream f(offlineDir/"imd-final");std::string data((std::istreambuf_iterator<char>(f)),{});
            if(data.find("imd_end=1")==std::string::npos||data.find("imd_sweep_completed=4")==std::string::npos||data.find("imd_sweep_valid=4")==std::string::npos)return 1;
        }
        auto stopDir=dir/"offline-cancel";opa::fs::create_directories(stopDir);opa::publish(stopDir/"stop-measurement","stop");
        opa::emitOfflineMeasurement(p,false,offlineSettings,stopDir);
        {
            std::ifstream f(stopDir/"imd-final");std::string data((std::istreambuf_iterator<char>(f)),{});
            if(data.find("imd_cancelled=1")==std::string::npos||data.find("imd_sweep_completed=0")==std::string::npos)return 1;
        }
        // Cancel an active map and immediately reuse the same processor/editor.
        for(int i=1;i<=325;++i)opa::fs::remove(dir/("imd-progress-"+std::to_string(i)));
        opa::publish(dir/"request","tone 8000 512 4096 -18 1000 imd-map 60 800 4\n");
        session.tick(p);
        for(int i=0;i<50&&!opa::fs::exists(dir/"imd-progress-1");++i)session.tick(p);
        if(!opa::fs::exists(dir/"imd-progress-1"))return 1;
        opa::publish(dir/"stop-measurement","stop");session.tick(p);
        {
            std::ifstream f(dir/"response");std::string data((std::istreambuf_iterator<char>(f)),{});
            if(!data.starts_with("ok\n")||data.find("imd_cancelled=1")==std::string::npos||data.find("imd_partial=1")==std::string::npos)return 1;
        }
        opa::fs::remove(dir/"response");
        opa::publish(dir/"request","tone 48000 512 4096 -18 1000\n");session.tick(p);
        {
            std::ifstream f(dir/"response");std::string data((std::istreambuf_iterator<char>(f)),{});
            if(!data.starts_with("ok\n")||data.find("tone_end=1")==std::string::npos)return 1;
        }
        opa::fs::remove(dir/"response");
        auto before=p.processed;
        auto now=std::chrono::steady_clock::now();
        opa::publish(dir/"meter","on");
        session.tick(p,now);session.tick(p,now+std::chrono::milliseconds(30));
        if(p.processed<=before)throw std::runtime_error("Idle meter did not process");
        auto after=p.processed;opa::fs::remove(dir/"meter");
        session.tick(p,now+std::chrono::milliseconds(50));
        if(p.processed!=after)throw std::runtime_error("Disabled meter processed");
        opa::publish(dir/"request","invalid\n");session.tick(p);
        std::ifstream f(dir/"response");std::string s;std::getline(f,s);f.close();if(s!="error")return 1;
        opa::publish(dir/"close","close");if(session.tick(p))return 1;
        opa::fs::remove_all(dir);std::cout<<"Persistent session protocol passed\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
