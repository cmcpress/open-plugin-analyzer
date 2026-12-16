// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>
namespace opa {
namespace {
double db(double a){return 20*std::log10(std::max(a,1e-12));}
double amplitude(double d){return std::pow(10.,d/20);}
struct Tone {
    ProcessSpec spec;
    std::size_t period;
    std::vector<double> sin,cos;
    Tone(ProcessSpec s,double hz):spec(s){
        if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||
           s.blockSize==0||s.blockSize>65536||!std::isfinite(hz)||hz<20||hz>s.sampleRate/8)
            throw std::invalid_argument("Dynamics tone must be 20 Hz to sample rate / 8");
        period=static_cast<std::size_t>(std::llround(s.sampleRate/hz));
        sin.resize(period);cos.resize(period);
        for(std::size_t i=0;i<period;++i){auto w=2*std::numbers::pi*i/period;sin[i]=std::sin(w);cos[i]=std::cos(w);}
    }
    std::size_t cycles(double seconds)const{return std::max<std::size_t>(1,static_cast<std::size_t>(std::ceil(seconds*spec.sampleRate/period)));}
    double ms(std::size_t n)const{return 1000.*n*period/spec.sampleRate;}
};
template<class Level>
std::vector<double> capture(Processor& p,const Tone& t,std::size_t nCycles,std::size_t latency,Level level){
    auto n=nCycles*t.period;
    std::vector<double> signal(n),block(t.spec.blockSize);
    for(std::size_t off=0;off<n+latency;){
        auto count=std::min(t.spec.blockSize,n+latency-off);
        for(std::size_t i=0;i<t.spec.blockSize;++i){
            auto j=off+i;
            block[i]=amplitude(level(std::min(j/t.period,nCycles-1)))*t.sin[j%t.period];
        }
        p.process(block);
        for(std::size_t i=0;i<count;++i){
            if(!std::isfinite(block[i]))throw std::runtime_error("Non-finite dynamics output");
            if(off+i>=latency)signal[off+i-latency]=block[i];
        }
        off+=count;
    }
    if(p.latency()!=latency)throw std::runtime_error("Plugin latency changed during dynamics measurement");
    std::vector<double> out(nCycles);
    for(std::size_t c=0;c<nCycles;++c){
        double re=0,im=0;
        for(std::size_t i=0;i<t.period;++i){auto v=signal[c*t.period+i];re+=v*t.cos[i];im+=v*t.sin[i];}
        out[c]=db(2*std::hypot(re,im)/t.period);
    }
    return out;
}
double meanTail(const std::vector<double>& v,std::size_t end,std::size_t count){
    double sum=0;for(auto i=end-count;i<end;++i)sum+=v[i];return sum/count;
}
double crossing(const std::vector<double>& g,std::size_t start,std::size_t end,double initial,double target,const Tone& t){
    auto delta=target-initial;
    if(std::abs(delta)<0.5)return -1;
    double threshold=initial+0.6321205588*delta,prev=initial;
    for(auto i=start;i<end;++i){
        auto v=g[i];
        if((delta<0&&v<=threshold)||(delta>0&&v>=threshold)){
            auto f=v==prev?0.:std::clamp((threshold-prev)/(v-prev),0.,1.);
            // Cycle averages are located at the center of their measurement window.
            return std::max(0.,t.ms(1)*(static_cast<double>(i-start)-0.5+f));
        }
        prev=v;
    }
    return -1;
}
}
DynamicsResult measureDynamics(Processor& p,ProcessSpec spec,double hz,double low,double high,double settle,double hold,double release){
    if(!std::isfinite(low)||!std::isfinite(high)||low<-100||high>0||high-low<3||
       !std::isfinite(settle)||!std::isfinite(hold)||!std::isfinite(release)||
       settle<0.1||settle>5||hold<0.1||hold>5||release<0.1||release>10)
        throw std::invalid_argument("Invalid dynamics level or duration");
    Tone t(spec,hz);
    p.prepare(spec);p.reset();
    auto latency=p.latency();
    if(latency>static_cast<std::size_t>(spec.sampleRate*10))throw std::runtime_error("Excessive dynamics latency");
    DynamicsResult r;
    r.actualHz=spec.sampleRate/t.period;r.latencySamples=latency;
    auto warm=t.cycles(settle),tail=std::max<std::size_t>(1,t.cycles(0.1));
    // Independent levels, measured over the final 100 ms after settling.
    for(int d=-60;d<=0;d+=2){
        p.reset();
        auto y=capture(p,t,warm+tail,latency,[&](std::size_t){return static_cast<double>(d);});
        auto out=meanTail(y,y.size(),tail);
        r.curve.push_back({static_cast<double>(d),out,out-d});
    }
    p.reset();
    auto a=t.cycles(settle),b=t.cycles(hold),c=t.cycles(release);
    auto level=[&](std::size_t k){return k<a||k>=a+b?low:high;};
    auto y=capture(p,t,a+b+c,latency,level);
    std::vector<double> gains;gains.reserve(y.size());
    for(std::size_t i=0;i<y.size();++i)gains.push_back(y[i]-level(i));
    r.baselineGainDb=meanTail(gains,a,std::min(a,tail));
    r.highGainDb=meanTail(gains,a+b,std::min(b,tail));
    r.recoveredGainDb=meanTail(gains,a+b+c,std::min(c,tail));
    r.attackMs=crossing(gains,a,a+b,r.baselineGainDb,r.highGainDb,t);
    if(std::abs(r.highGainDb-r.baselineGainDb)>=.5)r.releaseMs=crossing(gains,a+b,a+b+c,r.highGainDb,r.recoveredGainDb,t);
    auto stride=std::max<std::size_t>(1,(y.size()+3999)/4000);
    for(std::size_t i=0;i<y.size();++i)
        if(i%stride==0||i==a||i==a+b||i+1==y.size())
            r.envelope.push_back({t.ms(i)+t.ms(1)/2,level(i),y[i],gains[i]});
    return r;
}
}

