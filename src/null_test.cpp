// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/null_test.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <locale>
#include <numbers>
#include <sstream>
#include <stdexcept>
namespace opa {
namespace {
constexpr double pi=std::numbers::pi;
void check(const NullAudio& x){
    if(x.rate<8000||x.rate>384000||x.samples.empty()||x.samples.size()>maxNullSamples||x.latency>x.rate*10ull||x.latency>=x.samples.size())
        throw std::invalid_argument("Invalid null audio dimensions");
    if(!x.right.empty()&&x.right.size()!=x.samples.size())throw std::runtime_error("Mismatched stereo null channels");
    for(auto* ch:{&x.samples,&x.right})for(double v:*ch)if(!std::isfinite(v))throw std::runtime_error("Non-finite null audio");
}
void put(std::ostream& f,uint64_t x,unsigned n){for(unsigned i=0;i<n;++i)f.put(static_cast<char>((x>>(8*i))&255));}
uint64_t get(std::istream& f,unsigned n){uint64_t x=0;for(unsigned i=0;i<n;++i){int c=f.get();if(c==EOF)throw std::runtime_error("Truncated null audio");x|=static_cast<uint64_t>(c)<<(8*i);}return x;}
NullMetrics metrics(std::span<const double> a,std::span<const double> b,double factor=1){
    long double ref=0,err=0;NullMetrics r;
    for(std::size_t i=0;i<a.size();++i){double d=a[i]-factor*b[i];if(!std::isfinite(d))throw std::runtime_error("Non-finite null residual");ref+=static_cast<long double>(a[i])*a[i];err+=static_cast<long double>(d)*d;r.peak=std::max(r.peak,std::abs(d));}
    r.referenceRms=std::sqrt(static_cast<double>(ref/a.size()));r.residualRms=std::sqrt(static_cast<double>(err/a.size()));
    r.referenceSilent=r.referenceRms==0;r.perfect=r.peak==0;
    r.relativeDb=r.referenceSilent||r.perfect?0:20*std::log10(r.residualRms/r.referenceRms);
    return r;
}
}
NullAudio makeNullSignal(ProcessSpec s,double peak,double hz,NullSignal kind,double seconds,std::uint32_t seed){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||!std::isfinite(peak)||peak<=0||peak>1||
       !std::isfinite(hz)||hz<=0||hz>=s.sampleRate/2||!std::isfinite(seconds)||seconds<.25||seconds>10)
        throw std::invalid_argument("Invalid null signal settings");
    NullAudio x{static_cast<unsigned>(s.sampleRate),0,{}};
    auto active=static_cast<std::size_t>(std::llround(s.sampleRate*seconds));
    auto tail=static_cast<std::size_t>(s.sampleRate*.25);
    x.samples.resize(active+tail);
    if(!seed)throw std::invalid_argument("Noise seed must be nonzero");
    uint32_t rng=seed;auto random=[&]{rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return 2.*rng/4294967295.-1.;};
    double pink[7]={};
    const double hi=std::min(20000.,.45*s.sampleRate),ratio=hi/20.,duration=active/s.sampleRate;
    for(std::size_t i=0;i<active;++i){
        double t=i/s.sampleRate,v=0;
        switch(kind){
        case NullSignal::sine:v=std::sin(2*pi*hz*t);break;
        case NullSignal::sweep:v=std::sin(2*pi*20.*duration/std::log(ratio)*(std::pow(ratio,t/duration)-1));break;
        case NullSignal::multitone:
            for(double f:{53.,113.,241.,509.,1031.,2053.,4099.,8209.,16411.})if(f<hi)v+=std::sin(2*pi*f*t+.001*f);break;
        case NullSignal::white:v=random();break;
        case NullSignal::pink:{
            auto w=random();pink[0]=.99886*pink[0]+.0555179*w;pink[1]=.99332*pink[1]+.0750759*w;
            pink[2]=.969*pink[2]+.153852*w;pink[3]=.8665*pink[3]+.3104856*w;pink[4]=.55*pink[4]+.5329522*w;pink[5]=-.7616*pink[5]-.016898*w;
            v=pink[0]+pink[1]+pink[2]+pink[3]+pink[4]+pink[5]+pink[6]+.5362*w;pink[6]=.115926*w;break;}
        case NullSignal::impulse:v=i==0?1.:0.;break;
        }
        x.samples[i]=v;
    }
    double max=0;for(double v:x.samples)max=std::max(max,std::abs(v));
    if(max==0)throw std::runtime_error("Silent generated signal");
    for(auto& v:x.samples)v*=peak/max;
    check(x);return x;
}
void makeStereoNullSignal(NullAudio& x,std::size_t active){
    check(x);if(!active||active>x.samples.size())throw std::invalid_argument("Invalid stereo stimulus length");
    x.right=x.samples;auto shift=std::min<std::size_t>(137,active-1);std::rotate(x.right.begin(),x.right.begin()+shift,x.right.begin()+active);
}
NullAudio nullBasis(const NullAudio& x,int basis){
    check(x);if(x.right.empty()||basis<0||basis>3)throw std::invalid_argument("Stereo basis unavailable");
    NullAudio out{x.rate,x.latency,x.samples};if(basis==1)out.samples=x.right;
    else if(basis>=2)for(std::size_t i=0;i<out.samples.size();++i)out.samples[i]=(x.samples[i]+(basis==2?x.right[i]:-x.right[i]))*.5;
    return out;
}
NullAudio captureNull(Processor& p,ProcessSpec s,const NullAudio& input){
    check(input);
    if(input.latency||s.sampleRate!=input.rate||s.blockSize==0||s.blockSize>65536)throw std::invalid_argument("Null capture settings mismatch");
    p.prepare(s);p.reset();auto latency=p.latency();
    if(latency>input.rate*10ull||latency>maxNullSamples-input.samples.size())throw std::runtime_error("Excessive plugin latency");
    NullAudio out{input.rate,latency,std::vector<double>(input.samples.size()+latency)};
    bool stereo=!input.right.empty();if(stereo&&!p.supportsStereo())throw std::runtime_error("Every active stage must support stereo null capture");
    if(stereo)out.right.resize(out.samples.size());
    // Equal one-second silence preroll, rounded to a block boundary.
    std::vector<double> block(s.blockSize),right(s.blockSize);
    const auto warm=((input.rate+s.blockSize-1)/s.blockSize)*s.blockSize;
    for(std::size_t i=0;i<warm;i+=s.blockSize){std::fill(block.begin(),block.end(),0.);std::fill(right.begin(),right.end(),0.);if(stereo)p.processStereo(block,right);else p.process(block);for(double x:block)if(!std::isfinite(x))throw std::runtime_error("Non-finite preroll output");}
    for(std::size_t i=0;i<out.samples.size();){
        auto count=std::min(s.blockSize,out.samples.size()-i);
        for(std::size_t j=0;j<count;++j)block[j]=i+j<input.samples.size()?input.samples[i+j]:0.;
        if(stereo){for(std::size_t j=0;j<count;++j)right[j]=i+j<input.right.size()?input.right[i+j]:0.;p.processStereo({block.data(),count},{right.data(),count});for(std::size_t j=0;j<count;++j)out.right[i+j]=right[j];}
        else p.process(std::span<double>(block.data(),count));
        for(std::size_t j=0;j<count;++j){if(!std::isfinite(block[j]))throw std::runtime_error("Non-finite capture output");out.samples[i+j]=block[j];}
        i+=count;
    }
    if(p.latency()!=latency)throw std::runtime_error("Plugin latency changed during null capture");
    check(out);return out;
}
void writeNullAudio(const std::filesystem::path& path,const NullAudio& x){
    check(x);std::ofstream f(path,std::ios::binary|std::ios::trunc);f.write(x.right.empty()?"OPANUL01":"OPANUL02",8);
    put(f,x.rate,4);put(f,x.latency,4);put(f,x.samples.size(),4);
    for(double v:x.samples)put(f,std::bit_cast<uint64_t>(v),8);for(double v:x.right)put(f,std::bit_cast<uint64_t>(v),8);
    f.close();if(!f)throw std::runtime_error("Cannot write null capture");
}
NullAudio readNullAudio(const std::filesystem::path& path){
    std::ifstream f(path,std::ios::binary);char magic[8]{};f.read(magic,8);
    bool stereo=std::string(magic,8)=="OPANUL02";if(!f||(!stereo&&std::string(magic,8)!="OPANUL01"))throw std::runtime_error("Invalid null capture header");
    NullAudio x; x.rate=static_cast<unsigned>(get(f,4));x.latency=static_cast<std::size_t>(get(f,4));auto n=get(f,4);
    if(!n||n>maxNullSamples||std::filesystem::file_size(path)!=20+(stereo?16:8)*n)throw std::runtime_error("Invalid null capture size");
    x.samples.resize(static_cast<std::size_t>(n));for(auto& v:x.samples)v=std::bit_cast<double>(get(f,8));if(stereo){x.right.resize(x.samples.size());for(auto& v:x.right)v=std::bit_cast<double>(get(f,8));}check(x);return x;
}
void writeFloatWav(const std::filesystem::path& path,unsigned rate,std::span<const double> x,std::span<const double> right){
    if(rate<8000||rate>384000||x.empty()||x.size()>maxNullSamples)throw std::invalid_argument("Invalid WAV dimensions");
    std::ofstream f(path,std::ios::binary|std::ios::trunc);
    // IEEE float WAV, interleaved stereo when requested. No clipping or normalization.
    if(!right.empty()&&right.size()!=x.size())throw std::invalid_argument("Mismatched WAV channels");unsigned channels=right.empty()?1:2;
    f.write("RIFF",4);put(f,48+4*channels*x.size(),4);f.write("WAVEfmt ",8);put(f,16,4);put(f,3,2);put(f,channels,2);
    put(f,rate,4);put(f,rate*4*channels,4);put(f,4*channels,2);put(f,32,2);
    f.write("fact",4);put(f,4,4);put(f,x.size(),4);f.write("data",4);put(f,4*channels*x.size(),4);
    // Buffer exact little-endian float32 bytes rather than four stream calls per sample.
    std::array<char,32768> bytes{};std::size_t used=0;
    auto sample=[&](double v){
        float a=static_cast<float>(v);if(!std::isfinite(a))throw std::runtime_error("WAV value outside float32 range");
        auto bits=std::bit_cast<std::uint32_t>(a);
        for(unsigned j=0;j<4;++j)bytes[used++]=static_cast<char>((bits>>(8*j))&255);
        if(used==bytes.size()){f.write(bytes.data(),static_cast<std::streamsize>(used));used=0;}
    };
    for(std::size_t i=0;i<x.size();++i){sample(x[i]);if(channels==2)sample(right[i]);}
    if(used)f.write(bytes.data(),static_cast<std::streamsize>(used));
    f.close();if(!f)throw std::runtime_error("Cannot write WAV");
}
NullResult compareNull(const NullAudio& input,const NullAudio& a,const NullAudio& b,bool align,bool match,std::optional<double> linkedGain){
    check(input);check(a);check(b);if(!input.right.empty()||!a.right.empty()||!b.right.empty())throw std::invalid_argument("Select a stereo basis first");
    auto n=input.samples.size();
    if(input.latency||a.rate!=input.rate||b.rate!=input.rate||a.samples.size()!=n+a.latency||b.samples.size()!=n+b.latency)
        throw std::runtime_error("Null captures do not match input");
    auto ar=std::span<const double>(a.samples).first(n),br=std::span<const double>(b.samples).first(n);
    auto aa=std::span<const double>(a.samples).subspan(a.latency,n),ba=std::span<const double>(b.samples).subspan(b.latency,n);
    NullResult r;r.raw=metrics(ar,br);r.aligned=metrics(aa,ba);
    auto av=align?aa:ar,bv=align?ba:br;
    long double dot=0,power=0;
    for(std::size_t i=0;i<n;++i){dot+=static_cast<long double>(av[i])*bv[i];power+=static_cast<long double>(bv[i])*bv[i];}
    if(power>0&&std::isfinite(static_cast<double>(dot/power))){r.gainFactor=std::max(0.,static_cast<double>(dot/power));r.gainFitAvailable=true;}
    if(linkedGain){if(!std::isfinite(*linkedGain)||*linkedGain<0)throw std::invalid_argument("Invalid linked gain");r.gainFactor=*linkedGain;r.gainFitAvailable=true;}
    r.matched=metrics(av,bv,r.gainFactor);r.alignmentEnabled=align;r.matchingEnabled=match&&r.gainFitAvailable;
    auto factor=r.matchingEnabled?r.gainFactor:1.;
    r.selected=metrics(av,bv,factor);r.a.assign(av.begin(),av.end());r.b.assign(bv.begin(),bv.end());r.residual.resize(n);
    for(std::size_t i=0;i<n;++i)r.residual[i]=av[i]-factor*bv[i];
    // First up-to-65536 samples, Hann window, peak amplitude per bin; not whole-file FFT.
    auto fftN=std::bit_floor(std::min<std::size_t>(n,65536));
    if(fftN>=64){
        std::vector<double> windowed(fftN);double sum=0;
        for(std::size_t i=0;i<fftN;++i){auto w=.5-.5*std::cos(2*pi*i/fftN);sum+=w;windowed[i]=r.residual[i]*w;}
        auto bins=fft(windowed);auto step=static_cast<double>(input.rate)/fftN;
        for(std::size_t k=1;k<=fftN/2;){
            auto stop=std::min(fftN/2+1,k+std::max<std::size_t>(1,k/180)),best=k;double v=0;
            for(auto j=k;j<stop;++j){auto amp=std::abs(bins[j])*(j==fftN/2?1.:2.)/sum;if(amp>v){v=amp;best=j;}}
            r.spectrum.push_back({best*step,20*std::log10(std::max(1e-15,v))});k=stop;
        }
    }
    return r;
}
StereoNullSummary compareStereoNull(const NullAudio& input,const NullAudio& a,const NullAudio& b,bool align,bool match){
    check(input);check(a);check(b);auto n=input.samples.size();
    if(input.right.empty()||a.right.empty()||b.right.empty()||input.latency||a.rate!=input.rate||b.rate!=input.rate||a.samples.size()!=n+a.latency||b.samples.size()!=n+b.latency)throw std::runtime_error("Stereo captures do not match input");
    StereoNullSummary s;long double dot=0,power=0;auto ao=align?a.latency:0,bo=align?b.latency:0;
    for(std::size_t i=0;i<n;++i){dot+=static_cast<long double>(a.samples[i+ao])*b.samples[i+bo]+static_cast<long double>(a.right[i+ao])*b.right[i+bo];power+=static_cast<long double>(b.samples[i+bo])*b.samples[i+bo]+static_cast<long double>(b.right[i+bo])*b.right[i+bo];}
    if(power>0&&std::isfinite(static_cast<double>(dot/power))){s.gain=std::max(0.,static_cast<double>(dot/power));s.gainValid=true;}
    for(int i=0;i<4;++i){auto aa=nullBasis(a,i),bb=nullBasis(b,i);auto ar=std::span<const double>(aa.samples).first(n),br=std::span<const double>(bb.samples).first(n),al=std::span<const double>(aa.samples).subspan(a.latency,n),bl=std::span<const double>(bb.samples).subspan(b.latency,n);s.raw[i]=metrics(ar,br);s.aligned[i]=metrics(al,bl);s.selected[i]=metrics(align?al:ar,align?bl:br,match&&s.gainValid?s.gain:1.);}
    return s;
}
std::string nullMetricsText(const NullAudio& in,const NullAudio& a,const NullAudio& b,const NullResult& r){
    std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(17);
    out<<"sample_rate_hz="<<in.rate<<"\nsamples="<<in.samples.size()<<"\nlatency_a_samples="<<a.latency<<"\nlatency_b_samples="<<b.latency
       <<"\nlatency_alignment="<<r.alignmentEnabled<<"\ngain_matching="<<r.matchingEnabled<<"\ngain_fit_available="<<r.gainFitAvailable<<"\ngain_factor_b="<<r.gainFactor<<'\n';
    auto print=[&](const char* prefix,const NullMetrics& m){
        out<<prefix<<"_reference_rms="<<m.referenceRms<<'\n'<<prefix<<"_residual_rms="<<m.residualRms<<'\n'<<prefix<<"_peak="<<m.peak<<'\n'<<prefix<<"_perfect="<<m.perfect<<'\n'<<prefix<<"_reference_silent="<<m.referenceSilent<<'\n';
        if(!m.referenceSilent&&!m.perfect)out<<prefix<<"_relative_db="<<m.relativeDb<<'\n';
    };
    print("raw",r.raw);print("aligned",r.aligned);print("matched",r.matched);print("selected",r.selected);
    for(auto& p:r.spectrum)out<<"null_spectrum="<<p.hz<<','<<p.dbfs<<'\n';
    out<<"null_end=1\n";return out.str();
}
}

