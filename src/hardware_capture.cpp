// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/hardware_capture.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <numbers>
namespace opa {
namespace {
void checkCapture(const HardwareStimulus& s,std::span<const double> y){
    if(y.size()!=s.samples.size()||s.pilotLength==0||s.pilotStart+s.pilotLength+s.maxDelay>y.size()||
       s.payloadStart+s.payloadLength+s.maxDelay>y.size())throw std::invalid_argument("Invalid hardware capture dimensions");
    for(double x:y)if(!std::isfinite(x))throw std::runtime_error("Non-finite hardware capture");
}
double db(double v){return 20*std::log10(std::max(1e-15,v));}
void put(std::ostream& f,uint64_t x,unsigned n){for(unsigned i=0;i<n;++i)f.put(static_cast<char>((x>>(8*i))&255));}
}
HardwareStimulus makeHardwareStimulus(unsigned rate,double peak,NullSignal kind,double seconds){
    if(rate<8000||rate>192000||!std::isfinite(peak)||peak<=0||peak>std::pow(10.,-12./20)||
       !std::isfinite(seconds)||seconds<.5||seconds>5)throw std::invalid_argument("Hardware capture requires 8-192 kHz, peak <= -12 dBFS, 0.5-5 seconds");
    HardwareStimulus s;s.rate=rate;s.pilotStart=rate/4;s.pilotLength=2048;s.maxDelay=rate/2;
    s.payloadStart=s.pilotStart+s.pilotLength+rate;
    auto payload=makeNullSignal({static_cast<double>(rate),512},peak,1000,kind,seconds);
    if(kind==NullSignal::white){
        // Periodic white excitation, three identical periods for settled FFT ratio.
        s.period=std::bit_ceil(static_cast<std::size_t>(rate/2));
        auto period=makeNullSignal({static_cast<double>(rate),512},peak,1000,kind,static_cast<double>(s.period)/rate);
        payload.samples.resize(3*s.period);
        for(std::size_t i=0;i<payload.samples.size();++i)payload.samples[i]=period.samples[i%s.period];
    }
    s.payloadLength=payload.samples.size();s.samples.resize(s.payloadStart+s.payloadLength+rate);
    uint32_t rng=0x8573ab12;
    const auto pilotPeak=std::min(peak,std::pow(10.,-30./20));
    for(std::size_t i=0;i<s.pilotLength;++i){
        rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;
        s.samples[s.pilotStart+i]=pilotPeak*(2.*rng/4294967295.-1.);
    }
    std::copy(payload.samples.begin(),payload.samples.end(),s.samples.begin()+s.payloadStart);
    return s;
}
HardwareCalibration estimateHardwareLoopback(const HardwareStimulus& s,std::span<const double> y){
    checkCapture(s,y);
    // FFT cross correlation of the known pilot with the bounded return window.
    auto n=std::bit_ceil(s.pilotLength+s.maxDelay+s.pilotLength);
    std::vector<double> a(n),b(n);
    std::copy_n(s.samples.begin()+s.pilotStart,s.pilotLength,a.begin());
    std::copy_n(y.begin()+s.pilotStart,s.pilotLength+s.maxDelay,b.begin());
    auto A=fft(a),B=fft(b);
    std::vector<double> re(n),im(n);
    for(std::size_t k=0;k<n;++k){auto q=std::conj(A[k])*B[k];re[k]=q.real();im[k]=q.imag();}
    auto R=fft(re),I=fft(im);
    double xpower=0,ypower=0;for(std::size_t i=0;i<s.pilotLength;++i){xpower+=a[i]*a[i];ypower+=b[i]*b[i];}
    HardwareCalibration r;double best=0;
    for(std::size_t d=0;d<=s.maxDelay;++d){
        if(d){ypower+=b[d+s.pilotLength-1]*b[d+s.pilotLength-1]-b[d-1]*b[d-1];}
        auto dot=(R[d].real()+I[d].imag())/n;
        auto corr=ypower>1e-20?std::abs(dot)/std::sqrt(xpower*ypower):0.;
        // Reject tiny noise-only windows even if a spurious normalized score is high.
        if(ypower>xpower*1e-8&&corr>best){best=corr;r.delay=d;r.correlation=corr;r.gainDb=db(std::abs(dot)/xpower);}
    }
    if(best<.5)throw std::runtime_error("Loopback pilot not detected reliably; check cable, selected channels and levels");
    double noise=0;for(std::size_t i=0;i<s.pilotStart;++i)noise+=y[i]*y[i];
    r.noiseDbfs=db(std::sqrt(noise/s.pilotStart));
    return r;
}
ResponseResult hardwareResponse(const HardwareStimulus& s,std::span<const double> y,std::size_t delay){
    checkCapture(s,y);
    if(!s.period||delay>s.maxDelay||s.payloadLength!=3*s.period)throw std::invalid_argument("Periodic broadband capture required");
    auto start=s.payloadStart+2*s.period;
    auto x=fft(std::span<const double>(s.samples).subspan(start,s.period));
    auto z=fft(y.subspan(start+delay,s.period));
    ResponseResult r{delay,{}};
    double prev=0,unwrap=0;bool first=true;
    // Skip very weak excitation bins, which cannot support a reliable transfer estimate.
    double max=0;for(std::size_t k=1;k<s.period/2;++k)max=std::max(max,std::abs(x[k]));
    for(std::size_t k=1;k<s.period/2;++k){
        auto hz=static_cast<double>(s.rate)*k/s.period;if(hz<20||hz>20000)continue;
        if(std::abs(x[k])<max*.02)continue;
        auto ratio=z[k]/x[k];auto phase=std::arg(ratio)*180/std::numbers::pi;
        if(first){unwrap=phase;first=false;}else unwrap+=std::remainder(phase-prev,360.);
        prev=phase;r.points.push_back({hz,db(std::abs(ratio)),phase,unwrap});
    }
    return r;
}
void writeStereoFloatWav(const std::filesystem::path& path,unsigned rate,std::span<const double> l,std::span<const double> r){
    if(rate<8000||rate>192000||l.empty()||l.size()!=r.size()||l.size()>maxNullSamples)throw std::invalid_argument("Invalid stereo WAV dimensions");
    std::ofstream f(path,std::ios::binary|std::ios::trunc);
    f.write("RIFF",4);put(f,48+8*l.size(),4);f.write("WAVEfmt ",8);put(f,16,4);put(f,3,2);put(f,2,2);
    put(f,rate,4);put(f,rate*8,4);put(f,8,2);put(f,32,2);
    f.write("fact",4);put(f,4,4);put(f,l.size(),4);f.write("data",4);put(f,8*l.size(),4);
    for(std::size_t i=0;i<l.size();++i)for(double v:{l[i],r[i]}){
        float a=static_cast<float>(v);if(!std::isfinite(a))throw std::runtime_error("Non-finite stereo WAV value");
        put(f,std::bit_cast<uint32_t>(a),4);
    }
    f.close();if(!f)throw std::runtime_error("Cannot write stereo WAV");
}
}
