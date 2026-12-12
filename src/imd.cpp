// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <numbers>
namespace opa {
ImdResult measureImd(Processor& p,ProcessSpec s,double f1,double f2,double ratio,double level,std::size_t n,bool includeSpectrum){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||s.blockSize==0||s.blockSize>65536||
       !std::has_single_bit(n)||n<4096||n>1048576||!std::isfinite(f1)||!std::isfinite(f2)||f1<=0||f2<=f1||f2>=s.sampleRate/2||
       !std::isfinite(ratio)||ratio<.01||ratio>100||!std::isfinite(level)||level<=0||level>1)
        throw std::invalid_argument("IMD requires two ordered frequencies below Nyquist, valid ratio and FFT >=4096");
    const auto k1=static_cast<long long>(std::llround(f1*n/s.sampleRate)),k2=static_cast<long long>(std::llround(f2*n/s.sampleRate));
    const auto ny=static_cast<long long>(n/2);
    if(k1<1||k2<=k1||k2>=ny)throw ImdUnavailable(ImdUnavailableReason::toneBins,"IMD tones too close or outside FFT bins; increase FFT size");
    ImdResult r;r.f1=k1*s.sampleRate/n;r.f2=k2*s.sampleRate/n;
    r.input1=level*ratio/(1+ratio);r.input2=level/(1+ratio);
    auto a=sine(n,k1,r.input1),b=sine(n,k2,r.input2);
    for(std::size_t i=0;i<n;++i)a[i]+=b[i];
    p.prepare(s);p.reset();r.latencySamples=p.latency();
    if(r.latencySamples>s.sampleRate*10)throw std::runtime_error("Excessive IMD latency");
    // One second or two full periods, whichever is longer, plus reported latency, rounded to period.
    auto warm=static_cast<std::size_t>(std::ceil((std::max(s.sampleRate,2.*n)+r.latencySamples)/n))*n;
    std::vector<double> block(s.blockSize),capture(n);
    for(std::size_t i=0;i<warm+n;){
        auto count=std::min(s.blockSize,warm+n-i);
        for(std::size_t j=0;j<count;++j)block[j]=a[(i+j)%n];
        p.process(std::span<double>(block.data(),count));
        for(std::size_t j=0;j<count;++j){if(!std::isfinite(block[j]))throw std::runtime_error("Non-finite IMD output");if(i+j>=warm)capture[i+j-warm]=block[j];}
        i+=count;
    }
    if(p.latency()!=r.latencySamples)throw std::runtime_error("Latency changed during IMD");
    auto bins=fft(capture);
    r.output1=peak(bins,k1);r.output2=peak(bins,k2);
    auto reference=std::hypot(r.output1,r.output2);
    if(reference<1e-15)throw ImdUnavailable(ImdUnavailableReason::silentCarriers,"IMD reference tones are silent");
    auto fold=[&](long long k){auto x=std::abs(k)%static_cast<long long>(n);return std::min(x,static_cast<long long>(n)-x);};
    // Count all distinct combinations of order <=5 (including pure harmonics) sharing each folded bin.
    // Sign-reversed combinations are identical for real signals, so use m>0 or m=0,n>0.
    std::map<long long,int> occupants;
    for(int m=0;m<=5;++m)for(int q=-5;q<=5;++q){
        if((m==0&&q<=0)||m+std::abs(q)>5||m+std::abs(q)==0)continue;
        ++occupants[fold(m*k1+q*k2)];
    }
    double sum2=0,sum3=0,sum=0,side=0;
    for(int m=1;m<=4;++m)for(int q=-4;q<=4;++q){
        auto order=m+std::abs(q);if(!q||order>5)continue;
        auto k=std::abs(m*k1+q*k2);
        if(k<=0||k>=ny||occupants[k]!=1){++r.excluded;continue;}
        auto amp=peak(bins,static_cast<std::size_t>(k)),power=amp*amp;
        sum+=power;if(order==2)sum2+=power;if(order==3)sum3+=power;
        if(std::abs(q)==1)side+=power;
        r.products.push_back({m,q,order,k*s.sampleRate/n,20*std::log10(std::max(1e-15,amp)),20*std::log10(std::max(1e-15,amp/reference))});
    }
    if(r.products.empty())throw ImdUnavailable(ImdUnavailableReason::ambiguousProducts,"No unambiguous IMD products: choose different tone frequencies or FFT size");
    r.ratio2=std::sqrt(sum2)/reference;r.ratio3=std::sqrt(sum3)/reference;r.total=std::sqrt(sum)/reference;
    r.sidebandRatio=r.output2>1e-15?std::sqrt(side)/r.output2:-1.;
    std::sort(r.products.begin(),r.products.end(),[](auto& x,auto& y){return x.hz<y.hz;});
    // Peak-preserving logarithmic display buckets; exact product amplitudes separately exported.
    if(includeSpectrum)for(std::size_t k=1;k<=n/2;){
        auto stop=std::min(n/2+1,k+std::max<std::size_t>(1,k/160)),best=k;double amp=0;
        for(auto j=k;j<stop;++j){auto v=peak(bins,j);if(v>amp){amp=v;best=j;}}
        r.spectrum.push_back({best*s.sampleRate/n,20*std::log10(std::max(1e-15,amp))});k=stop;
    }
    return r;
}
}
