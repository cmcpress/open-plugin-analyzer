// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/hardware_capture.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <numbers>
#include <iomanip>
#include <locale>
#include <sstream>
#include <limits>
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
HardwareStimulus makeHardwareStimulus(unsigned rate,double peak,NullSignal kind,double seconds,double hz){
    if(rate<8000||rate>192000||!std::isfinite(peak)||peak<=0||peak>std::pow(10.,-12./20)||
       !std::isfinite(seconds)||seconds<.5||seconds>5||!std::isfinite(hz)||hz<=0||hz>=rate/2)throw std::invalid_argument("Hardware capture requires 8-192 kHz, peak <= -12 dBFS, 0.5-5 seconds");
    HardwareStimulus s;s.rate=rate;s.pilotStart=rate/4;s.pilotLength=2048;s.maxDelay=rate/2;
    s.payloadStart=s.pilotStart+s.pilotLength+rate;
    auto payload=makeNullSignal({static_cast<double>(rate),512},peak,hz,kind,seconds);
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
        if(ypower>xpower*1e-8&&corr>best){best=corr;r.delay=d;r.correlation=corr;r.gainDb=db(std::abs(dot)/xpower);r.polarity=dot<0?-1:1;}
    }
    if(best<.5)throw std::runtime_error("Loopback pilot not detected reliably; check cable, selected channels and levels");
    double noise=0;for(std::size_t i=0;i<s.pilotStart;++i)noise+=y[i]*y[i];
    r.noiseDbfs=db(std::sqrt(noise/s.pilotStart));
    if(s.period&&s.payloadLength==3*s.period){double power=0,err=0;auto start=s.payloadStart+s.period+r.delay;for(std::size_t i=0;i<s.period;++i){double v=y[start+s.period+i],q=v-y[start+i];power+=v*v;err+=q*q;}r.repeatabilityDb=power>1e-24?db(std::sqrt(err/power)):0.;}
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
ResponseResult relativeHardwareResponse(const ResponseResult& measured,const ResponseResult& baseline){
    ResponseResult out{baseline.latencySamples,{}};std::size_t j=0;
    for(auto& q:measured.points){while(j<baseline.points.size()&&baseline.points[j].hz<q.hz)++j;if(j==baseline.points.size())break;auto& b=baseline.points[j];if(b.hz!=q.hz||b.db<-80)continue;out.points.push_back({q.hz,q.db-b.db,std::remainder(q.phaseDegrees-b.phaseDegrees,360.),q.unwrappedDegrees-b.unwrappedDegrees});}return out;
}
namespace {
void validateVoltage(const HardwareVoltageReference& v){if(!std::isfinite(v.voltsRms)||v.voltsRms<=0||v.voltsRms>100||!std::isfinite(v.outputDigitalRms)||v.outputDigitalRms<=1e-9||v.outputDigitalRms>1||!std::isfinite(v.inputDigitalRms)||v.inputDigitalRms<=1e-9||v.inputDigitalRms>1)throw std::runtime_error("Invalid voltage reference");}
void validateProfile(const HardwareProfile& p){
    auto& c=p.calibration;if(p.route.empty()||p.route.size()>8192||p.rate<8000||p.rate>192000||p.peakDbfs<-60||p.peakDbfs>-12||c.delay>p.rate/2||!std::isfinite(c.correlation)||c.correlation<.5||c.correlation>1.001||!std::isfinite(c.gainDb)||!std::isfinite(c.noiseDbfs)||!std::isfinite(c.repeatabilityDb)||(c.polarity!=1&&c.polarity!=-1)||p.response.latencySamples!=c.delay||p.response.points.size()<10||p.response.points.size()>131072)throw std::runtime_error("Invalid calibration profile");
    double prev=0;for(auto& q:p.response.points){if(!std::isfinite(q.hz)||q.hz<=prev||q.hz>p.rate/2||!std::isfinite(q.db)||!std::isfinite(q.phaseDegrees)||!std::isfinite(q.unwrappedDegrees))throw std::runtime_error("Invalid calibration frequency grid");prev=q.hz;}if(p.voltage)validateVoltage(*p.voltage);
}
}
double HardwareVoltageReference::outputOffsetDbu()const{validateVoltage(*this);return 20*std::log10(voltsRms/.775)-20*std::log10(outputDigitalRms);}
double HardwareVoltageReference::inputOffsetDbu()const{validateVoltage(*this);return 20*std::log10(voltsRms/.775)-20*std::log10(inputDigitalRms);}
HardwareVoltageReference hardwareVoltageReference(const HardwareStimulus& s,std::span<const double> y,std::size_t delay,double volts){
    checkCapture(s,y);if(delay>s.maxDelay||s.period||s.payloadLength<=s.rate/2)throw std::invalid_argument("Use a direct-loopback sine capture for the voltage reference");
    // The generated payload includes 0.25 s silence. Use the central half of the active tone, excluding onset and tail.
    auto active=s.payloadLength-s.rate/4,start=s.payloadStart+active/4,count=active/2;double x=0,z=0,mean=0;
    for(std::size_t i=0;i<count;++i){auto a=s.samples[start+i],b=y[start+i+delay];x+=a*a;z+=b*b;mean+=b;}mean/=count;
    HardwareVoltageReference v{volts,std::sqrt(x/count),std::sqrt(std::max(0.,z/count-mean*mean))};validateVoltage(v);return v;
}
void writeHardwareProfile(std::ostream& o,const HardwareProfile& p){
    validateProfile(p);o.imbue(std::locale::classic());o<<std::setprecision(17)<<"OPA-HARDWARE-CAL-1\n"<<std::quoted(p.route)<<'\n'<<p.rate<<' '<<p.peakDbfs<<' '<<p.calibration.delay<<' '<<p.calibration.correlation<<' '<<p.calibration.gainDb<<' '<<p.calibration.noiseDbfs<<' '<<p.calibration.polarity<<' '<<p.calibration.repeatabilityDb<<'\n';
    o<<bool(p.voltage);if(p.voltage)o<<' '<<p.voltage->voltsRms<<' '<<p.voltage->outputDigitalRms<<' '<<p.voltage->inputDigitalRms;o<<'\n'<<p.response.points.size()<<'\n';for(auto& q:p.response.points)o<<q.hz<<' '<<q.db<<' '<<q.phaseDegrees<<' '<<q.unwrappedDegrees<<'\n';o<<"END\n";if(!o)throw std::runtime_error("Cannot write calibration profile");
}
HardwareProfile readHardwareProfile(std::istream& in){
    in.imbue(std::locale::classic());HardwareProfile p;std::string magic;std::size_t count=0;int voltage=0;
    if(!(in>>magic)||magic!="OPA-HARDWARE-CAL-1"||!(in>>std::quoted(p.route)>>p.rate>>p.peakDbfs>>p.calibration.delay>>p.calibration.correlation>>p.calibration.gainDb>>p.calibration.noiseDbfs>>p.calibration.polarity>>p.calibration.repeatabilityDb>>voltage)||voltage<0||voltage>1)throw std::runtime_error("Invalid calibration header");
    if(voltage){HardwareVoltageReference v;if(!(in>>v.voltsRms>>v.outputDigitalRms>>v.inputDigitalRms))throw std::runtime_error("Invalid voltage reference");p.voltage=v;}
    if(!(in>>count)||count<10||count>131072)throw std::runtime_error("Invalid calibration point count");p.response.latencySamples=p.calibration.delay;p.response.points.resize(count);for(auto& q:p.response.points)if(!(in>>q.hz>>q.db>>q.phaseDegrees>>q.unwrappedDegrees))throw std::runtime_error("Truncated calibration response");if(!(in>>magic)||magic!="END"||(in>>magic))throw std::runtime_error("Invalid calibration ending");validateProfile(p);return p;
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
