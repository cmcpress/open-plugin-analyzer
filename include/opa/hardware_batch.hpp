// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <algorithm>
#include <cmath>
#include <span>
#include <vector>
#include <ostream>
#include <streambuf>
namespace opa {
// Offline planning and deterministic replay around one uninterrupted real-time
// capture. No per-block device round trips, no physical reset claims.
// Converter delay is removed before replay, so latency() is zero by design.
class HardwareBatch final : public Processor {
    ProcessSpec spec_;
    std::size_t cursor_=0,limit_=0;
    std::vector<double> plan_,rightPlan_;
    std::span<const double> sent_,returned_,rightSent_,rightReturned_;
    bool replay_=false,stereo_=false;
    void silence(std::size_t n){
        if(n>limit_-cursor_)throw std::runtime_error("Hardware capture exceeds 60 seconds or 3 million samples; reduce duration/resolution");
        if(replay_){if(cursor_+n>sent_.size()||!std::all_of(sent_.begin()+cursor_,sent_.begin()+cursor_+n,[](double v){return v==0;}))throw std::runtime_error("Hardware replay reset schedule changed");}
        else plan_.insert(plan_.end(),n,0.);
        if(stereo_){if(replay_){if(!std::all_of(rightSent_.begin()+cursor_,rightSent_.begin()+cursor_+n,[](double v){return v==0;}))throw std::runtime_error("Right reset schedule changed");}else rightPlan_.insert(rightPlan_.end(),n,0.);}
        cursor_+=n;
    }
    void init(){
        if(!std::isfinite(spec_.sampleRate)||spec_.sampleRate<8000||spec_.sampleRate>192000||!spec_.blockSize||spec_.blockSize>65536)throw std::invalid_argument("Unsupported hardware process spec");
        limit_=std::min<std::size_t>(3000000,static_cast<std::size_t>(spec_.sampleRate*60));silence(static_cast<std::size_t>(spec_.sampleRate));
    }
public:
    explicit HardwareBatch(ProcessSpec s,bool stereo=false):spec_(s),stereo_(stereo){init();}
    HardwareBatch(ProcessSpec s,std::span<const double> sent,std::span<const double> returned):spec_(s),sent_(sent),returned_(returned),replay_(true){if(sent.size()!=returned.size())throw std::invalid_argument("Hardware replay size mismatch");init();}
    HardwareBatch(ProcessSpec s,std::span<const double> sent,std::span<const double> returned,std::span<const double> rightSent,std::span<const double> rightReturned):spec_(s),sent_(sent),returned_(returned),rightSent_(rightSent),rightReturned_(rightReturned),replay_(true),stereo_(true){if(sent.size()!=returned.size()||sent.size()!=rightSent.size()||sent.size()!=rightReturned.size())throw std::invalid_argument("Stereo hardware replay size mismatch");init();}
    bool supportsStereo()const override{return stereo_;}
    void prepare(ProcessSpec s)override{if(s.sampleRate!=spec_.sampleRate||s.blockSize!=spec_.blockSize)throw std::runtime_error("Measurement changed hardware process spec");}
    void reset()override{silence(static_cast<std::size_t>(spec_.sampleRate));}
    std::size_t latency()const override{return 0;}
    void process(std::span<double> block)override{transfer(block,{});}
    void processStereo(std::span<double> l,std::span<double> r)override{if(!stereo_||l.size()!=r.size())throw std::invalid_argument("Stereo hardware route required");transfer(l,r);}
    void transfer(std::span<double> block,std::span<double> right){
        if(block.size()>limit_-cursor_)throw std::runtime_error("Hardware capture exceeds 60 seconds or 3 million samples; reduce duration/resolution");
        constexpr double maxPeak=.251188643150958; // -12 dBFS; reject, never silently scale.
        for(auto v:block)if(!std::isfinite(v)||std::abs(v)>maxPeak+1e-12)throw std::runtime_error("Hardware stimulus exceeds -12 dBFS safety ceiling; reduce level");
        for(auto v:right)if(!std::isfinite(v)||std::abs(v)>maxPeak+1e-12)throw std::runtime_error("Right stimulus exceeds -12 dBFS safety ceiling");
        if(replay_){
            if(cursor_+block.size()>sent_.size())throw std::runtime_error("Hardware replay exceeded recorded stimulus");
            for(std::size_t i=0;i<block.size();++i){if(block[i]!=sent_[cursor_+i])throw std::runtime_error("Measurement stimulus depends on returned audio; hardware replay unsupported");if(!std::isfinite(returned_[cursor_+i]))throw std::runtime_error("Invalid hardware return");block[i]=returned_[cursor_+i];}
            if(stereo_)for(std::size_t i=0;i<block.size();++i){auto v=right.empty()?0.:right[i];if(v!=rightSent_[cursor_+i]||!std::isfinite(rightReturned_[cursor_+i]))throw std::runtime_error("Right hardware replay mismatch");if(!right.empty())right[i]=rightReturned_[cursor_+i];}
        }else{plan_.insert(plan_.end(),block.begin(),block.end());if(stereo_){if(right.empty())rightPlan_.insert(rightPlan_.end(),block.size(),0.);else rightPlan_.insert(rightPlan_.end(),right.begin(),right.end());}}
        cursor_+=block.size();
    }
    std::vector<double> takePlan(){if(replay_)throw std::logic_error("Not a hardware planner");return std::move(plan_);}
    std::vector<double> takeRightPlan(){if(replay_||!stereo_)throw std::logic_error("Not a stereo planner");return std::move(rightPlan_);}
    void verify()const{if(!replay_||cursor_!=sent_.size())throw std::runtime_error("Hardware replay did not consume the complete capture");}
};
struct HardwareDiscard final:std::streambuf{int_type overflow(int_type c)override{return traits_type::not_eof(c);}std::streamsize xsputn(const char*,std::streamsize n)override{return n;}};
}
