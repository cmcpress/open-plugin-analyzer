// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
namespace opa {
// An opt-in, finite black-box check, not a proof of equivalence on all future stimuli.
// No alignment, gain matching, tolerance relaxation, or discarded silence.
struct ResetQualification {
    std::string status="unsupported";
    double maxDifference=0,fullSeconds=0,lightSeconds=0;
    unsigned fullCalls=0,lightCalls=0;
    bool accepted()const{return status=="matched";}
};
inline ResetQualification qualifyReset(Processor& p,ProcessSpec s,
    const std::function<void()>& full,const std::function<bool()>& light,
    const std::function<void()>& verify={}){
    ResetQualification result;
    auto timedFull=[&]{auto start=std::chrono::steady_clock::now();full();result.fullSeconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();++result.fullCalls;};
    auto timedLight=[&]{auto start=std::chrono::steady_clock::now();bool ok=light();result.lightSeconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();++result.lightCalls;return ok;};
    const bool stereo=p.supportsStereo();
    const auto latency=p.latency();
    const auto frames=std::max<std::size_t>(1,static_cast<std::size_t>(s.sampleRate));
    if(!s.blockSize||latency>frames/8){result.status="latency-too-long";return result;}
    std::vector<double> left(s.blockSize),right(s.blockSize);
    auto run=[&](bool history,int variant){
        std::vector<double> out;
        if(!history)out.reserve(frames*(stereo?2:1));
        for(std::size_t offset=0;offset<frames;){
            auto count=std::min(s.blockSize,frames-offset);
            for(std::size_t i=0;i<count;++i){
                auto n=offset+i;
                auto t=static_cast<double>(n)/s.sampleRate;
                double a=history?(variant?.8:.42):(n<frames/8?0.:n<frames/2?.015:.6);
                left[i]=a*(.63*std::sin(6.283185307179586*113*t)+.37*std::sin(6.283185307179586*1789*t));
                right[i]=a*(.54*std::sin(6.283185307179586*347*t)+.46*std::sin(6.283185307179586*2711*t));
                if(history&&variant)left[i]=-left[i];
            }
            if(stereo)p.processStereo({left.data(),count},{right.data(),count});
            else p.process({left.data(),count});
            if(!history)for(std::size_t i=0;i<count;++i){out.push_back(left[i]);if(stereo)out.push_back(right[i]);}
            offset+=count;
        }
        return out;
    };
    auto stable=[&]{if(verify)verify();return p.latency()==latency&&p.supportsStereo()==stereo;};
    auto same=[&](const auto& a,const auto& b){
        if(a.size()!=b.size())return false;
        bool exact=true;
        for(std::size_t i=0;i<a.size();++i){
            if(!std::isfinite(a[i])||!std::isfinite(b[i])){result.maxDifference=std::numeric_limits<double>::infinity();exact=false;continue;}
            result.maxDifference=std::max(result.maxDifference,std::abs(a[i]-b[i]));
            exact=exact&&a[i]==b[i];
        }
        return exact;
    };
    // Match independent full resets after two distinct stress histories first.
    run(true,0);timedFull();auto reference=run(false,0);
    if(!stable()){result.status="layout-or-latency-changed";timedFull();return result;}
    if(std::none_of(reference.begin(),reference.end(),[](double v){return std::isfinite(v)&&std::abs(v)>1e-6;})){result.status="no-observable-output";timedFull();return result;}
    run(true,1);timedFull();auto repeat=run(false,0);
    if(!stable()||!same(reference,repeat)){result.status="full-reset-not-repeatable";timedFull();return result;}
    for(int variant=0;variant<2;++variant){
        run(true,variant);
        if(!timedLight()){result.status="light-reset-unavailable";timedFull();return result;}
        auto candidate=run(false,0);
        if(!stable()||!same(reference,candidate)){result.status="light-reset-mismatch";timedFull();return result;}
    }
    // Both independent full-reset references and both independently stressed
    // light-reset observations have already matched exactly. Leave the
    // processor reset using the just-qualified method, instead of paying
    // for a third full deactivate/reactivate that was never compared.
    if(!timedLight()){result.status="light-reset-final-unavailable";timedFull();return result;}
    if(!stable()){result.status="layout-or-latency-changed";timedFull();return result;}
    result.status="matched";return result;
}
}
