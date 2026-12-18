// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include "opa/dsp.hpp"
#include <filesystem>
#include <fstream>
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
inline constexpr std::size_t reverbMaxSamples=3000000;
struct DecayFit {double seconds=-1,r2=0;};
struct DecayBand {
    double hz=0,energy=0,tailDb=-300;
    std::array<DecayFit,3> fit{};
    std::vector<double> db;
};
struct ReverbCapture{
    double rate=0,peak=0;std::size_t latency=0,hop=0;int channel=0;
    std::vector<float> impulse;
    std::vector<std::vector<float>> extra; // Stereo L/R or true stereo L->L,L->R,R->L,R->R.
    double sweepSeconds=0;
    // False denotes legacy latency-cropped records; true means sample 0 is stimulus launch.
    bool stimulusOrigin=false;
    std::vector<DecayBand> bands;
    std::size_t channels()const{return 1+extra.size();}
    const std::vector<float>& path(std::size_t i)const{return i?extra.at(i-1):impulse;}
    std::string pathName(std::size_t i)const{if(channel==5)return i?"Right":"Left";if(channel==6){const char* names[]={"L to L","L to R","R to L","R to R"};return names[i];}return channel==1?"Left":channel==2?"Right":channel==3?"Mid":channel==4?"Side":"Mono";}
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
        // A silent pre-delay is not part of the decay slope (EDT).
        if(k==0){auto onset=std::upper_bound(e.begin(),e.end(),b.energy,std::greater<double>());
            first=static_cast<std::size_t>(onset-e.begin());if(first) --first;}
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
inline std::vector<DecayBand> reverbBands(const std::vector<float>& impulse,double rate,std::size_t hop){
    std::vector<double> data(impulse.begin(),impulse.end());std::vector<DecayBand> bands;
    bands.push_back(analyzeDecay(data,rate,hop,0));
    for(double hz:{63.,125.,250.,500.,1000.,2000.,4000.,8000.,16000.}){
        if(hz*std::sqrt(2.)>=rate/2)continue;
        data.assign(impulse.begin(),impulse.end());
        for(int i=0;i<2;++i){decayFilter(data,rate,hz/std::sqrt(2.),true);decayFilter(data,rate,hz*std::sqrt(2.),false);}
        bands.push_back(analyzeDecay(data,rate,hop,hz));
    }return bands;
}
inline std::vector<double> reverbSweep(double rate,double peak,double seconds){
    auto n=static_cast<std::size_t>(std::llround(rate*seconds));std::vector<double> x(n);
    double lo=20,hi=std::min(20000.,rate*.45),k=std::log(hi/lo)/seconds;
    auto taper=std::max<std::size_t>(1,static_cast<std::size_t>(rate*.01));
    for(std::size_t i=0;i<n;++i){
        double phase=2*std::numbers::pi*lo*std::expm1(k*i/rate)/k;
        double edge=std::min(1.,std::min(i,n-1-i)/static_cast<double>(taper));
        x[i]=peak*std::sin(phase)*(.5-.5*std::cos(std::numbers::pi*edge));
    }return x;
}
// Regularized frequency-domain inverse of the actual tapered logarithmic
// excitation. Band-limited estimate, not separate nonlinear harmonic IRs.
// Scale by excitation peak to match the direct-impulse capture convention.
inline std::vector<float> deconvolveReverb(std::span<const double> sweep,std::span<const double> captured,std::size_t count,double peak){
    if(sweep.empty()||captured.size()!=sweep.size()-1+count||count==0)throw std::invalid_argument("Invalid sweep capture length");
    auto n=std::bit_ceil(captured.size());
    if(n>(1u<<22))throw std::runtime_error("Sweep deconvolution FFT exceeds 4194304 samples");
    std::vector<double> x(n);std::copy(sweep.begin(),sweep.end(),x.begin());auto X=fft(x);
    std::fill(x.begin(),x.end(),0.);std::copy(captured.begin(),captured.end(),x.begin());auto Y=fft(x);
    double maxPower=0;for(auto z:X)maxPower=std::max(maxPower,std::norm(z));
    if(!(maxPower>0)||!std::isfinite(maxPower))throw std::runtime_error("Invalid sweep spectrum");
    for(std::size_t i=0;i<n;++i){auto z=Y[i]*std::conj(X[i])/(std::norm(X[i])+maxPower*1e-8);x[i]=z.real();Y[i]=z;}
    X=fft(x);for(std::size_t i=0;i<n;++i)x[i]=Y[i].imag();Y=fft(x);
    std::vector<float> ir(count);
    for(std::size_t i=0;i<count;++i){double y=peak*(X[i].real()+Y[i].imag())/n;if(!std::isfinite(y)||std::abs(y)>std::numeric_limits<float>::max())throw std::runtime_error("Invalid deconvolved impulse");ir[i]=static_cast<float>(y);}
    return ir;
}
inline ReverbCapture captureReverb(Processor& p,ProcessSpec s,double peak,double duration,double settle,int channel,double sweepSeconds=0){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||!s.blockSize||s.blockSize>65536||
       !std::isfinite(peak)||peak<=0||peak>1||!std::isfinite(duration)||duration<1||duration>60||
       !std::isfinite(settle)||settle<.1||settle>5||channel<0||channel>6||
       (sweepSeconds!=0&&sweepSeconds!=2&&sweepSeconds!=5))
        throw std::invalid_argument("Invalid reverb capture settings");
    auto tailCount=static_cast<std::size_t>(std::llround(duration*s.sampleRate));
    std::size_t channels=channel==5?2:channel==6?4:1;
    if(tailCount>reverbMaxSamples/channels)throw std::invalid_argument("IR capture exceeds 3 million total channel samples: reduce duration, channels or sample rate");
    ReverbCapture r;r.rate=s.sampleRate;r.peak=peak;r.channel=channel;r.sweepSeconds=sweepSeconds;r.stimulusOrigin=true;
    auto stimulus=sweepSeconds?reverbSweep(s.sampleRate,peak,sweepSeconds):std::vector<double>{peak};
    p.prepare(s);if(channel&&!p.supportsStereo())throw std::runtime_error("Reverb capture requires stereo I/O");
    r.extra.resize(channels-1);
    auto warm=((static_cast<std::size_t>(std::ceil(settle*s.sampleRate))+s.blockSize-1)/s.blockSize)*s.blockSize;
    std::vector<double> l(s.blockSize),rr(s.blockSize);
    for(int pass=0;pass<(channel==6?2:1);++pass){
        p.reset();auto latency=p.latency();if(latency>s.sampleRate*10||(pass&&latency!=r.latency))throw std::runtime_error("Invalid or changed reverb latency");r.latency=latency;
        // Keep the entire real response from launch, plus the originally requested
        // post-reported-latency duration. Never synthesize the pre-latency region.
        auto count=tailCount+latency;
        if(count>reverbMaxSamples/channels)throw std::runtime_error("Full IR including latency exceeds sample budget");
        r.hop=std::max<std::size_t>(1,(count+1999)/2000);
        auto captureCount=count+stimulus.size()-1;
        if(sweepSeconds&&std::bit_ceil(captureCount)>(1u<<22))throw std::runtime_error("Sweep deconvolution FFT exceeds limit");
        std::vector<double> a(captureCount),b(channel>=5?captureCount:0);
        for(std::size_t off=0;off<warm+captureCount;){
            auto n=std::min(s.blockSize,warm+captureCount-off);
            for(std::size_t j=0;j<s.blockSize;++j){auto i=off+j;double x=i>=warm&&i-warm<stimulus.size()?stimulus[i-warm]:0.;
                l[j]=channel==2||(channel==6&&pass==1)?0.:x;rr[j]=channel==1||(channel==6&&pass==0)?0.:channel==4?-x:x;}
            if(channel)p.processStereo(l,rr);else p.process(l);
            for(std::size_t j=0;j<n;++j){
                auto y=channel==2?rr[j]:channel==3?(l[j]+rr[j])*.5:channel==4?(l[j]-rr[j])*.5:l[j];
                auto z=channel>=5?rr[j]:0.;
                if(!std::isfinite(y)||!std::isfinite(z)||std::abs(y)>std::numeric_limits<float>::max()||std::abs(z)>std::numeric_limits<float>::max())throw std::runtime_error("Invalid impulse output");
                if(off+j>=warm){auto i=off+j-warm;a[i]=y;if(channel>=5)b[i]=z;}
            }off+=n;
        }
        if(p.latency()!=latency)throw std::runtime_error("Latency changed during reverb capture");
        auto convert=[&](const std::vector<double>& x){return sweepSeconds?deconvolveReverb(stimulus,x,count,peak):std::vector<float>(x.begin(),x.end());};
        if(!pass){r.impulse=convert(a);if(channel>=5)r.extra[0]=convert(b);}
        else{r.extra[1]=convert(a);r.extra[2]=convert(b);}
    }
    r.bands=reverbBands(r.impulse,r.rate,r.hop);return r;
}
inline void emitReverbDecay(const std::vector<DecayBand>& bands,double rate,std::size_t hop,std::ostream& out){
    out<<std::scientific<<std::setprecision(12);
    for(auto& b:bands){
        out<<"reverb_fit="<<b.hz<<','<<b.energy<<','<<b.tailDb;
        for(auto q:b.fit)out<<','<<q.seconds<<','<<q.r2;out<<'\n';
        for(std::size_t j=0;j<b.db.size();++j)out<<"reverb_decay="<<b.hz<<','<<j*hop/rate<<','<<b.db[j]<<'\n';
    }
}
inline void emitReverb(const ReverbCapture& r,std::ostream& out){
    out<<std::scientific<<std::setprecision(12)<<"reverb_version="<<(r.stimulusOrigin?2:1)<<"\nreverb_time_origin="<<(r.stimulusOrigin?"stimulus_launch":"legacy_latency_cropped")<<"\nreverb_units=output_amplitude\nsample_rate="<<r.rate<<"\nlatency_samples="<<r.latency<<"\nreverb_channel="<<r.channel<<"\nreverb_peak="<<r.peak<<"\nreverb_samples="<<r.impulse.size()<<"\nreverb_hop="<<r.hop<<"\nreverb_bands="<<r.bands.size()<<"\nreverb_channels="<<r.channels()<<"\nreverb_sweep_seconds="<<r.sweepSeconds<<'\n';
    emitReverbDecay(r.bands,r.rate,r.hop,out);
    // Exact float32 samples, <=24 MB plus one path's decay table.
    constexpr char hex[]="0123456789abcdef";
    for(std::size_t c=0;c<r.channels();++c){auto& samples=r.path(c);std::string key=c?"reverb_raw"+std::to_string(c)+"=":"reverb_raw=";
        for(std::size_t i=0;i<samples.size();i+=2048){
            auto n=std::min<std::size_t>(2048,samples.size()-i);std::string row(n*8,'0');
            for(std::size_t j=0;j<n;++j){auto bits=std::bit_cast<std::uint32_t>(samples[i+j]);for(int k=0;k<8;++k)row[j*8+k]=hex[(bits>>(28-4*k))&15];}
            out<<key<<i<<','<<row<<'\n';
        }
    }
    out<<"reverb_end=1\n";
}
inline std::string reverbField(std::string_view raw,std::string_view key){
    while(!raw.empty()){
        auto end=raw.find('\n');auto line=raw.substr(0,end);raw=end==raw.npos?std::string_view{}:raw.substr(end+1);
        if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
        if(line.starts_with(key)&&line.size()>key.size()&&line[key.size()]=='=')return std::string(line.substr(key.size()+1));
    }return {};
}
// Decode raw samples separately from scalar/decay CSV records.
inline std::vector<float> decodeReverbRaw(std::string_view raw,std::size_t count,std::size_t channel=0){
    const std::string key=channel?"reverb_raw"+std::to_string(channel)+"=":"reverb_raw=";
    if(!count||count>reverbMaxSamples)throw std::runtime_error("Invalid impulse length");
    std::vector<float> data;data.reserve(count);
    while(!raw.empty()){
        auto end=raw.find('\n');auto line=raw.substr(0,end);raw=end==raw.npos?std::string_view{}:raw.substr(end+1);
        if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
        if(!line.starts_with(key))continue;
        line.remove_prefix(key.size());auto comma=line.find(',');
        if(comma==line.npos||line.substr(0,comma)!=std::to_string(data.size()))throw std::runtime_error("Invalid impulse chunk index");
        auto hex=line.substr(comma+1);if(hex.empty()||hex.size()%8||hex.size()/8>count-data.size())throw std::runtime_error("Invalid impulse chunk length");
        for(std::size_t i=0;i<hex.size();i+=8){std::uint32_t bits=0;for(int j=0;j<8;++j){char c=hex[i+j];unsigned d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:16;if(d>15)throw std::runtime_error("Invalid impulse sample");bits=(bits<<4)|d;}auto v=std::bit_cast<float>(bits);if(!std::isfinite(v))throw std::runtime_error("Non-finite impulse sample");data.push_back(v);}
    }
    if(data.size()!=count)throw std::runtime_error("Incomplete impulse response");return data;
}
inline void writeReverbCsv(const ReverbCapture& r,std::ostream& out){
    out<<std::setprecision(12)<<"sample_index,time_s,output_amplitude,input_excitation_peak,sample_rate_hz,channel,reported_latency_samples,sweep_seconds,path_index,path_name,time_origin\n";
    for(std::size_t c=0;c<r.channels();++c)for(std::size_t i=0;i<r.path(c).size();++i)out<<i<<','<<i/r.rate<<','<<r.path(c)[i]<<','<<r.peak<<','<<r.rate<<','<<r.channel<<','<<r.latency<<','<<r.sweepSeconds<<','<<c<<','<<r.pathName(c)<<','<<(r.stimulusOrigin?"stimulus_launch":"legacy_latency_cropped")<<'\n';
    if(!out)throw std::runtime_error("Impulse CSV write failed");
}
struct IrWavOptions{bool normalize=false,trimTail=false,restoreLatency=false;};
inline void writeIrWav(const std::filesystem::path& file,const ReverbCapture& r,IrWavOptions options={}){
    auto n=r.impulse.size(),channels=r.channels();
    if(!n||channels!=1&&channels!=2&&channels!=4||n>reverbMaxSamples/channels||!std::isfinite(r.rate)||r.rate<8000||r.rate>384000||!std::isfinite(r.peak)||r.peak<=0||r.latency>r.rate*10)throw std::invalid_argument("Invalid IR WAV dimensions");
    double peak=0;for(std::size_t c=0;c<channels;++c){if(r.path(c).size()!=n)throw std::runtime_error("Unequal IR path lengths");for(float v:r.path(c)){if(!std::isfinite(v))throw std::runtime_error("Non-finite IR");peak=std::max(peak,std::abs(double(v)));}}
    if(options.trimTail&&peak>0){auto threshold=peak*1e-4;std::size_t last=0;for(std::size_t c=0;c<channels;++c)for(std::size_t i=0;i<n;++i)if(std::abs(r.path(c)[i])>=threshold)last=std::max(last,i);n=std::min(n,last+1+static_cast<std::size_t>(r.rate*.02));}
    // Current captures already contain the measured pre-latency samples.
    auto prefix=options.restoreLatency&&!r.stimulusOrigin?r.latency:0;auto frames=n+prefix;
    double scale=options.normalize&&peak>0?1/peak:1/r.peak;
    auto rate=static_cast<unsigned>(std::llround(r.rate));auto bytes=frames*channels*4;
    std::ofstream out(file,std::ios::binary|std::ios::trunc);
    auto put=[&](std::uint64_t v,unsigned count){for(unsigned i=0;i<count;++i)out.put(static_cast<char>((v>>(8*i))&255));};
    // WAVEFORMATEXTENSIBLE for 4-channel IR, zero speaker mask (path order,
    // not speaker positions); IEEE float subtype. Mono/stereo plain float.
    bool ext=channels==4;out.write("RIFF",4);put((ext?72:48)+bytes,4);out.write("WAVEfmt ",8);put(ext?40:16,4);put(ext?0xfffe:3,2);put(channels,2);put(rate,4);put(rate*channels*4,4);put(channels*4,2);put(32,2);
    if(ext){put(22,2);put(32,2);put(0,4);const unsigned char guid[]={3,0,0,0,0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71};out.write(reinterpret_cast<const char*>(guid),16);}
    out.write("fact",4);put(4,4);put(frames,4);out.write("data",4);put(bytes,4);
    for(std::size_t i=0;i<frames;++i)for(std::size_t c=0;c<channels;++c){float sample=i<prefix?0.f:static_cast<float>(r.path(c)[i-prefix]*scale);if(!std::isfinite(sample))throw std::runtime_error("IR WAV sample overflow");put(std::bit_cast<std::uint32_t>(sample),4);}
    out.close();if(!out)throw std::runtime_error("IR WAV write failed");
}
}

