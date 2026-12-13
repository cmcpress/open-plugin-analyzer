// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/stereo.hpp"
#include "opa/dsp.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <numbers>
namespace opa {
StereoResponse measureStereoResponse(Processor& p,ProcessSpec s,double peak,std::size_t n){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||
       !s.blockSize||s.blockSize>65536||!std::has_single_bit(n)||n<64||n>1048576||
       !std::isfinite(peak)||peak<=0||peak>1)throw std::invalid_argument("Invalid stereo settings");
    p.prepare(s);
    if(!p.supportsStereo())throw std::runtime_error("True stereo requires a matching stereo input/output layout");
    StereoResponse result;result.sampleRate=s.sampleRate;result.latencySamples=p.latency();
    if(result.latencySamples>=n)throw std::runtime_error("FFT capture too short for reported latency");
    const auto warm=((static_cast<std::size_t>(std::ceil(s.sampleRate))+s.blockSize-1)/s.blockSize)*s.blockSize;
    std::vector<double> l(s.blockSize),r(s.blockSize);
    for(unsigned input=0;input<2;++input){
        std::vector<double> left(n),right(n);
        for(double sign:{1.,-1.}){
            p.reset();
            for(std::size_t offset=0;offset<warm+n;){
                auto count=std::min(s.blockSize,warm+n-offset);
                std::fill(l.begin(),l.end(),0.);std::fill(r.begin(),r.end(),0.);
                if(offset==warm)(input?r:l)[0]=sign*peak;
                p.processStereo({l.data(),count},{r.data(),count});
                for(std::size_t i=0;i<count;++i){
                    if(!std::isfinite(l[i])||!std::isfinite(r[i]))throw std::runtime_error("Non-finite stereo output");
                    if(offset+i>=warm){left[offset+i-warm]+=sign*l[i]/(2*peak);right[offset+i-warm]+=sign*r[i]/(2*peak);}
                }
                offset+=count;
            }
            if(p.latency()!=result.latencySamples)throw std::runtime_error("Plugin latency changed during stereo measurement");
        }
        auto a=fft(left),b=fft(right);a.resize(n/2+1);b.resize(n/2+1);
        result.paths[input]=std::move(a);result.paths[2+input]=std::move(b);
    }
    for(unsigned i=4;i<8;++i)result.paths[i].resize(n/2+1);
    for(std::size_t k=0;k<=n/2;++k){
        auto a=result.paths[0][k],b=result.paths[1][k],c=result.paths[2][k],d=result.paths[3][k];
        result.paths[4][k]=(a+b+c+d)*.5;
        result.paths[5][k]=(a-b+c-d)*.5;
        result.paths[6][k]=(a+b-c-d)*.5;
        result.paths[7][k]=(a-b-c+d)*.5;
        for(auto& path:result.paths)if(!std::isfinite(path[k].real())||!std::isfinite(path[k].imag()))throw std::runtime_error("Non-finite transfer function");
    }
    return result;
}

StereoResponse measureStereoBroadband(Processor& p,ProcessSpec s,double peak,std::size_t n){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||
       !s.blockSize||s.blockSize>65536||!std::has_single_bit(n)||n<64||n>1048576||
       !std::isfinite(peak)||peak<=0||peak>1)throw std::invalid_argument("Invalid stereo broadband settings");
    p.prepare(s);
    if(!p.supportsStereo())throw std::runtime_error("True stereo requires a matching stereo input/output layout");
    StereoResponse result;result.sampleRate=s.sampleRate;result.latencySamples=p.latency();
    if(result.latencySamples>s.sampleRate*10)throw std::runtime_error("Excessive stereo latency");
    // Same low-crest-factor periodic excitation as the mono broadband measurement.
    std::vector<double> re(n),im(n),signal(n);
    for(std::size_t k=1;k<n/2;++k){
        auto phase=std::numbers::pi*static_cast<double>(k)*(k-1)/(n/2);
        re[k]=re[n-k]=std::cos(phase);im[k]=std::sin(phase);im[n-k]=-im[k];
    }
    re[n/2]=1.;
    auto a=fft(re),b=fft(im);double max=0;
    for(std::size_t i=0;i<n;++i){signal[i]=(a[i].real()+b[i].imag())/n;max=std::max(max,std::abs(signal[i]));}
    if(max<=0)throw std::runtime_error("Empty stereo broadband excitation");
    for(auto& x:signal)x*=peak/max;
    auto in=fft(signal);
    const auto settle=((result.latencySamples+n-1)/n+2)*n;
    std::vector<double> l(s.blockSize),r(s.blockSize),left(n),right(n);
    for(unsigned input=0;input<4;++input){
        // L only, R only, identical L/R (Mid), opposite L/R (Side).
        p.reset();
        for(std::size_t offset=0;offset<settle+n;){
            auto count=std::min(s.blockSize,settle+n-offset);
            for(std::size_t j=0;j<count;++j){
                auto x=signal[(offset+j)%n];
                l[j]=input==1?0.:x;r[j]=input==0?0.:input==3?-x:x;
            }
            p.processStereo({l.data(),count},{r.data(),count});
            for(std::size_t j=0;j<count;++j){
                if(!std::isfinite(l[j])||!std::isfinite(r[j]))throw std::runtime_error("Non-finite stereo broadband output");
                if(offset+j>=settle){
                    auto k=offset+j-settle;
                    left[k]=input<2?l[j]:(l[j]+r[j])*.5;
                    right[k]=input<2?r[j]:(l[j]-r[j])*.5;
                }
            }
            offset+=count;
        }
        if(p.latency()!=result.latencySamples)throw std::runtime_error("Plugin latency changed during stereo broadband measurement");
        auto x=fft(left),y=fft(right);x.resize(n/2+1);y.resize(n/2+1);
        x[0]=y[0]=0.;
        for(std::size_t k=1;k<=n/2;++k){
            if(std::abs(in[k])<1e-12)throw std::runtime_error("Insufficient stereo broadband input energy");
            x[k]/=in[k];y[k]/=in[k];
            if(!std::isfinite(x[k].real())||!std::isfinite(x[k].imag())||!std::isfinite(y[k].real())||!std::isfinite(y[k].imag()))throw std::runtime_error("Non-finite stereo broadband response");
        }
        auto index=input<2?input:input+2;
        result.paths[index]=std::move(x);result.paths[index+2]=std::move(y);
    }
    return result;
}
}
