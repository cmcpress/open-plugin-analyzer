// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <functional>
#include <limits>
#include <numbers>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
namespace opa {
inline constexpr std::size_t reverbMaxSamples=1500000;
struct DecayFit {double seconds=-1,r2=0;};
struct DecayBand {
    double hz=0,energy=0,tailDb=-300;
    std::array<DecayFit,3> fit{};
    std::vector<double> db;
};
struct ReverbCapture{
    double rate=0,peak=0;std::size_t latency=0,hop=0;int channel=0;
    std::vector<float> impulse;
    std::vector<DecayBand> bands;
};
inline double decayDb(double v){return 10*std::log10(std::max(1e-30,v));}
// Approximate octave band: cascaded Butterworth HP and LP sections.
// Not an IEC 61260 certified filter bank; short decay may be filter-limited.
inline void decayFilter(std::vector<double>& v,double rate,double hz,bool high){
    double w=2*std::numbers::pi*hz/rate,co=std::cos(w),alpha=std::sin(w)/std::sqrt(2.);
    double a0=1+alpha,a1=-2*co/a0,a2=(1-alpha)/a0;
    double b0=(high?(1+co):(1-co))/(2*a0),b1=(high?-2:2)*b0,b2=b0;
    double z1=0,z2=0;
    for(auto& x:v){double y=b0*x+z1;z1=b1*x-a1*y+z2;z2=b2*x-a2*y;x=y;}
}
inline DecayBand analyzeDecay(const std::vector<double>& v,double rate,std::size_t hop,double hz){
    DecayBand b;b.hz=hz;
    const auto n=v.size();std::vector<double> e(n+1);
    for(std::size_t i=n;i>0;--i)e[i-1]=e[i]+v[i-1]*v[i-1];
    b.energy=e[0];
    auto tailStart=n*9/10;
    double tailPower=e[tailStart]/std::max<std::size_t>(1,n-tailStart);
    b.tailDb=decayDb(e[tailStart]/std::max(1e-30,b.energy));
    for(std::size_t i=0;i<n;i+=hop)b.db.push_back(decayDb(e[i]/std::max(1e-30,b.energy)));
    if(b.energy<=1e-24)return b;
    // Exact sampled EDC crossings, fit on a dense regular grid (>=1 ms,
    // >=20 ms total; band ringing guards at least 3 periods).
    for(int k=0;k<3;++k){
        double upper=k==0?0.:-5.,lower=k==0?-10.:k==1?-25.:-35.;
        auto crossing=[&](double db){auto value=b.energy*std::pow(10.,db/10);auto it=std::lower_bound(e.begin(),e.end(),value,std::greater<double>());return static_cast<std::size_t>(it-e.begin());};
        auto first=crossing(upper),last=crossing(lower);
        if(last>=n||last<=first||last-first<rate*std::max(.02,hz>0?3/hz:0.))continue;
        // Reject fits where the end of the fit is less than 10 dB above
        // the integrated stationary-noise estimate from the final 10%.
        if(e[last]<=10*tailPower*(n-last)||last>=tailStart||b.tailDb>lower-10)continue;
        auto stride=std::max<std::size_t>(1,static_cast<std::size_t>(rate/1000));
        double sx=0,sy=0,sxx=0,syy=0,sxy=0;std::size_t m=0;
        for(auto i=first;i<=last;i+=stride){
            double x=i/rate,y=decayDb(e[i]/b.energy);
            sx+=x;sy+=y;sxx+=x*x;syy+=y*y;sxy+=x*y;++m;
        }
        if(m<10)continue;
        double dx=m*sxx-sx*sx,dy=m*syy-sy*sy,xy=m*sxy-sx*sy;
        if(dx<=0||dy<=0||xy>=0)continue;
        auto r2=std::clamp(xy*xy/(dx*dy),0.,1.);b.fit[k].r2=r2;
        if(r2>=.95)b.fit[k].seconds=-60/(xy/dx);
    }
    return b;
}
inline ReverbCapture captureReverb(Processor& p,ProcessSpec s,double peak,double duration,double settle,int channel){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||!s.blockSize||s.blockSize>65536||
       !std::isfinite(peak)||peak<=0||peak>1||!std::isfinite(duration)||duration<1||duration>30||
       !std::isfinite(settle)||settle<.1||settle>5||channel<0||channel>4)
        throw std::invalid_argument("Invalid reverb capture settings");
    auto count=static_cast<std::size_t>(std::llround(duration*s.sampleRate));
    if(count>reverbMaxSamples)throw std::invalid_argument("Reverb capture exceeds 1.5 million samples: reduce duration or sample rate");
    ReverbCapture r;r.rate=s.sampleRate;r.peak=peak;r.channel=channel;r.hop=std::max<std::size_t>(1,(count+1999)/2000);
    p.prepare(s);if(channel&&!p.supportsStereo())throw std::runtime_error("Reverb capture requires stereo I/O");
    p.reset();r.latency=p.latency();if(r.latency>s.sampleRate*10)throw std::runtime_error("Excessive reverb latency");
    auto warm=static_cast<std::size_t>(std::ceil(settle*s.sampleRate));
    std::vector<double> l(s.blockSize),rr(s.blockSize);r.impulse.resize(count);
    for(std::size_t off=0;off<warm+r.latency+count;){
        auto n=std::min(s.blockSize,warm+r.latency+count-off);
        for(std::size_t j=0;j<n;++j){double x=off+j==warm?peak:0.;l[j]=channel==2?0.:x;rr[j]=channel==1?0.:channel==4?-x:x;}
        if(channel)p.processStereo({l.data(),n},{rr.data(),n});else p.process({l.data(),n});
        for(std::size_t j=0;j<n;++j){
            auto y=channel==2?rr[j]:channel==3?(l[j]+rr[j])*.5:channel==4?(l[j]-rr[j])*.5:l[j];
            if(!std::isfinite(y)||std::abs(y)>std::numeric_limits<float>::max())throw std::runtime_error("Invalid impulse output");
            if(off+j>=warm+r.latency)r.impulse[off+j-warm-r.latency]=static_cast<float>(y);
        }
        off+=n;
    }
    if(p.latency()!=r.latency)throw std::runtime_error("Latency changed during reverb capture");
    std::vector<double> data(r.impulse.begin(),r.impulse.end());
    r.bands.push_back(analyzeDecay(data,r.rate,r.hop,0));
    for(double hz:{63.,125.,250.,500.,1000.,2000.,4000.,8000.,16000.}){
        if(hz*std::sqrt(2.)>=r.rate/2)continue;
        data.assign(r.impulse.begin(),r.impulse.end());
        for(int i=0;i<2;++i){decayFilter(data,r.rate,hz/std::sqrt(2.),true);decayFilter(data,r.rate,hz*std::sqrt(2.),false);}
        r.bands.push_back(analyzeDecay(data,r.rate,r.hop,hz));
    }
    return r;
}
inline void emitReverb(const ReverbCapture& r,std::ostream& out){
    out<<std::scientific<<std::setprecision(12)<<"reverb_version=1\nsample_rate="<<r.rate<<"\nlatency_samples="<<r.latency<<"\nreverb_channel="<<r.channel<<"\nreverb_peak="<<r.peak<<"\nreverb_samples="<<r.impulse.size()<<"\nreverb_hop="<<r.hop<<"\nreverb_bands="<<r.bands.size()<<'\n';
    for(auto& b:r.bands){
        out<<"reverb_fit="<<b.hz<<','<<b.energy<<','<<b.tailDb;
        for(auto q:b.fit)out<<','<<q.seconds<<','<<q.r2;out<<'\n';
        for(std::size_t j=0;j<b.db.size();++j)out<<"reverb_decay="<<b.hz<<','<<j*r.hop/r.rate<<','<<b.db[j]<<'\n';
    }
    // Exact float32 samples, bounded ASCII wire, <=12 MB plus decay tables.
    constexpr char hex[]="0123456789abcdef";
    for(std::size_t i=0;i<r.impulse.size();i+=2048){
        auto n=std::min<std::size_t>(2048,r.impulse.size()-i);std::string row(n*8,'0');
        for(std::size_t j=0;j<n;++j){auto bits=std::bit_cast<std::uint32_t>(r.impulse[i+j]);for(int k=0;k<8;++k)row[j*8+k]=hex[(bits>>(28-4*k))&15];}
        out<<"reverb_raw="<<i<<','<<row<<'\n';
    }
    out<<"reverb_end=1\n";
}
// Decode raw samples separately from scalar/decay CSV records.
inline std::vector<float> decodeReverbRaw(std::string_view raw,std::size_t count){
    if(!count||count>reverbMaxSamples)throw std::runtime_error("Invalid impulse length");
    std::vector<float> data;data.reserve(count);
    while(!raw.empty()){
        auto end=raw.find('\n');auto line=raw.substr(0,end);raw=end==raw.npos?std::string_view{}:raw.substr(end+1);
        if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
        if(!line.starts_with("reverb_raw="))continue;
        line.remove_prefix(11);auto comma=line.find(',');
        if(comma==line.npos||line.substr(0,comma)!=std::to_string(data.size()))throw std::runtime_error("Invalid impulse chunk index");
        auto hex=line.substr(comma+1);if(hex.empty()||hex.size()%8||hex.size()/8>count-data.size())throw std::runtime_error("Invalid impulse chunk length");
        for(std::size_t i=0;i<hex.size();i+=8){std::uint32_t bits=0;for(int j=0;j<8;++j){char c=hex[i+j];unsigned d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:16;if(d>15)throw std::runtime_error("Invalid impulse sample");bits=(bits<<4)|d;}auto v=std::bit_cast<float>(bits);if(!std::isfinite(v))throw std::runtime_error("Non-finite impulse sample");data.push_back(v);}
    }
    if(data.size()!=count)throw std::runtime_error("Incomplete impulse response");return data;
}
inline void writeReverbCsv(const ReverbCapture& r,std::ostream& out){
    out<<std::setprecision(12)<<"sample_index,time_s,output_amplitude,input_impulse_peak,sample_rate_hz,channel,reported_latency_samples\n";
    for(std::size_t i=0;i<r.impulse.size();++i)out<<i<<','<<i/r.rate<<','<<r.impulse[i]<<','<<r.peak<<','<<r.rate<<','<<r.channel<<','<<r.latency<<'\n';
    if(!out)throw std::runtime_error("Impulse CSV write failed");
}
}
