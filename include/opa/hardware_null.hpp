// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/hardware_capture.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace opa {
struct HardwareNullPlan {
    HardwareStimulus stimulus;
    std::vector<double> right;
    std::size_t commonDelay=0;
};
// Keep raw relative interchannel timing. A single common alignment offset
// is used by the existing null engine; do not individually shift channels.
inline HardwareNullPlan makeHardwareNullPlan(const NullAudio& input,std::size_t leftDelay,std::size_t rightDelay,bool stereoRoute){
    auto n=input.samples.size();auto rate=input.rate;
    if(rate<8000||rate>192000||input.latency||!n||n>rate*11ull||leftDelay>rate/2||rightDelay>rate/2||
       (!input.right.empty()&&(!stereoRoute||input.right.size()!=n)))throw std::invalid_argument("Invalid hardware null input or calibration");
    auto check=[](std::span<const double> x){for(auto v:x)if(!std::isfinite(v)||std::abs(v)>.251188643150958+1e-12)throw std::runtime_error("Hardware null input exceeds -12 dBFS ceiling; lower level or attenuate WAV");};
    check(input.samples);check(input.right);
    HardwareNullPlan p;p.commonDelay=input.right.empty()?leftDelay:std::max(leftDelay,rightDelay);
    p.stimulus.rate=rate;p.stimulus.payloadStart=rate;p.stimulus.payloadLength=n;p.stimulus.maxDelay=p.commonDelay;
    auto size=rate+n+p.commonDelay+rate/4;
    if(size>maxNullSamples)throw std::runtime_error("Hardware null capture too long");
    p.stimulus.samples.resize(size);std::copy(input.samples.begin(),input.samples.end(),p.stimulus.samples.begin()+rate);
    if(stereoRoute){p.right.resize(size);if(!input.right.empty())std::copy(input.right.begin(),input.right.end(),p.right.begin()+rate);}
    return p;
}
inline NullAudio hardwareNullReturn(const HardwareStimulus& s,std::span<const double> left,std::span<const double> right,std::size_t commonDelay,bool stereo){
    auto n=s.payloadLength+commonDelay;
    if(!s.payloadLength||commonDelay>s.rate/2||s.payloadStart>left.size()||n>left.size()-s.payloadStart||left.size()!=s.samples.size()||(stereo&&right.size()!=left.size()))throw std::runtime_error("Incomplete hardware null return");
    NullAudio out{s.rate,commonDelay,{},{}};
    auto copy=[&](std::span<const double> x){auto v=x.subspan(s.payloadStart,n);for(auto a:v)if(!std::isfinite(a)||std::abs(a)>=.999)throw std::runtime_error("Invalid or clipped hardware null return");return std::vector<double>(v.begin(),v.end());};
    out.samples=copy(left);if(stereo)out.right=copy(right);return out;
}
}
