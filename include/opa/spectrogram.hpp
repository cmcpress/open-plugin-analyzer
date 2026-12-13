// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <numbers>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
namespace opa {
inline constexpr std::size_t spectrogramMaxCells=1500000;
struct Spectrogram {
    double rate=0,start=0,stop=0,duration=0,peakDb=0;
    std::size_t fftSize=0,hop=0,frames=0,latency=0;
    int channel=0;bool exponential=false;
    std::vector<float> db;
    std::size_t bins()const{return fftSize/2+1;}
    double time(std::size_t frame)const{return (frame*hop+fftSize*.5)/rate;}
    double excitation(double t)const{
        auto fraction=std::clamp(t/duration,0.,1.);
        return exponential?start*std::pow(stop/start,fraction):start+(stop-start)*fraction;
    }
    float at(std::size_t frame,std::size_t bin)const{return db[frame*bins()+bin];}
};
// Full Hann-windowed one-sided peak dBFS spectrum. No harmonic prediction.
inline Spectrogram measureSpectrogram(Processor& p,ProcessSpec spec,double peakLevel,double start,double stop,
        double duration,std::size_t n,int overlap,int channel,bool exponential){
    if(!std::isfinite(spec.sampleRate)||spec.sampleRate<8000||spec.sampleRate>384000||
       !spec.blockSize||spec.blockSize>65536||!std::has_single_bit(n)||n<256||n>16384||
       !std::isfinite(peakLevel)||peakLevel<=0||peakLevel>1||!std::isfinite(start)||!std::isfinite(stop)||
       start<1||stop<=start||stop>=spec.sampleRate/2||!std::isfinite(duration)||duration<1||duration>30||
       (overlap!=2&&overlap!=4&&overlap!=8)||channel<0||channel>4)
        throw std::invalid_argument("Invalid 2D sweep settings (end frequency must be below Nyquist)");
    Spectrogram result;
    result.rate=spec.sampleRate;result.start=start;result.stop=stop;result.peakDb=20*std::log10(peakLevel);
    const auto count=static_cast<std::size_t>(std::llround(duration*spec.sampleRate));
    result.duration=count/spec.sampleRate;result.fftSize=n;result.hop=n/overlap;result.channel=channel;result.exponential=exponential;
    if(count<n+result.hop)throw std::invalid_argument("Sweep too short for FFT");
    result.frames=1+(count-n)/result.hop;
    if(result.frames>spectrogramMaxCells/result.bins())
        throw std::invalid_argument("2D sweep exceeds 1.5 million FFT cells; shorten duration or reduce overlap/sample rate");
    p.prepare(spec);if(channel&&!p.supportsStereo())throw std::runtime_error("Selected 2D sweep channel requires stereo input/output");
    result.latency=p.latency();if(result.latency>spec.sampleRate*10)throw std::runtime_error("Excessive 2D sweep latency");
    const auto warm=static_cast<std::size_t>(std::ceil(spec.sampleRate));
    std::vector<double> captured(count),l(spec.blockSize),r(spec.blockSize);
    const auto logRatio=std::log(stop/start);
    auto sample=[&](std::size_t i){
        double t=i/spec.sampleRate;
        double cycles=exponential?start*result.duration*std::expm1(logRatio*t/result.duration)/logRatio:
            start*t+(stop-start)*t*t/(2*result.duration);
        return peakLevel*std::sin(2*std::numbers::pi*cycles);
    };
    p.reset();
    for(std::size_t offset=0;offset<warm+count+result.latency;){
        auto size=std::min(spec.blockSize,warm+count+result.latency-offset);
        for(std::size_t j=0;j<size;++j){
            auto k=offset+j;double x=k>=warm&&k<warm+count?sample(k-warm):0.;
            l[j]=channel==2?0.:x;r[j]=channel==1?0.:channel==4?-x:x;
        }
        if(channel)p.processStereo({l.data(),size},{r.data(),size});else p.process({l.data(),size});
        for(std::size_t j=0;j<size;++j){
            if(!std::isfinite(l[j])||(channel&&!std::isfinite(r[j])))throw std::runtime_error("Non-finite 2D sweep output");
            auto k=offset+j;
            if(k>=warm+result.latency){
                captured[k-warm-result.latency]=channel==2?r[j]:channel==3?(l[j]+r[j])*.5:channel==4?(l[j]-r[j])*.5:l[j];
            }
        }
        offset+=size;
    }
    if(p.latency()!=result.latency)throw std::runtime_error("Plugin latency changed during 2D sweep");
    std::vector<double> window(n),block(n);double sum=0;
    for(std::size_t i=0;i<n;++i){window[i]=.5-.5*std::cos(2*std::numbers::pi*i/n);sum+=window[i];}
    result.db.reserve(result.frames*result.bins());
    for(std::size_t frame=0;frame<result.frames;++frame){
        for(std::size_t j=0;j<n;++j)block[j]=captured[frame*result.hop+j]*window[j];
        auto spectrum=fft(block);
        for(std::size_t bin=0;bin<result.bins();++bin){
            auto amplitude=std::abs(spectrum[bin])*(bin==0||bin==n/2?1.:2.)/sum;
            auto db=20*std::log10(std::max(1e-15,amplitude));
            if(!std::isfinite(db))throw std::runtime_error("Non-finite 2D spectrum");
            result.db.push_back(static_cast<float>(db));
        }
    }
    return result;
}
// ASCII hex of IEEE float32, exact round-trip, <=12 MB of cells. One line/frame.
inline void emitSpectrogram(const Spectrogram& s,std::ostream& out){
    static_assert(sizeof(float)==4&&std::numeric_limits<float>::is_iec559);
    out<<std::setprecision(17)<<"spectrogram_version=1\nsample_rate="<<s.rate<<"\nlatency_samples="<<s.latency
       <<"\nspectrogram_info="<<s.rate<<','<<s.start<<','<<s.stop<<','<<s.duration<<','<<s.peakDb<<','<<s.fftSize<<','<<s.hop<<','<<s.frames<<','<<s.channel<<','<<s.exponential<<','<<s.latency<<'\n';
    constexpr char hex[]="0123456789abcdef";
    std::string row(s.bins()*8,'0');
    for(std::size_t frame=0;frame<s.frames;++frame){
        for(std::size_t k=0;k<s.bins();++k){auto bits=std::bit_cast<std::uint32_t>(s.at(frame,k));for(int j=0;j<8;++j)row[k*8+j]=hex[(bits>>(28-4*j))&15];}
        out<<"spectrogram_row="<<frame<<','<<row<<'\n';
    }
    out<<"spectrogram_end=1\n";
}
inline Spectrogram parseSpectrogram(std::string_view raw){
    Spectrogram s;bool info=false,version=false,end=false;std::size_t frame=0;
    while(!raw.empty()){
        auto newline=raw.find('\n');auto line=raw.substr(0,newline);raw=newline==raw.npos?std::string_view{}:raw.substr(newline+1);
        if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
        if(line=="spectrogram_version=1")version=true;
        else if(line=="spectrogram_end=1")end=true;
        else if(line.starts_with("spectrogram_info=")){
            if(info||end)throw std::runtime_error("Duplicate spectrogram metadata");
            std::string fields(line.substr(17));std::replace(fields.begin(),fields.end(),',',' ');
            std::istringstream in(fields);in.imbue(std::locale::classic());int exp=0;
            if(!(in>>s.rate>>s.start>>s.stop>>s.duration>>s.peakDb>>s.fftSize>>s.hop>>s.frames>>s.channel>>exp>>s.latency)||
               !std::isfinite(s.rate)||s.rate<8000||s.rate>384000||!std::isfinite(s.start)||!std::isfinite(s.stop)||s.start<1||s.stop<=s.start||s.stop>=s.rate/2||
               !std::isfinite(s.duration)||s.duration<1||s.duration>30||!std::isfinite(s.peakDb)||s.peakDb>0||s.peakDb<-100||
               !std::has_single_bit(s.fftSize)||s.fftSize<256||s.fftSize>16384||!s.hop||(s.hop!=s.fftSize/2&&s.hop!=s.fftSize/4&&s.hop!=s.fftSize/8)||
               s.frames<2||s.frames>spectrogramMaxCells/s.bins()||s.channel<0||s.channel>4||(exp!=0&&exp!=1)||s.latency>s.rate*10)
                throw std::runtime_error("Invalid spectrogram metadata");
            const auto samples=static_cast<std::size_t>(std::llround(s.duration*s.rate));
            if(samples<s.fftSize+s.hop||s.frames!=1+(samples-s.fftSize)/s.hop)throw std::runtime_error("Inconsistent spectrogram grid");
            s.exponential=exp!=0;s.db.reserve(s.frames*s.bins());info=true;
        }else if(line.starts_with("spectrogram_row=")){
            if(!info||end||frame>=s.frames)throw std::runtime_error("Unexpected spectrogram row");
            auto value=line.substr(16);auto comma=value.find(',');
            if(comma==value.npos||value.substr(0,comma)!=std::to_string(frame))throw std::runtime_error("Invalid spectrogram row index");
            auto hex=value.substr(comma+1);if(hex.size()!=s.bins()*8)throw std::runtime_error("Incomplete spectrogram row");
            for(std::size_t k=0;k<s.bins();++k){
                std::uint32_t bits=0;for(int j=0;j<8;++j){char c=hex[k*8+j];unsigned digit=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:16;if(digit>15)throw std::runtime_error("Invalid spectrum hex");bits=(bits<<4)|digit;}
                auto v=std::bit_cast<float>(bits);if(!std::isfinite(v)||v<-300.01f)throw std::runtime_error("Invalid spectrum magnitude");s.db.push_back(v);
            }
            ++frame;
        }
    }
    if(!info||!version||!end||frame!=s.frames)throw std::runtime_error("Incomplete 2D sweep");
    return s;
}
inline void writeSpectrogramCsv(const Spectrogram& s,std::ostream& out){
    out.imbue(std::locale::classic());
    out<<std::setprecision(17)<<"time_s,excitation_hz,channel,sample_rate_hz,fft_size,hop_samples,input_peak_dbfs,sweep_start_hz,sweep_stop_hz,duration_s,exponential,latency_samples";
    for(std::size_t k=0;k<s.bins();++k)out<<",dbfs_peak_"<<k*s.rate/s.fftSize<<"_Hz";
    out<<'\n';
    for(std::size_t i=0;i<s.frames;++i){
        auto t=s.time(i);out<<t<<','<<s.excitation(t)<<','<<s.channel<<','<<s.rate<<','<<s.fftSize<<','<<s.hop<<','<<s.peakDb<<','<<s.start<<','<<s.stop<<','<<s.duration<<','<<s.exponential<<','<<s.latency;
        for(std::size_t k=0;k<s.bins();++k)out<<','<<std::setprecision(9)<<s.at(i,k);
        out<<'\n'<<std::setprecision(17);
    }
    if(!out)throw std::runtime_error("Spectrogram CSV write failed");
}
}
