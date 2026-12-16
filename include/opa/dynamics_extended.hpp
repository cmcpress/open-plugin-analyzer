// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>
#include <array>
#include <ostream>
#include <iomanip>
#include <limits>
namespace opa {
struct DynamicSample{double ms,input,output,gain;int segment;};
struct CompressorFit{bool valid=false;double threshold=0,ratio=0,knee=0,offset=0,error=0,branchDifference=0;};
struct DynamicCapture{
    double rate=0,hz=0,low=0,high=0,settle=0,up=0,down=0;
    std::size_t latency=0,period=0;
    int channel=0;bool ramp=false;
    double attack=-1,release=-1,base=0,held=0,recovered=0;
    CompressorFit fit;
    std::vector<DynamicSample> points;
};
inline CompressorFit fitCompressor(const std::vector<DynamicSample>& points,double low,double high){
    CompressorFit best;best.error=std::numeric_limits<double>::infinity();
    // Compare interpolated ascending/descending branches on a uniform level grid.
    // Fit a continuous soft-knee compressor to their mean only when agreement is good.
    std::vector<DynamicSample> a,b;
    for(auto p:points){if(p.segment==1)a.push_back(p);if(p.segment==2)b.push_back(p);}
    std::reverse(b.begin(),b.end());
    if(a.size()<8||b.size()<8)return {};
    auto interp=[](const auto& v,double x){
        auto it=std::lower_bound(v.begin(),v.end(),x,[](const auto& p,double hz){return p.input<hz;});
        if(it==v.begin())return it->gain;if(it==v.end())return v.back().gain;
        auto prev=it-1;auto u=(x-prev->input)/(it->input-prev->input);
        return prev->gain+u*(it->gain-prev->gain);
    };
    std::vector<double> x,y;double disagreement=0;
    auto start=std::ceil(std::max({low,a.front().input,b.front().input})),stop=std::floor(std::min({high,a.back().input,b.back().input}));
    for(double v=start;v<=stop;v+=1){auto g1=interp(a,v),g2=interp(b,v);x.push_back(v);y.push_back((g1+g2)*.5);disagreement+=(g1-g2)*(g1-g2);}
    if(x.size()<12)return {};
    best.branchDifference=std::sqrt(disagreement/x.size());
    if(best.branchDifference>1.||y.front()-y.back()<3.)return best;
    for(double threshold=start+4;threshold<=stop-4;threshold+=.5)for(double knee:{0.,1.,2.,3.,4.,6.,8.,10.,12.,16.,20.}){
        if(threshold-knee/2<start||threshold+knee/2>stop)continue;
        auto term=[&](double v){auto q=v-threshold;if(knee==0)return std::max(0.,q);if(q<=-knee/2)return 0.;if(q>=knee/2)return q;return (q+knee/2)*(q+knee/2)/(2*knee);};
        double sx=0,sy=0,sxx=0,sxy=0;for(std::size_t i=0;i<x.size();++i){auto z=term(x[i]);sx+=z;sy+=y[i];sxx+=z*z;sxy+=z*y[i];}
        auto den=x.size()*sxx-sx*sx;if(den<=1e-12)continue;
        auto slope=(x.size()*sxy-sx*sy)/den;if(slope>=-.05||slope<-.99)continue;
        auto offset=(sy-slope*sx)/x.size();double error=0;
        for(std::size_t i=0;i<x.size();++i){auto residual=y[i]-offset-slope*term(x[i]);error+=residual*residual;}
        error=std::sqrt(error/x.size());
        if(error<best.error){best.threshold=threshold;best.knee=knee;best.ratio=1/(1+slope);best.offset=offset;best.error=error;}
    }
    best.valid=std::isfinite(best.error)&&best.error<=.75;
    return best;
}
inline DynamicCapture measureDynamicCapture(Processor& p,ProcessSpec s,double hz,double low,double high,double settle,double up,double down,int ch,bool ramp){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||!s.blockSize||s.blockSize>65536||
       !std::isfinite(hz)||hz<20||hz>s.sampleRate/8||!std::isfinite(low)||!std::isfinite(high)||low<-100||high>0||high-low<3||
       !std::isfinite(settle)||settle<.1||settle>5||!std::isfinite(up)||up<.1||up>(ramp?30:5)||!std::isfinite(down)||down<.1||down>(ramp?30:10)||ch<0||ch>4)
        throw std::invalid_argument("Invalid extended dynamics settings");
    DynamicCapture r;r.rate=s.sampleRate;r.period=static_cast<std::size_t>(std::llround(s.sampleRate/hz));r.hz=s.sampleRate/r.period;
    r.low=low;r.high=high;r.channel=ch;r.ramp=ramp;
    auto cycles=[&](double t){return static_cast<std::size_t>(std::ceil(t*r.hz));};
    auto a=cycles(settle),b=cycles(up),c=cycles(down),total=a+b+c;
    if(total>80000)throw std::invalid_argument("Dynamics capture exceeds 80000 cycles; reduce tone frequency or duration");
    r.settle=a/r.hz;r.up=b/r.hz;r.down=c/r.hz;
    auto n=total*r.period;
    auto level=[&](std::size_t i){
        if(i<a*r.period)return low;
        if(i<(a+b)*r.period)return ramp?low+(high-low)*(i-a*r.period)/double(b*r.period):high;
        if(!ramp)return low;
        return high-(high-low)*std::min(1.,(i-(a+b)*r.period)/double(c*r.period));
    };
    std::vector<double> sn(r.period),cs(r.period);
    for(std::size_t i=0;i<r.period;++i){auto phase=2*std::numbers::pi*i/r.period;sn[i]=std::sin(phase);cs[i]=std::cos(phase);}
    auto input=[&](std::size_t i){return std::pow(10.,level(i)/20)*sn[i%r.period];};
    p.prepare(s);if(ch&&!p.supportsStereo())throw std::runtime_error("Selected dynamics channel requires stereo input/output");
    p.reset();r.latency=p.latency();if(r.latency>s.sampleRate*10)throw std::runtime_error("Excessive dynamics latency");
    std::vector<double> l(s.blockSize),rr(s.blockSize);
    r.points.reserve(total);double re=0,im=0,ir=0,ii=0;
    auto db=[](double v){return 20*std::log10(std::max(1e-15,v));};
    for(std::size_t off=0;off<n+r.latency;){
        auto count=std::min(s.blockSize,n+r.latency-off);
        // Continue the endpoint tone through the full terminal processing block.
        for(std::size_t j=0;j<s.blockSize;++j){auto v=input(off+j);l[j]=ch==2?0.:v;rr[j]=ch==1?0.:ch==4?-v:v;}
        if(ch)p.processStereo(l,rr);else p.process(l);
        for(std::size_t j=0;j<count;++j){
            auto y=ch==2?rr[j]:ch==3?(l[j]+rr[j])*.5:ch==4?(l[j]-rr[j])*.5:l[j];
            if(!std::isfinite(y))throw std::runtime_error("Non-finite dynamics output");
            if(off+j<r.latency)continue;
            auto k=off+j-r.latency,phase=k%r.period;auto x=input(k);
            re+=y*cs[phase];im+=y*sn[phase];ir+=x*cs[phase];ii+=x*sn[phase];
            if(phase+1==r.period){
                auto i=k/r.period;auto in=db(2*std::hypot(ir,ii)/r.period),out=db(2*std::hypot(re,im)/r.period);
                r.points.push_back({1000*(i+.5)/r.hz,in,out,out-in,i<a?0:i<a+b?1:2});re=im=ir=ii=0;
            }
        }
        off+=count;
    }
    if(p.latency()!=r.latency||r.points.size()!=total)throw std::runtime_error("Incomplete dynamics capture or changed latency");
    auto tail=[&](std::size_t end,std::size_t count){auto nTail=std::min(count,cycles(.1));double sum=0;for(auto i=end-nTail;i<end;++i)sum+=r.points[i].gain;return sum/nTail;};
    r.base=tail(a,a);r.held=tail(a+b,b);r.recovered=tail(total,c);
    if(ramp)r.fit=fitCompressor(r.points,low,high);
    else{
        auto crossing=[&](std::size_t first,std::size_t end,double initial,double target){
            auto delta=target-initial;if(std::abs(delta)<.5)return -1.;
            auto goal=initial+.6321205588*delta,prev=initial;
            for(auto i=first;i<end;++i){auto v=r.points[i].gain;if((delta>0&&v>=goal)||(delta<0&&v<=goal)){auto fraction=v==prev?0.:std::clamp((goal-prev)/(v-prev),0.,1.);return std::max(0.,1000*(i-first-.5+fraction)/r.hz);}prev=v;}
            return -1.;
        };
        r.attack=crossing(a,a+b,r.base,r.held);// A release constant needs a measurable gain change during the high step.
        if(std::abs(r.held-r.base)>=.5)r.release=crossing(a+b,total,r.held,r.recovered);
    }
    return r;
}
inline void emitDynamicCapture(const DynamicCapture& r,std::ostream& out){
    out<<std::scientific<<std::setprecision(12)<<"dynamic_capture_version=1\nsample_rate="<<r.rate<<"\nfrequency_hz="<<r.hz<<"\nlatency_samples="<<r.latency<<"\ndynamic_ramp="<<r.ramp<<"\ndynamic_channel="<<r.channel<<"\ndynamic_low="<<r.low<<"\ndynamic_high="<<r.high<<"\ndynamic_settle_s="<<r.settle<<"\ndynamic_up_s="<<r.up<<"\ndynamic_down_s="<<r.down<<"\ndynamic_count="<<r.points.size()<<"\nattack_ms="<<r.attack<<"\nrelease_ms="<<r.release<<"\nbaseline_gain_db="<<r.base<<"\nhigh_gain_db="<<r.held<<"\nrecovered_gain_db="<<r.recovered<<"\ncompressor_fit_valid="<<r.fit.valid<<"\n";
    if(r.ramp)out<<"compressor_branch_difference_db="<<r.fit.branchDifference<<'\n';
    if(r.fit.valid)out<<"compressor_threshold_dbfs="<<r.fit.threshold<<"\ncompressor_ratio="<<r.fit.ratio<<"\ncompressor_knee_db="<<r.fit.knee<<"\ncompressor_offset_db="<<r.fit.offset<<"\ncompressor_fit_rmse_db="<<r.fit.error<<'\n';
    for(auto& q:r.points)out<<"dynamic_sample="<<q.ms<<','<<q.segment<<','<<q.input<<','<<q.output<<','<<q.gain<<'\n';
    out<<"dynamic_capture_end=1\n";
}
}

