// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include "opa/measurement_runner.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <ostream>
#include <iomanip>
#include <vector>
namespace opa {
struct NoiseCapture {
    double rate=0,hz=0,inputDb=0,dc=0,rms=0,carrier=0,snr=0;
    std::size_t n=0,latency=0;int averages=0,channel=0;
    bool driven=false,snrValid=false;
    std::vector<double> psd;
};
inline double noiseDb(double power){return 10*std::log10(std::max(1e-30,power));}
// Silent mode: total AC output PSD. Driven mode: variance of phase-aligned
// complex spectra across coherent periods; deterministic repeatable distortion
// cancels, but modulation and nonrepeatable distortion remain.
inline NoiseCapture measureNoise(Processor& p,ProcessSpec s,std::size_t n,int averages,int ch,bool driven,double hz,double peakLevel,double settle){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||!s.blockSize||s.blockSize>65536||
       !std::has_single_bit(n)||n<1024||n>65536||averages<4||averages>64||ch<0||ch>4||
       !std::isfinite(hz)||hz<=0||hz>=s.sampleRate/2||!std::isfinite(peakLevel)||peakLevel<=0||peakLevel>1||
       !std::isfinite(settle)||settle<.1||settle>5)
        throw std::invalid_argument("Invalid noise capture settings");
    NoiseCapture r;r.rate=s.sampleRate;r.n=n;r.averages=averages;r.channel=ch;r.driven=driven;r.inputDb=driven?20*std::log10(peakLevel):-300.;
    auto bin=std::clamp<std::size_t>(static_cast<std::size_t>(std::llround(hz*n/s.sampleRate)),1,n/2-1);
    r.hz=driven?bin*s.sampleRate/n:0;
    auto signal=driven?sine(n,bin,peakLevel):std::vector<double>(n,0.);
    std::vector<double> w(n),capture(n),l(s.blockSize),rr(s.blockSize),power(n/2+1),m2(n/2+1);
    Spectrum mean(n/2+1);double sumW2=0;
    for(std::size_t i=0;i<n;++i){w[i]=.5-.5*std::cos(2*std::numbers::pi*i/n);sumW2+=w[i]*w[i];}
    p.prepare(s);if(ch&&!p.supportsStereo())throw std::runtime_error("Noise capture requires stereo input/output");
    p.reset();r.latency=p.latency();if(r.latency>s.sampleRate*10)throw std::runtime_error("Excessive noise capture latency");
    auto warm=static_cast<std::size_t>(std::ceil(settle*s.sampleRate/n))*n;
    auto count=n*static_cast<std::size_t>(averages);std::complex<double> carrierSum{};int frames=0;
    for(std::size_t off=0;off<warm+r.latency+count;){
        auto size=std::min(s.blockSize,warm+r.latency+count-off);
        for(std::size_t j=0;j<size;++j){auto x=signal[(off+j)%n];l[j]=ch==2?0.:x;rr[j]=ch==1?0.:ch==4?-x:x;}
        if(ch)p.processStereo({l.data(),size},{rr.data(),size});else p.process({l.data(),size});
        for(std::size_t j=0;j<size;++j){
            auto y=ch==2?rr[j]:ch==3?(l[j]+rr[j])*.5:ch==4?(l[j]-rr[j])*.5:l[j];
            if(!std::isfinite(y))throw std::runtime_error("Non-finite noise capture");
            auto index=off+j;if(index<warm+r.latency)continue;
            auto k=(index-warm-r.latency)%n;capture[k]=y;
            if(k+1==n){
                ++frames;double dc=0;std::complex<double> carrier{};
                for(std::size_t i=0;i<n;++i){dc+=capture[i];if(driven){double phase=2*std::numbers::pi*bin*i/n;carrier+=capture[i]*std::complex<double>(std::cos(phase),-std::sin(phase));}}
                dc/=n;r.dc+=dc/averages;if(driven)carrierSum+=carrier/static_cast<double>(averages);
                for(std::size_t i=0;i<n;++i)capture[i]=(capture[i]-dc)*w[i];
                auto spectrum=fft(capture);
                for(std::size_t i=0;i<power.size();++i){
                    auto z=spectrum[i];power[i]+=std::norm(z)/averages;
                    if(driven){auto delta=z-mean[i];mean[i]+=delta/static_cast<double>(frames);m2[i]+=std::real(delta*std::conj(z-mean[i]));}
                }
            }
        }
        off+=size;
    }
    if(frames!=averages||p.latency()!=r.latency)throw std::runtime_error("Incomplete noise capture or changed latency");
    r.psd.resize(power.size());double sum=0;
    for(std::size_t i=0;i<power.size();++i){
        auto raw=driven?m2[i]/(averages-1):power[i];
        auto value=std::max(0.,raw)*(i==0||i==n/2?1.:2.)/(s.sampleRate*sumW2);
        if(!std::isfinite(value))throw std::runtime_error("Non-finite noise PSD");
        r.psd[i]=value;sum+=value*s.sampleRate/n;
    }
    r.rms=std::sqrt(sum);
    r.carrier=driven?2*std::abs(carrierSum)/n:0;
    // No infinite ratio is reported for silence or below numerical floor.
    r.snrValid=driven&&r.carrier>1e-15&&r.rms>1e-15;
    if(r.snrValid)r.snr=20*std::log10(r.carrier/std::sqrt(2.)/r.rms);
    return r;
}
inline void emitNoise(Processor& p,ProcessSpec s,std::size_t n,int averages,int ch,int mode,double hz,double peak,double settle,std::ostream& out,const MeasurementRunner* runner=nullptr,int maxDb=0){
    if(mode<0||mode>2)throw std::invalid_argument("Invalid noise mode");
    out<<std::scientific<<std::setprecision(12)<<"noise_version=1\nsample_rate="<<s.sampleRate<<"\nnoise_fft="<<n<<"\nnoise_averages="<<averages<<"\nnoise_channel="<<ch<<"\nnoise_mode="<<mode<<"\nnoise_settle_s="<<settle<<'\n';
    std::size_t latency=0;int rows=0;
    auto run=[&](double level){
        NoiseCapture r;runMeasurementPoint(p,runner,[&](Processor& point){r=measureNoise(point,s,n,averages,ch,mode!=0,hz,level,settle);});
        if(!rows){latency=r.latency;out<<"latency_samples="<<latency<<"\nnoise_actual_hz="<<r.hz<<'\n';}
        else if(latency!=r.latency)throw std::runtime_error("Latency changed between noise levels");
        ++rows;out<<"noise_summary="<<r.inputDb<<','<<r.rms<<','<<noiseDb(r.rms*r.rms)<<','<<r.dc<<','<<r.carrier<<','<<r.snr<<','<<r.snrValid<<'\n';
        if(mode==2)return;
        for(std::size_t i=0;i<r.psd.size();++i)out<<"noise_psd="<<i*s.sampleRate/n<<','<<r.psd[i]<<','<<noiseDb(r.psd[i])<<','<<noiseDb(r.psd[i]*s.sampleRate/n)<<'\n';
        // Strongest local maxima; candidates only, not proof of hum.
        std::vector<std::size_t> peaks;
        for(std::size_t i=1;i+1<r.psd.size();++i)if(r.psd[i]>r.psd[i-1]&&r.psd[i]>r.psd[i+1]&&r.psd[i]>1e-30)peaks.push_back(i);
        std::sort(peaks.begin(),peaks.end(),[&](auto a,auto b){return r.psd[a]>r.psd[b];});
        for(std::size_t j=0;j<std::min<std::size_t>(8,peaks.size());++j){auto i=peaks[j];out<<"noise_peak="<<i*s.sampleRate/n<<','<<noiseDb(r.psd[i])<<'\n';}
    };
    if(mode==2){for(int db=-60;db<=maxDb;db+=10)run(std::pow(10.,db/20.));}else run(peak);
    out<<"noise_rows="<<rows<<"\nnoise_end=1\n";
}
}
