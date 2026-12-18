// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/processor.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>
namespace opa {
static HarmonicResult measureHarmonicsImpl(Processor& p, ProcessSpec spec,double hz,double inputPeak,
                       std::size_t n,std::size_t harmonics,std::vector<double>* bins=nullptr,bool details=true) {
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       spec.blockSize==0||spec.blockSize>65536||!std::has_single_bit(n)||n<64||n>1048576||
       !std::isfinite(hz)||hz<=0||hz>=spec.sampleRate/2||
       !std::isfinite(inputPeak)||inputPeak<=0||inputPeak>1||harmonics<2)
        throw std::invalid_argument("Invalid measurement settings");
    auto bin=static_cast<std::size_t>(std::llround(hz*n/spec.sampleRate));
    if(bin==0||bin>(n-1)/2) throw std::invalid_argument("Frequency not resolvable below Nyquist");
    p.prepare(spec); p.reset();
    auto latency=p.latency();
    if(latency>static_cast<std::size_t>(spec.sampleRate*10)) throw std::runtime_error("Latency exceeds 10 seconds");
    // Run a continuous coherent tone, discard >=1 second and reported latency.
    const auto warmup=static_cast<std::size_t>(std::ceil(spec.sampleRate))+latency;
    std::vector<double> result(n), block(spec.blockSize);
    const auto signal=sine(n,bin,inputPeak);
    for(std::size_t offset=0;offset<warmup+n;) {
        const auto count=std::min(spec.blockSize,warmup+n-offset);
        // Render a complete final block with continuous coherent excitation,
        // retaining only the exact requested FFT window.
        for(std::size_t i=0;i<spec.blockSize;++i)
            block[i]=signal[(offset+i)%n];
        p.process(block);
        for(std::size_t i=0;i<count;++i) {
            if(!std::isfinite(block[i])) throw std::runtime_error("Non-finite plugin output");
            if(offset+i>=warmup) result[offset+i-warmup]=block[i];
        }
        offset+=count;
    }
    if(p.latency()!=latency)throw std::runtime_error("Plugin latency changed during tone measurement");
    auto s=fft(result);
    if(bins){bins->resize(n/2+1);for(std::size_t k=0;k<=n/2;++k)(*bins)[k]=peak(s,k);}
    auto fundamental=peak(s,bin);
    if(!std::isfinite(fundamental)||fundamental<=1e-15)throw std::runtime_error("No measurable fundamental");
    auto db=[](double a){return 20*std::log10(std::max(1e-15,a));};
    HarmonicResult r{};
    r.tone={spec.sampleRate*bin/n,db(fundamental/inputPeak),0,latency};
    r.dc=s[0].real()/n;
    double harmonicPower=0,noisePower=0,otherPower=0;
    for(std::size_t k=1;k<=n/2;++k){
        const double a=peak(s,k);
        const double power=a*a*(k==n/2?1.0:0.5);
        if(k!=bin){
            noisePower+=power;
            if(k%bin==0&&k<n/2)harmonicPower+=power;
            else otherPower+=power;
        }
    }
    const auto fundamentalPower=fundamental*fundamental/2;
    r.tone.thdRatio=std::sqrt(harmonicPower/fundamentalPower);
    r.thdnRatio=std::sqrt(noisePower/fundamentalPower);
    r.residualRatio=std::sqrt(otherPower/fundamentalPower);
    if(!details)return r;
    // All in-band harmonics contribute to THD; report up to the requested count.
    for(std::size_t k=1;k<=harmonics&&k<=(n-1)/2/bin;++k){
        const double a=peak(s,k*bin);
        r.harmonics.push_back({k,r.tone.frequencyHz*k,db(a),db(a/fundamental)});
    }
    // Full-band spectrum, peak-preserving grouping for bounded display output.
    const double step=spec.sampleRate/n;
    std::size_t start=1;
    while(start<=n/2){
        auto stop=std::min(n/2+1,start+std::max<std::size_t>(1,start/180));
        auto best=start;double a=peak(s,start);
        for(auto k=start+1;k<stop;++k){auto v=peak(s,k);if(v>a){a=v;best=k;}}
        r.spectrum.push_back({step*best,db(a)});
        start=stop;
    }
    // Show up to two periods of actual samples, aligning input by reported latency.
    const auto count=std::min(n,static_cast<std::size_t>(std::ceil(2.0*n/bin))+1);
    const auto stride=std::max<std::size_t>(1,(count+1023)/1024);
    for(std::size_t i=0;i<count;i+=stride){
        auto j=(warmup+i-latency)%n;
        double x=inputPeak*std::sin(2*std::numbers::pi*static_cast<double>(bin)*j/n);
        r.waveform.push_back({1000.0*i/spec.sampleRate,x,result[i]});
    }
    return r;
}
HarmonicResult measureHarmonics(Processor& p,ProcessSpec spec,double hz,double inputPeak,std::size_t n,std::size_t harmonics){
    return measureHarmonicsImpl(p,spec,hz,inputPeak,n,harmonics);
}
HarmonicMetrics measureHarmonicMetrics(Processor& p,ProcessSpec spec,double hz,double inputPeak,std::size_t n){
    auto r=measureHarmonicsImpl(p,spec,hz,inputPeak,n,10,nullptr,false);
    return {r.tone,r.thdnRatio};
}
AliasResult measureAliasing(Processor& p,ProcessSpec spec,double hz,double inputPeak,std::size_t n){
    std::vector<double> bins;
    AliasResult r;
    r.measured=measureHarmonicsImpl(p,spec,hz,inputPeak,n,20,&bins);
    auto fundamental=static_cast<std::size_t>(std::llround(r.measured.tone.frequencyHz*n/spec.sampleRate));
    auto fold=[n](std::size_t k){k%=n;return std::min(k,n-k);};
    // Exclude collisions with DC, Nyquist, fundamental, or any other
    // candidate order in the finite model. Count a spectral bin only once.
    std::vector<unsigned> counts(n/2+1);
    for(std::size_t order=1;order<=20;++order)++counts[fold(order*fundamental)];
    double sum=0;
    for(std::size_t order=2;order<=20;++order){
        if(order*fundamental<=n/2)continue;
        auto k=fold(order*fundamental);
        if(k==0||k==n/2||counts[k]!=1){++r.ambiguousCount;continue;}
        auto ratio=bins[k]/bins[fundamental];
        sum+=ratio*ratio;
        r.candidates.push_back({order,order*r.measured.tone.frequencyHz,
            k*spec.sampleRate/n,20*std::log10(std::max(1e-15,ratio))});
    }
    r.candidateRatio=std::sqrt(sum);
    return r;
}
ToneResult measureTone(Processor& p,ProcessSpec spec,double hz,double inputPeak,std::size_t n,std::size_t harmonics){
    auto r=measureHarmonics(p,spec,hz,inputPeak,n,harmonics);
    // Preserve historical limited-order THD API for existing callers.
    double sum=0;
    for(auto& h:r.harmonics)if(h.order>1)sum+=std::pow(10.0,h.dbc/10);
    r.tone.thdRatio=std::sqrt(sum);
    return r.tone;
}
ResponseResult measureResponse(Processor& p,ProcessSpec spec,double inputPeak,std::size_t n) {
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       spec.blockSize==0||spec.blockSize>65536||!std::has_single_bit(n)||n<64||n>1048576||
       !std::isfinite(inputPeak)||inputPeak<=0||inputPeak>1)
        throw std::invalid_argument("Invalid response settings");
    p.prepare(spec);
    const auto latency=p.latency();
    if(latency>=n)throw std::runtime_error("FFT capture too short for reported latency");
    // Start the impulse on a block boundary after at least one second of silence.
    auto warmup=((static_cast<std::size_t>(std::ceil(spec.sampleRate))+spec.blockSize-1)/spec.blockSize)*spec.blockSize;
    std::vector<double> impulse(n),block(spec.blockSize);
    for(double sign:{1.0,-1.0}) {
        p.reset();
        for(std::size_t offset=0;offset<warmup+n;) {
            auto count=std::min(spec.blockSize,warmup+n-offset);
            std::fill(block.begin(),block.end(),0.0);
            if(offset==warmup)block[0]=sign*inputPeak;
            p.process(block);
            for(std::size_t i=0;i<count;++i){
                if(!std::isfinite(block[i]))throw std::runtime_error("Non-finite plugin output");
                if(offset+i>=warmup)impulse[offset+i-warmup]+=sign*block[i]/(2*inputPeak);
            }
            offset+=count;
        }
    }
    if(p.latency()!=latency)throw std::runtime_error("Plugin latency changed during measurement");
    auto spectrum=fft(impulse);
    ResponseResult r{latency,{}};
    r.points.reserve(n/2+1);
    double prev=0,unwrapped=0;
    for(std::size_t k=0;k<=n/2;++k) {
        auto phase=std::arg(spectrum[k])*180/std::numbers::pi;
        if(k==0)unwrapped=phase;
        else unwrapped+=std::remainder(phase-prev,360.0);
        prev=phase;
        auto db=20*std::log10(std::max(1e-12,std::abs(spectrum[k])));
        r.points.push_back({spec.sampleRate*k/n,db,phase,unwrapped});
    }
    return r;
}

ResponseResult measureSteadyResponse(Processor& p,ProcessSpec spec,double peak){
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       spec.blockSize==0||spec.blockSize>65536||!std::isfinite(peak)||peak<=0||peak>1)
        throw std::invalid_argument("Invalid steady response settings");
    p.prepare(spec);p.reset();
    auto latency=p.latency();
    if(latency>static_cast<std::size_t>(spec.sampleRate*10))throw std::runtime_error("Excessive latency");
    ResponseResult result{latency,{}};
    const double upper=std::min(20000.,.48*spec.sampleRate);
    std::vector<double> block(spec.blockSize);
    auto rounded=[&](double samples){return static_cast<std::size_t>(std::ceil(samples/spec.blockSize))*spec.blockSize;};
    double prev=0,unwrapped=0,lastHz=0;
    for(int i=0;i<=180;++i){
        double target=20*std::pow(upper/20.,i/180.);
        // Coherent integer-cycle capture with >=12 cycles and >=100 ms.
        auto n=rounded(std::max(.1,12/target)*spec.sampleRate);
        auto cycles=static_cast<std::size_t>(std::llround(target*n/spec.sampleRate));
        auto hz=spec.sampleRate*cycles/n;
        if(hz<=lastHz||hz>=spec.sampleRate/2)continue;
        auto w=2*std::numbers::pi*cycles/n;
        auto settle=rounded((std::max(i==0?1.:.25,12/hz))*spec.sampleRate+latency);
        // Maintain a steady tone through settling and capture. Do not reinitialize between tones.
        double re=0,im=0;
        for(std::size_t offset=0;offset<settle+n;offset+=spec.blockSize){
            for(std::size_t j=0;j<spec.blockSize;++j){
                double theta=w*static_cast<double>((offset+j)%n);
                block[j]=peak*std::sin(theta);
            }
            p.process(block);
            for(std::size_t j=0;j<spec.blockSize;++j){
                if(!std::isfinite(block[j]))throw std::runtime_error("Non-finite stepped-sine output");
                if(offset+j>=settle){
                    double theta=w*static_cast<double>((offset+j)%n);
                    re+=block[j]*std::sin(theta);im+=block[j]*std::cos(theta);
                }
            }
        }
        if(p.latency()!=latency)throw std::runtime_error("Latency changed during stepped-sine response");
        double db=20*std::log10(std::max(1e-12,2*std::hypot(re,im)/(peak*n)));
        double phase=std::atan2(im,re)*180/std::numbers::pi;
        // Remove known integer delay before sparse phase unwrapping, then restore it.
        double delayPhase=360*hz*latency/spec.sampleRate;
        double compensated=std::remainder(phase+delayPhase,360.);
        if(result.points.empty())unwrapped=compensated;
        else unwrapped+=std::remainder(compensated-prev,360.);
        prev=compensated;lastHz=hz;
        result.points.push_back({hz,db,phase,unwrapped-delayPhase});
    }
    return result;
}

BroadbandResponse::BroadbandResponse(Processor& p,ProcessSpec spec,double peak,bool initialize):spec_(spec){
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||spec.blockSize==0||spec.blockSize>65536||
       !std::isfinite(peak)||peak<=0||peak>1)throw std::invalid_argument("Invalid broadband settings");
    if(initialize){p.prepare(spec);p.reset();}
    latency_=p.latency();
    if(latency_>spec.sampleRate*10)throw std::runtime_error("Excessive broadband latency");
    n_=std::bit_ceil(static_cast<std::size_t>(std::ceil(spec.sampleRate/3.)));
    n_=std::clamp<std::size_t>(n_,4096,131072);
    // Equal spectral magnitudes, Schroeder-style phases for reduced crest factor.
    // Inverse transform of conjugate-symmetric spectrum using two real forward FFTs.
    std::vector<double> re(n_),im(n_);
    for(std::size_t k=1;k<n_/2;++k){
        auto phase=std::numbers::pi*static_cast<double>(k)*(k-1)/(n_/2);
        re[k]=re[n_-k]=std::cos(phase);im[k]=std::sin(phase);im[n_-k]=-im[k];
    }
    re[n_/2]=1.;
    auto a=fft(re),b=fft(im);signal_.resize(n_);
    double max=0;
    for(std::size_t i=0;i<n_;++i){signal_[i]=(a[i].real()+b[i].imag())/n_;max=std::max(max,std::abs(signal_[i]));}
    if(max<=0)throw std::runtime_error("Empty broadband excitation");
    for(auto& x:signal_)x*=peak/max;
    settle_=((latency_+n_-1)/n_+2)*n_;
    output_.resize(n_);block_.resize(spec.blockSize);
}
bool BroadbandResponse::advance(Processor& p,std::size_t maxSamples){
    auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(8);
    std::size_t done=0;
    while(offset_<settle_+n_){
        auto count=std::min(spec_.blockSize,settle_+n_-offset_);
        for(std::size_t j=0;j<spec_.blockSize;++j)block_[j]=signal_[(offset_+j)%n_];
        p.process(block_);
        for(std::size_t j=0;j<count;++j){
            if(!std::isfinite(block_[j]))throw std::runtime_error("Non-finite broadband output");
            if(offset_+j>=settle_)output_[offset_+j-settle_]=block_[j];
        }
        offset_+=count;done+=count;
        if(done>=maxSamples||std::chrono::steady_clock::now()>=until)break;
    }
    if(p.latency()!=latency_)throw std::runtime_error("Latency changed during broadband measurement");
    return offset_==settle_+n_;
}
ResponseResult BroadbandResponse::result()const{
    if(offset_!=settle_+n_)throw std::logic_error("Broadband capture not complete");
    auto in=fft(signal_),out=fft(output_);
    ResponseResult r{latency_,{}};r.points.reserve(n_/2);
    double prev=0,unwrap=0;
    for(std::size_t k=1;k<=n_/2;++k){
        if(std::abs(in[k])<1e-12)throw std::runtime_error("Insufficient broadband input energy");
        auto ratio=out[k]/in[k];auto phase=std::arg(ratio)*180/std::numbers::pi;
        double hz=spec_.sampleRate*k/n_,delay=360*hz*latency_/spec_.sampleRate;
        auto corrected=std::remainder(phase+delay,360.);
        if(k==1)unwrap=corrected;else unwrap+=std::remainder(corrected-prev,360.);
        prev=corrected;
        r.points.push_back({hz,20*std::log10(std::max(1e-12,std::abs(ratio))),phase,unwrap-delay});
    }
    return r;
}
ResponseResult measureBroadbandResponse(Processor& p,ProcessSpec spec,double peak){
    BroadbandResponse measurement(p,spec,peak);
    while(!measurement.advance(p)){}
    return measurement.result();
}
}

