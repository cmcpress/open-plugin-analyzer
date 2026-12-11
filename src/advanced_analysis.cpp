// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <numbers>
#include <numeric>
namespace opa {
namespace {
void validate(ProcessSpec s,double peak){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||
        s.blockSize==0||s.blockSize>65536||!std::isfinite(peak)||peak<=0||peak>1)
        throw std::invalid_argument("Invalid advanced measurement settings");
}
}
PerformanceResult measurePerformance(Processor& p,ProcessSpec s,double peak){
    validate(s,peak);
    using Clock=std::chrono::steady_clock;
    auto us=[](auto a,auto b){return std::chrono::duration<double,std::micro>(b-a).count();};
    PerformanceResult r;
    auto start=Clock::now();p.prepare(s);r.prepareMs=us(start,Clock::now())/1000;
    p.reset();r.latencySamples=p.latency();
    // One continuous coherent-in-phase signal; timing excludes input generation and output validation.
    std::vector<double> block(s.blockSize);
    double phase=0,step=2*std::numbers::pi*1000/s.sampleRate;
    const auto warmup=std::max<std::size_t>(8,static_cast<std::size_t>(std::ceil(s.sampleRate/s.blockSize)));
    const auto count=std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(2*s.sampleRate/s.blockSize)),64,2048);
    r.blockUs.reserve(count);
    for(std::size_t i=0;i<warmup+count;++i){
        for(auto& x:block){x=peak*std::sin(phase);phase+=step;if(phase>=2*std::numbers::pi)phase-=2*std::numbers::pi;}
        auto a=Clock::now();p.process(block);auto b=Clock::now();
        if(i>=warmup)r.blockUs.push_back(us(a,b));
        for(double x:block)if(!std::isfinite(x))throw std::runtime_error("Non-finite benchmark output");
    }
    if(p.latency()!=r.latencySamples)throw std::runtime_error("Latency changed during benchmark");
    auto sorted=r.blockUs;std::sort(sorted.begin(),sorted.end());
    r.meanUs=std::accumulate(sorted.begin(),sorted.end(),0.)/sorted.size();
    r.p95Us=sorted[static_cast<std::size_t>(std::ceil(.95*sorted.size()))-1];r.maxUs=sorted.back();
    const auto budget=1e6*s.blockSize/s.sampleRate;
    r.deadlinePercent=100*r.meanUs/budget;r.realtimeFactor=budget/std::max(r.meanUs,1e-9);
    return r;
}
HammersteinResult measureHammerstein(Processor& p,ProcessSpec s,double peak,std::size_t n){
    validate(s,peak);
    if(!std::has_single_bit(n)||n<1024||n>262144)
        throw std::invalid_argument("Hammerstein requires FFT 1024-262144");
    // Eight distinct normalized impulse amplitudes identify degree 0..7.
    // Fit the constant term as well to avoid assuming a zero DC response.
    constexpr std::array<double,8> nodes={-1.,-.75,-.5,-.25,.25,.5,.75,1.};
    std::array<std::array<double,16>,8> a{};
    for(std::size_t i=0;i<8;++i){double v=1;for(std::size_t j=0;j<8;++j){a[i][j]=v;v*=nodes[i];}a[i][8+i]=1;}
    // Invert the fixed Vandermonde matrix once, with pivoting.
    for(std::size_t col=0;col<8;++col){
        auto pivot=col;for(std::size_t row=col+1;row<8;++row)if(std::abs(a[row][col])>std::abs(a[pivot][col]))pivot=row;
        if(std::abs(a[pivot][col])<1e-12)throw std::runtime_error("Singular identification matrix");
        std::swap(a[col],a[pivot]);auto div=a[col][col];for(auto& x:a[col])x/=div;
        for(std::size_t row=0;row<8;++row)if(row!=col){auto factor=a[row][col];for(std::size_t j=0;j<16;++j)a[row][j]-=factor*a[col][j];}
    }
    p.prepare(s);HammersteinResult r;r.latencySamples=p.latency();
    if(r.latencySamples>=n)throw std::runtime_error("Capture too short for plugin latency");
    const auto warmup=((static_cast<std::size_t>(std::ceil(s.sampleRate))+s.blockSize-1)/s.blockSize)*s.blockSize;
    auto capture=[&](double level){
        p.reset();std::vector<double> result(n),block(s.blockSize);
        for(std::size_t offset=0;offset<warmup+n;){
            auto count=std::min(s.blockSize,warmup+n-offset);std::fill(block.begin(),block.end(),0.);
            if(offset==warmup)block[0]=peak*level;
            p.process(std::span<double>(block.data(),count));
            for(std::size_t i=0;i<count;++i){if(!std::isfinite(block[i]))throw std::runtime_error("Non-finite kernel output");if(offset+i>=warmup)result[offset+i-warmup]=block[i];}
            offset+=count;
        }
        if(p.latency()!=r.latencySamples)throw std::runtime_error("Latency changed during identification");
        return result;
    };
    std::array<std::vector<double>,8> observed,coeff;
    for(std::size_t i=0;i<8;++i)observed[i]=capture(nodes[i]);
    for(std::size_t k=0;k<8;++k){coeff[k].assign(n,0.);for(std::size_t i=0;i<8;++i)for(std::size_t j=0;j<n;++j)coeff[k][j]+=a[k][8+i]*observed[i][j];}
    // Hold-out impulse checks polynomial interpolation, not general model validity.
    const auto validation=capture(.625);double error=0,power=0;
    for(std::size_t i=0;i<n;++i){double estimate=0;for(int k=7;k>=0;--k)estimate=estimate*.625+coeff[k][i];auto e=validation[i]-estimate;error+=e*e;power+=validation[i]*validation[i];}
    r.validationResidualRatio=std::sqrt(error/std::max(power,1e-30));
    const auto step=s.sampleRate/n,lo=std::max(step,20.),hi=std::min(20000.,s.sampleRate/2);
    for(std::size_t order=1;order<=7;++order){
        auto bins=fft(coeff[order]);std::size_t prev=0;
        for(int i=0;i<=400;++i){
            auto k=static_cast<std::size_t>(std::llround(lo*std::pow(hi/lo,i/400.)/step));
            if(k<=prev||k>n/2)continue;prev=k;
            r.points.push_back({order,k*step,20*std::log10(std::max(1e-12,std::abs(bins[k])/peak)),std::arg(bins[k])*180/std::numbers::pi});
        }
    }
    return r;
}
}
