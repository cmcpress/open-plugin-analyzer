// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/probe_measurement.hpp"
#include "opa/mailbox.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <chrono>
#include <numbers>
#include <algorithm>
#include <optional>
namespace opa {
// Publish measured cells independently of plugin teardown. A complete result
// remains readable even when a third-party destructor fails to return.
inline void emitOfflineMeasurement(Processor& p,bool linear,const ProbeSettings& s,const fs::path& dir){
    if(dir.empty()){emitMeasurement(p,linear,s);return;}
    if(linear||(!s.imdSweep&&!s.imdFrequencySweep&&!s.imdMap&&!s.imdPairMap)||!fs::is_directory(dir))
        throw std::invalid_argument("Progress directory requires an IMD sweep");
    ImdSweepJob job(s);
    publish(dir/"imd-progress-0",job.output(false));
    std::string result;
    try{
        for(;;){
            if(fs::exists(dir/"stop-measurement")){result=job.output(false)+"imd_cancelled=1\n";break;}
            auto before=job.completed();
            bool done=job.advance(p,true);
            if(done){result=job.output(true);break;}
            if(job.completed()!=before)publish(dir/("imd-progress-"+std::to_string(job.completed())),job.output(false));
        }
    }catch(const std::exception& e){
        result=job.output(false)+"imd_error="+e.what()+"\n";
        publish(dir/"imd-final",result);
        std::cout<<result<<std::flush;throw;
    }
    publish(dir/"imd-final",result);
    std::cout<<result<<std::flush;
}
class EditorSession {
    fs::path dir_;
    using Clock=std::chrono::steady_clock;
    ProcessSpec idleSpec_{};
    bool idleReady_=false;
    Clock::time_point last_{};
    double credit_=0,phase_=0;
    std::vector<double> idleBlock_;
    std::optional<BroadbandResponse> broadband_;
    std::optional<ImdSweepJob> imdSweep_;
    ProbeSettings broadbandSettings_;
    bool broadbandReady_=false;
    void pump(Processor& p,Clock::time_point now){
        auto flag=dir_/"meter";
        if(!fs::exists(flag)){idleReady_=false;return;}
        try{
            if(!idleReady_){
                p.prepare(idleSpec_);p.reset();
                idleBlock_.resize(idleSpec_.blockSize);
                last_=now;credit_=0;phase_=0;idleReady_=true;
                return;
            }
            double elapsed=std::clamp(std::chrono::duration<double>(now-last_).count(),0.,0.06);
            last_=now;
            credit_=std::min(credit_+elapsed*idleSpec_.sampleRate,4.0*idleBlock_.size());
            const auto step=2*std::numbers::pi*1000/idleSpec_.sampleRate;
            while(credit_>=idleBlock_.size()){
                for(auto& x:idleBlock_){x=0.12589254117941673*std::sin(phase_);phase_+=step;if(phase_>=2*std::numbers::pi)phase_-=2*std::numbers::pi;}
                p.process(idleBlock_);credit_-=idleBlock_.size();
                for(double x:idleBlock_)if(!std::isfinite(x))throw std::runtime_error("Non-finite meter signal");
            }
        }catch(const std::exception& e){
            idleReady_=false;fs::remove(flag);publish(dir_/"meter_error",e.what());
        }
    }
public:
    explicit EditorSession(fs::path dir):dir_(std::move(dir)){
        if(!fs::is_directory(dir_))throw std::runtime_error("Missing editor session directory");
    }
    void ready(){publish(dir_/"ready","ready\n");}
    bool takeRaise(){std::error_code ec;return fs::remove(dir_/"raise",ec);}
    bool tick(Processor& p,Clock::time_point now=Clock::now()){
        if(fs::exists(dir_/"close"))return false;
        auto request=dir_/"request",response=dir_/"response";
        if(imdSweep_){
            try{
                if(fs::remove(dir_/"stop-measurement")){
                    auto partial=imdSweep_->output(false);
                    publish(response,"ok\n"+partial+"imd_cancelled=1\n");imdSweep_.reset();return true;
                }
                auto previous=imdSweep_->completed();
                bool done=imdSweep_->advance(p,true);
                if(imdSweep_->completed()==previous)return true;
                // Each point is a distinct atomic file; the reader never observes a partial write.
                publish(dir_/("imd-progress-"+std::to_string(imdSweep_->completed())),imdSweep_->output(false));
                if(done){publish(response,"ok\n"+imdSweep_->output(true));imdSweep_.reset();}
            }catch(const std::exception& e){
                auto partial=imdSweep_->output(false);imdSweep_.reset();
                publish(response,std::string("error\n")+partial+"imd_error="+e.what()+"\n");
            }
            return true;
        }
        if(broadband_){
            try{
                if(broadband_->advance(p)){
                    std::ostringstream out;emitResponse(broadband_->result(),broadbandSettings_,out);
                    publish(response,"ok\n"+out.str());broadband_.reset();
                }
            }catch(const std::exception& e){broadband_.reset();broadbandReady_=false;publish(response,std::string("error\n")+e.what());}
            return true;
        }
        if(!fs::exists(request)||fs::exists(response)){if(!broadbandReady_||fs::exists(dir_/"meter")){broadbandReady_=false;pump(p,now);}return true;}
        std::string mode;
        std::vector<std::string> options;
        std::ostringstream out;
        try{
            auto message=consumeMailbox(request,4096);
            if(!message)return true;
            // Accept CRLF and a UTF-8 BOM from older clients, but never parse incomplete messages.
            if(message->starts_with("\xef\xbb\xbf"))message->erase(0,3);
            if(message->empty()||message->back()!='\n')throw std::invalid_argument("Incomplete editor request (missing final newline)");
            std::istringstream in(*message);in>>mode;std::string arg;while(in>>arg)options.push_back(arg);
            if(mode!="linear"&&mode!="tone")throw std::invalid_argument("Unknown session mode (request bytes="+std::to_string(message->size())+", token length="+std::to_string(mode.size())+")");
            idleReady_=false;
            auto settings=parseSettings(options);idleSpec_=settings.spec;
            if(mode=="linear"&&settings.broadband){
                bool initialize=!broadbandReady_||settings.spec.sampleRate!=broadbandSettings_.spec.sampleRate||settings.spec.blockSize!=broadbandSettings_.spec.blockSize;
                broadbandSettings_=settings;broadband_.emplace(p,settings.spec,settings.peak,initialize);broadbandReady_=true;return true;
            }
            broadbandReady_=false;
            if(settings.imdSweep||settings.imdFrequencySweep||settings.imdMap||settings.imdPairMap){imdSweep_.emplace(settings);return true;}
            emitMeasurement(p,mode=="linear",settings,out);
            publish(response,"ok\n"+out.str());
        }catch(const std::exception& e){broadband_.reset();broadbandReady_=false;publish(response,std::string("error\n")+e.what());}
        return true;
    }
};
}
