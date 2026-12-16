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
    int channel=0;bool ramp=false,baseSettled=false,heldSettled=false,recoveredSettled=false;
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
    // Compare adjacent 100 ms endpoint averages (or half the segment for short
    // legacy requests). A crossing relative to an unsettled target is not a
    // valid time constant. The raw envelope is still retained.
    auto stable=[&](std::size_t end,std::size_t count){
        auto nTail=std::min(count/2,cycles(.1));if(!nTail)return false;
        double x=0,y=0;for(auto i=end-nTail;i<end;++i){x+=r.points[i].gain;y+=r.points[i-nTail].gain;}
        return std::abs(x-y)/nTail<=.1;
    };
    r.baseSettled=stable(a,a);r.heldSettled=stable(a+b,b);r.recoveredSettled=stable(total,c);
    if(ramp)r.fit=fitCompressor(r.points,low,high);
    else{
        auto crossing=[&](std::size_t first,std::size_t end,double initial,double target){
            auto delta=target-initial;if(std::abs(delta)<.5)return -1.;
            auto goal=initial+.6321205588*delta,prev=initial;
            for(auto i=first;i<end;++i){auto v=r.points[i].gain;if((delta>0&&v>=goal)||(delta<0&&v<=goal)){auto fraction=v==prev?0.:std::clamp((goal-prev)/(v-prev),0.,1.);return std::max(0.,1000*(i-first-.5+fraction)/r.hz);}prev=v;}
            return -1.;
        };
        if(r.baseSettled&&r.heldSettled)r.attack=crossing(a,a+b,r.base,r.held);// A release constant needs a measurable gain change during the high step.
        if(r.baseSettled&&r.heldSettled&&r.recoveredSettled&&std::abs(r.recovered-r.base)<=.15&&std::abs(r.held-r.base)>=.5)r.release=crossing(a+b,total,r.held,r.recovered);
    }
    return r;
}
// Separate quasi-static transfer measurement from the transient ramp. Use
// coherent fundamental magnitude at a constant tone level, full processing
// blocks and bounded, explicitly checked settling in both sweep directions.
struct StaticCompressionPoint {
    int direction; double input,output,gain,dwell,drift; bool settled;
};
struct StaticCompression {
    double hz=0,windowSeconds=0,rate=0; std::size_t latency=0;
    bool allSettled=false; CompressorFit fit;
    std::vector<StaticCompressionPoint> points;
};
inline StaticCompression measureStaticCompression(Processor& p,ProcessSpec s,double hz){
    if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>384000||!s.blockSize||s.blockSize>65536||
       !std::isfinite(hz)||hz<20||hz>s.sampleRate/8)throw std::invalid_argument("Invalid static compression settings");
    StaticCompression r; r.rate=s.sampleRate;
    auto period=static_cast<std::size_t>(std::llround(s.sampleRate/hz));r.hz=s.sampleRate/period;
    auto frames=static_cast<std::size_t>(std::ceil(std::max(.1*s.sampleRate,double(period))/s.blockSize))*s.blockSize;
    auto observed=(frames/period)*period;
    r.windowSeconds=frames/s.sampleRate;
    // At least 0.5 seconds, up to approximately 3 seconds after reported latency.
    // Large blocks can make the actual bounded dwell longer; record it explicitly.
    auto minWindows=std::max<std::size_t>(3,static_cast<std::size_t>(std::ceil(.5/r.windowSeconds)));
    auto maxWindows=std::max(minWindows,static_cast<std::size_t>(std::ceil(3./r.windowSeconds)));
    p.prepare(s);p.reset();r.latency=p.latency();
    if(r.latency>s.sampleRate*10)throw std::runtime_error("Excessive static compression latency");
    auto latencyWindows=(r.latency+frames-1)/frames;
    std::vector<double> block(s.blockSize),sn(period),cs(period);
    for(std::size_t j=0;j<period;++j){auto a=2*std::numbers::pi*j/period;sn[j]=std::sin(a);cs[j]=std::cos(a);}
    std::size_t phase=0; r.allSettled=true;
    std::vector<DynamicSample> fitPoints;
    for(int direction=1;direction<=2;++direction){
        for(int i=0;i<=60;++i){
            double input=direction==1?-60.+i:-double(i),peak=std::pow(10.,input/20.);
            std::array<double,3> recent{};double gain=0,drift=0;bool settled=false;
            std::size_t elapsed=0;
            for(std::size_t w=0;w<latencyWindows+maxWindows;++w){
                double re=0,im=0;
                for(std::size_t offset=0;offset<frames;offset+=s.blockSize){
                    auto start=phase;
                    for(std::size_t j=0;j<s.blockSize;++j){block[j]=peak*sn[phase];phase=(phase+1)%period;}
                    p.process(block);
                    for(std::size_t j=0;j<s.blockSize;++j){
                        if(!std::isfinite(block[j]))throw std::runtime_error("Non-finite static compression output");
                        if(offset+j<observed){auto k=(start+j)%period;re+=block[j]*cs[k];im+=block[j]*sn[k];}
                    }
                }
                ++elapsed;
                gain=20*std::log10(std::max(1e-15,2*std::hypot(re,im)/observed)/peak);
                if(w<latencyWindows)continue;
                auto k=w-latencyWindows;recent[k%3]=gain;
                if(k>=2){
                    auto bounds=std::minmax_element(recent.begin(),recent.end());drift=*bounds.second-*bounds.first;
                    if(k+1>=minWindows&&drift<=.02){settled=true;break;}
                }
            }
            if(p.latency()!=r.latency)throw std::runtime_error("Latency changed during static compression measurement");
            gain=(recent[0]+recent[1]+recent[2])/3.;
            r.points.push_back({direction,input,input+gain,gain,elapsed*r.windowSeconds,drift,settled});
            fitPoints.push_back({0,input,input+gain,gain,direction});r.allSettled=r.allSettled&&settled;
        }
    }
    r.fit=fitCompressor(fitPoints,-60,0);
    // A small branch discrepancy is not a proof of equilibrium. Require the
    // stricter static agreement criterion and every plateau to settle.
    r.fit.valid=r.fit.valid&&r.allSettled&&r.fit.branchDifference<=.15&&r.fit.error<=.25;
    return r;
}
// A measured local transfer ratio, independent of the global compressor fit.
// Each row covers an actual adjacent input-level interval, not an extrapolated
// or fitted derivative. The midpoint labels the interval, not a sampled tone.
inline constexpr double effectiveRatioMinSlope=.02;
inline constexpr double effectiveRatioBranchTolerance=.15; // dB at either endpoint
inline constexpr double effectiveRatioSlopeTolerance=.10; // dB/dB
inline constexpr double effectiveRatioOutputFloor=-299.; // numerical magnitude floor guard
enum class EffectiveRatioStatus {
    valid=0, unsettled=1, outputFloor=2, branchLevelMismatch=3,
    branchSlopeMismatch=4, nearFlat=5, nonMonotonic=6
};
struct EffectiveCompressionPoint{
    double low,high,mid,upSlope,downSlope,meanSlope,branchLevelDifference,branchSlopeDifference,ratio;
    bool slopeValid,ratioValid;
    EffectiveRatioStatus status;
};
inline std::vector<EffectiveCompressionPoint> effectiveCompressionCurve(const StaticCompression& r){
    std::vector<StaticCompressionPoint> up,down;
    for(const auto& q:r.points){
        if(!std::isfinite(q.input)||!std::isfinite(q.output)||(q.direction!=1&&q.direction!=2))
            throw std::runtime_error("Invalid static compression point");
        (q.direction==1?up:down).push_back(q);
    }
    auto order=[](const auto& a,const auto& b){return a.input<b.input;};
    std::sort(up.begin(),up.end(),order);std::sort(down.begin(),down.end(),order);
    if(up.size()!=down.size()||up.size()<2)throw std::runtime_error("Unpaired static compression branches");
    for(std::size_t i=0;i<up.size();++i)
        if(up[i].input!=down[i].input||(i&&up[i].input<=up[i-1].input))
            throw std::runtime_error("Mismatched static compression grid");
    std::vector<EffectiveCompressionPoint> points;points.reserve(up.size()-1);
    for(std::size_t i=1;i<up.size();++i){
        const auto& a=up[i-1];const auto& b=up[i];const auto& c=down[i-1];const auto& d=down[i];
        const auto dx=b.input-a.input, sa=(b.output-a.output)/dx, sb=(d.output-c.output)/dx, mean=(sa+sb)*.5;
        const auto levelDifference=std::max(std::abs(a.output-c.output),std::abs(b.output-d.output));
        const auto slopeDifference=std::abs(sa-sb);
        EffectiveRatioStatus status=EffectiveRatioStatus::valid;
        if(!(a.settled&&b.settled&&c.settled&&d.settled))status=EffectiveRatioStatus::unsettled;
        else if(std::min({a.output,b.output,c.output,d.output})<=effectiveRatioOutputFloor)status=EffectiveRatioStatus::outputFloor;
        else if(levelDifference>effectiveRatioBranchTolerance)status=EffectiveRatioStatus::branchLevelMismatch;
        else if(slopeDifference>effectiveRatioSlopeTolerance)status=EffectiveRatioStatus::branchSlopeMismatch;
        // A finite reciprocal is not justified near zero, even when the
        // two branches agree. Preserve measured slope instead of inf/NaN.
        else if(std::min(sa,sb)<-effectiveRatioMinSlope)status=EffectiveRatioStatus::nonMonotonic;
        else if(std::min(sa,sb)<=effectiveRatioMinSlope)status=EffectiveRatioStatus::nearFlat;
        const bool slopeValid=status==EffectiveRatioStatus::valid||status==EffectiveRatioStatus::nearFlat||status==EffectiveRatioStatus::nonMonotonic;
        const bool ratioValid=status==EffectiveRatioStatus::valid;
        points.push_back({a.input,b.input,(a.input+b.input)*.5,sa,sb,mean,levelDifference,slopeDifference,
                          ratioValid?1./mean:0.,slopeValid,ratioValid,status});
    }
    return points;
}
// Complement the raw 1 dB secants with a documented five-point local
// least-squares window (truncated to three/four points at the grid edges).
// RMSE describes curvature/residual, not a statistical confidence interval.
struct EffectiveCompressionRegression {
    double input,low,high,upSlope,downSlope,meanSlope,upRmse,downRmse,branchLevelDifference,branchSlopeDifference,ratio;
    std::size_t count;
    bool slopeValid,ratioValid;
    EffectiveRatioStatus status;
};
inline std::vector<EffectiveCompressionRegression> effectiveCompressionRegression(const StaticCompression& r){
    // Validate matched grids and finite input/output values with the secant routine.
    (void)effectiveCompressionCurve(r);
    std::vector<StaticCompressionPoint> up,down;
    for(const auto& q:r.points)(q.direction==1?up:down).push_back(q);
    auto order=[](const auto& a,const auto& b){return a.input<b.input;};
    std::sort(up.begin(),up.end(),order);std::sort(down.begin(),down.end(),order);
    struct Fit{double slope,rmse;};
    auto fit=[](const auto& branch,std::size_t first,std::size_t end){
        double x=0,y=0;const auto n=end-first;
        for(auto j=first;j<end;++j){x+=branch[j].input;y+=branch[j].output;}x/=n;y/=n;
        double xx=0,xy=0;
        for(auto j=first;j<end;++j){auto dx=branch[j].input-x;xx+=dx*dx;xy+=dx*(branch[j].output-y);}
        auto slope=xy/xx;double residual=0;
        for(auto j=first;j<end;++j){auto e=branch[j].output-y-slope*(branch[j].input-x);residual+=e*e;}
        return Fit{slope,std::sqrt(residual/n)};
    };
    std::vector<EffectiveCompressionRegression> result;result.reserve(up.size());
    for(std::size_t i=0;i<up.size();++i){
        const auto first=i>2?i-2:0,end=std::min(up.size(),i+3);
        auto a=fit(up,first,end),b=fit(down,first,end);auto mean=(a.slope+b.slope)*.5;
        double levelDifference=0;bool settled=true,floor=false;
        for(auto j=first;j<end;++j){
            settled=settled&&up[j].settled&&down[j].settled;
            floor=floor||std::min(up[j].output,down[j].output)<=effectiveRatioOutputFloor;
            levelDifference=std::max(levelDifference,std::abs(up[j].output-down[j].output));
        }
        auto diff=std::abs(a.slope-b.slope);auto status=EffectiveRatioStatus::valid;
        if(!settled)status=EffectiveRatioStatus::unsettled;
        else if(floor)status=EffectiveRatioStatus::outputFloor;
        else if(levelDifference>effectiveRatioBranchTolerance)status=EffectiveRatioStatus::branchLevelMismatch;
        else if(diff>effectiveRatioSlopeTolerance)status=EffectiveRatioStatus::branchSlopeMismatch;
        else if(std::min(a.slope,b.slope)<-effectiveRatioMinSlope)status=EffectiveRatioStatus::nonMonotonic;
        else if(std::min(a.slope,b.slope)<=effectiveRatioMinSlope)status=EffectiveRatioStatus::nearFlat;
        const bool slopeValid=status==EffectiveRatioStatus::valid||status==EffectiveRatioStatus::nearFlat||status==EffectiveRatioStatus::nonMonotonic;
        const bool ratioValid=status==EffectiveRatioStatus::valid;
        result.push_back({up[i].input,up[first].input,up[end-1].input,a.slope,b.slope,mean,a.rmse,b.rmse,
                          levelDifference,diff,ratioValid?1./mean:0.,end-first,slopeValid,ratioValid,status});
    }
    return result;
}
inline void emitEffectiveCompression(const StaticCompression& r,std::ostream& out){
    const auto points=effectiveCompressionCurve(r);
    const auto regressions=effectiveCompressionRegression(r);
    out<<"effective_compression_version=1\neffective_compression_method=reciprocal_mean_bidirectional_adjacent_plateau_slope\n"
       <<"effective_compression_min_positive_slope_db_per_db="<<effectiveRatioMinSlope
       <<"\neffective_compression_branch_level_tolerance_db="<<effectiveRatioBranchTolerance
       <<"\neffective_compression_branch_slope_tolerance_db_per_db="<<effectiveRatioSlopeTolerance
       <<"\neffective_compression_output_floor_dbfs="<<effectiveRatioOutputFloor
       <<"\neffective_compression_invalid_ratio_or_zero=0\n"
       <<"effective_compression_status_0=valid\neffective_compression_status_1=unsettled_endpoint\n"
       <<"effective_compression_status_2=output_at_numerical_floor\neffective_compression_status_3=branch_endpoint_mismatch\n"
       <<"effective_compression_status_4=branch_slope_mismatch\neffective_compression_status_5=near_flat_or_limiting\n"
       <<"effective_compression_status_6=nonmonotonic\n";
    std::size_t valid=0;
    for(const auto& q:points){
        valid+=q.ratioValid;
        out<<"effective_compression_ratio="<<q.mid<<','<<q.low<<','<<q.high<<','<<q.upSlope<<','<<q.downSlope<<','<<q.meanSlope
           <<','<<q.branchLevelDifference<<','<<q.branchSlopeDifference<<','<<q.ratio<<','<<q.slopeValid<<','<<q.ratioValid<<','<<static_cast<int>(q.status)<<'\n';
    }
    out<<"effective_compression_interval_count="<<points.size()<<"\neffective_compression_valid_count="<<valid<<'\n';
    valid=0;
    for(const auto& q:regressions){
        valid+=q.ratioValid;
        out<<"effective_compression_regression="<<q.input<<','<<q.low<<','<<q.high<<','<<q.count<<','<<q.upSlope<<','<<q.downSlope<<','<<q.meanSlope
           <<','<<q.upRmse<<','<<q.downRmse<<','<<q.branchLevelDifference<<','<<q.branchSlopeDifference<<','<<q.ratio<<','<<q.slopeValid<<','<<q.ratioValid<<','<<static_cast<int>(q.status)<<'\n';
    }
    out<<"effective_compression_regression_count="<<regressions.size()<<"\neffective_compression_regression_valid_count="<<valid<<"\neffective_compression_end=1\n";
}
inline void emitStaticCompression(const StaticCompression& r,std::ostream& out){
    out<<std::scientific<<std::setprecision(12)
       <<"static_compressor_version=1\nstatic_compressor_method=bounded_bidirectional_stepped_sine\n"
       <<"static_compressor_frequency_hz="<<r.hz<<"\nstatic_compressor_sample_rate="<<r.rate
       <<"\nstatic_compressor_latency_samples="<<r.latency<<"\nstatic_compressor_window_seconds="<<r.windowSeconds
       <<"\nstatic_compressor_settling_tolerance_db=0.02\nstatic_compressor_branch_tolerance_db=0.15\nstatic_compressor_fit_rmse_limit_db=0.25\n"
       <<"static_compressor_all_settled="<<(r.allSettled?1:0)
       <<"\nstatic_compressor_fit_valid="<<(r.fit.valid?1:0)
       <<"\nstatic_compressor_branch_difference_db="<<r.fit.branchDifference<<'\n';
    if(r.fit.valid)out<<"static_compressor_threshold_dbfs="<<r.fit.threshold
       <<"\nstatic_compressor_ratio="<<r.fit.ratio<<"\nstatic_compressor_knee_db="<<r.fit.knee
       <<"\nstatic_compressor_offset_db="<<r.fit.offset<<"\nstatic_compressor_fit_rmse_db="<<r.fit.error<<'\n';
    for(auto& q:r.points)out<<"static_compressor_point="<<q.direction<<','<<q.input<<','<<q.output<<','<<q.gain<<','<<q.dwell<<','<<q.drift<<','<<(q.settled?1:0)<<'\n';
    emitEffectiveCompression(r,out);
    out<<"static_compressor_end=1\n";
}
inline void emitDynamicCapture(const DynamicCapture& r,std::ostream& out){
    out<<std::scientific<<std::setprecision(12)<<"dynamic_capture_version=1\nsample_rate="<<r.rate<<"\nfrequency_hz="<<r.hz<<"\nlatency_samples="<<r.latency<<"\ndynamic_ramp="<<r.ramp<<"\ndynamic_channel="<<r.channel<<"\ndynamic_low="<<r.low<<"\ndynamic_high="<<r.high<<"\ndynamic_settle_s="<<r.settle<<"\ndynamic_up_s="<<r.up<<"\ndynamic_down_s="<<r.down<<"\ndynamic_count="<<r.points.size()<<"\nattack_ms="<<r.attack<<"\nrelease_ms="<<r.release<<"\nbaseline_gain_db="<<r.base<<"\nhigh_gain_db="<<r.held<<"\nrecovered_gain_db="<<r.recovered<<"\ncompressor_fit_valid="<<r.fit.valid<<"\n";
    if(!r.ramp)out<<"dynamic_baseline_settled="<<r.baseSettled<<"\ndynamic_high_settled="<<r.heldSettled<<"\ndynamic_recovered_settled="<<r.recoveredSettled<<'\n';
    if(r.ramp)out<<"compressor_branch_difference_db="<<r.fit.branchDifference<<'\n';
    if(r.fit.valid)out<<"compressor_threshold_dbfs="<<r.fit.threshold<<"\ncompressor_ratio="<<r.fit.ratio<<"\ncompressor_knee_db="<<r.fit.knee<<"\ncompressor_offset_db="<<r.fit.offset<<"\ncompressor_fit_rmse_db="<<r.fit.error<<'\n';
    for(auto& q:r.points)out<<"dynamic_sample="<<q.ms<<','<<q.segment<<','<<q.input<<','<<q.output<<','<<q.gain<<'\n';
    out<<"dynamic_capture_end=1\n";
}
}

