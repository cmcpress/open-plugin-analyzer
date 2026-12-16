// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/validation.hpp"
#include "opa/processor.hpp"
#include "opa/stereo.hpp"
#include "opa/null_test.hpp"
#include "opa/measurement_csv.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <iomanip>
#include <limits>
#include <locale>
#include <ostream>
#ifndef OPA_APP_VERSION
#define OPA_APP_VERSION "unversioned"
#endif
namespace opa {
bool ValidationRow::passed()const{
    return error.empty()&&std::isfinite(measured)&&std::isfinite(expected)&&std::isfinite(tolerance)&&tolerance>=0&&std::abs(measured-expected)<=tolerance;
}
namespace {
constexpr double pi=std::numbers::pi;
struct StereoMatrix final:Processor{
    double a,b,c,d;
    StereoMatrix(double aa,double bb,double cc,double dd):a(aa),b(bb),c(cc),d(dd){}
    void prepare(ProcessSpec)override{}
    void reset()override{}
    void process(std::span<double> x)override{for(auto& v:x)v*=a+b;}
    bool supportsStereo()const override{return true;}
    void processStereo(std::span<double> l,std::span<double> r)override{
        for(std::size_t i=0;i<l.size();++i){auto x=l[i],y=r[i];l[i]=a*x+b*y;r[i]=c*x+d*y;}
    }
    std::size_t latency()const override{return 0;}
};
struct Delay final:Processor{
    std::vector<double> ring=std::vector<double>(17);std::size_t pos=0;
    void prepare(ProcessSpec)override{}
    void reset()override{std::fill(ring.begin(),ring.end(),0.);pos=0;}
    void process(std::span<double> b)override{for(auto& x:b){std::swap(x,ring[pos]);pos=(pos+1)%ring.size();}}
    std::size_t latency()const override{return ring.size();}
};
struct Pole final:Processor{
    double z=0;
    void prepare(ProcessSpec)override{}
    void reset()override{z=0;}
    void process(std::span<double> b)override{for(auto& x:b){z=.25*x+.75*z;x=z;}}
    std::size_t latency()const override{return 0;}
};
struct Polynomial final:Processor{
    enum Shape{quadratic,cubic,mixed};Shape shape;
    explicit Polynomial(Shape s):shape(s){}
    void prepare(ProcessSpec)override{}
    void reset()override{}
    void process(std::span<double> b)override{for(auto& x:b){if(shape==quadratic)x=x+x*x;else if(shape==cubic)x=x*x*x;else x=.5*x+.2*x*x+.1*x*x*x;}}
    std::size_t latency()const override{return 0;}
};
// Analytic sine-specific gain law; not a general-purpose compressor.
struct Compressor final:Processor{
    double rate=48000,gain=0,target=0;std::size_t index=0,period=48;
    void prepare(ProcessSpec s)override{rate=s.sampleRate;period=static_cast<std::size_t>(std::llround(rate/1000));}
    void reset()override{gain=target=0;index=0;}
    void process(std::span<double> b)override{
        for(auto& x:b){
            auto sine=std::sin(2*pi*(index%period)/period);
            if(std::abs(sine)>1e-6)target=-.75*std::max(0.,20*std::log10(std::max(1e-12,std::abs(x/sine)))+18);
            auto tau=target<gain?.020:.080;gain=target+(gain-target)*std::exp(-1/(rate*tau));x*=std::pow(10.,gain/20);++index;
        }
    }
    std::size_t latency()const override{return 0;}
};
double db(double a){return 20*std::log10(a);}
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
}
std::vector<ValidationRow> runValidationLab(){
    std::vector<ValidationRow> rows;
    for(double rate:{44100.,48000.,96000.})for(unsigned block:{127u,512u}){
        ProcessSpec s{rate,block};constexpr std::size_t n=4096;
        auto check=[&](std::string name,std::string unit,double expected,double measured,double tolerance){
            rows.push_back({std::move(name),std::move(unit),rate,block,expected,measured,tolerance,{}});
        };
        auto group=[&](const char* name,auto work){
            try{work();}catch(const std::exception& e){rows.push_back({name,"",rate,block,0,0,0,e.what()});}
        };
        group("Stereo matrix",[&]{
            auto matrix=[&](const char* name,StereoMatrix p,std::array<double,8> expected){
                auto result=measureStereoResponse(p,s,.5,n);
                for(unsigned path=0;path<8;++path){
                    require(result.paths[path].size()==n/2+1,"Incomplete stereo response");
                    double error=0;
                    for(auto z:result.paths[path])error=std::max(error,std::abs(z-expected[path]));
                    check(std::string(name)+" path "+std::to_string(path)+" max complex error","ratio",0,error,1e-9);
                }
            };
            matrix("Stereo unity",{1,0,0,1},{1,0,0,1,1,0,0,1});
            matrix("Stereo swap",{0,1,1,0},{0,1,1,0,1,0,0,-1});
            matrix("Stereo asymmetric crossfeed",{1,.01,.02,.5},{1,.01,.02,.5,.765,.255,.245,.735});
            matrix("Stereo mono sum",{.5,.5,.5,.5},{.5,.5,.5,.5,1,0,0,0});
            matrix("Stereo side x2",{1.5,-.5,-.5,1.5},{1.5,-.5,-.5,1.5,1,0,0,2});
        });
        group("Gain and THD",[&]{
            ReferenceGain g(.5);auto a=measureHarmonics(g,s,1000,.5,n);
            check("Half gain","dB",db(.5),a.tone.gainDb,.001);
            check("Linear THD","ratio",0,a.tone.thdRatio,1e-9);
            check("Linear THD+N","ratio",0,a.thdnRatio,1e-9);
        });
        auto poleCheck=[&](const char* method,const ResponseResult& r){
            require(r.points.size()>100,"Insufficient response points");
            double mag=0,phase=0;
            for(auto& q:r.points){
                auto w=2*pi*q.hz/rate;
                auto expected=db(.25/std::hypot(1-.75*std::cos(w),.75*std::sin(w)));
                auto angle=-std::atan2(.75*std::sin(w),1-.75*std::cos(w))*180/pi;
                require(std::isfinite(q.db)&&std::isfinite(q.phaseDegrees),"Nonfinite response");
                mag=std::max(mag,std::abs(q.db-expected));
                phase=std::max(phase,std::abs(std::remainder(q.phaseDegrees-angle,360.)));
            }
            check(std::string(method)+" pole max magnitude error","dB",0,mag,.01);
            check(std::string(method)+" pole max phase error","deg",0,phase,.1);
        };
        group("Impulse pole",[&]{Pole p;poleCheck("Impulse",measureResponse(p,s,.5,n));});
        group("Broadband pole",[&]{Pole p;poleCheck("Broadband",measureBroadbandResponse(p,s,.5));});
        group("Delay and polarity",[&]{
            Delay p;auto a=measureResponse(p,s,.5,n);require(a.points.size()>100,"Insufficient delay points");
            double phase=0,mag=0;
            for(auto& q:a.points){
                require(std::isfinite(q.db)&&std::isfinite(q.unwrappedDegrees),"Nonfinite delay response");
                mag=std::max(mag,std::abs(q.db));phase=std::max(phase,std::abs(q.unwrappedDegrees+360*17*q.hz/rate));
            }
            check("Reported delay","samples",17,static_cast<double>(a.latencySamples),0);
            check("Delay max magnitude error","dB",0,mag,.01);
            check("Delay max phase error","deg",0,phase,.1);
            ReferenceGain invert(-1);auto b=measureResponse(invert,s,.5,n);require(b.points.size()>100,"Insufficient polarity points");
            double err=0;for(auto& q:b.points){require(std::isfinite(q.phaseDegrees),"Nonfinite polarity phase");err=std::max(err,std::abs(std::remainder(q.phaseDegrees-180.,360.)));}
            check("Polarity max phase error","deg",0,err,.1);
        });
        group("Cubic harmonic and alias",[&]{
            Polynomial c(Polynomial::cubic);auto a=measureHarmonics(c,s,rate*73/n,.5,n);
            check("Cubic THD","ratio",1./3,a.tone.thdRatio,1e-8);
            check("Cubic THD+N","ratio",1./3,a.thdnRatio,1e-8);
            auto fold=measureAliasing(c,s,rate*853/n,.5,n);
            check("Cubic folded energy ratio","ratio",1./3,fold.candidateRatio,1e-8);
            auto it=std::find_if(fold.candidates.begin(),fold.candidates.end(),[](auto& p){return p.order==3;});
            require(it!=fold.candidates.end(),"Third order fold absent");
            check("Third order fold frequency","Hz",rate*(1-3.*853/n),it->foldedHz,1e-6);
        });
        group("Two tone IMD",[&]{
            const auto f1=rate*73/n,f2=rate*431/n;
            Polynomial q(Polynomial::quadratic);auto a=measureImd(q,s,f1,f2,1,.4,n,false);
            check("Quadratic IMD order 2","ratio",.2,a.ratio2,1e-8);
            check("Quadratic IMD order 3","ratio",0,a.ratio3,1e-9);
            Polynomial c(Polynomial::cubic);auto b=measureImd(c,s,f1,f2,1,.4,n,false);
            auto it=std::find_if(b.products.begin(),b.products.end(),[](auto& p){return p.m==2&&p.n==-1;});
            require(it!=b.products.end(),"Expected cubic mixed product absent");
            check("Cubic 2f1-f2 product","dBFS",db(.006),it->dbfs,.1);
            ReferenceGain g(.5);auto clean=measureImd(g,s,f1,f2,1,.4,n,false);
            check("Linear IMD total","ratio",0,clean.total,1e-9);
        });
        group("Null and chain",[&]{
            auto input=makeNullSignal(s,.5,1000,NullSignal::white,.25);
            ReferenceGain g(.5),other(.25),unity(1);Delay delay;
            auto a=captureNull(g,s,input),same=captureNull(g,s,input),b=captureNull(other,s,input);
            auto equal=compareNull(input,a,same);auto diff=compareNull(input,a,b);
            check("Identical raw null RMS","amplitude",0,equal.raw.residualRms,0);
            check("Half gain null residual","dB",db(.5),diff.raw.relativeDb,.001);
            check("Null gain fit","ratio",2,diff.gainFactor,1e-9);
            auto aligned=compareNull(input,captureNull(unity,s,input),captureNull(delay,s,input));
            check("Delay aligned null RMS","amplitude",0,aligned.aligned.residualRms,0);
            SerialChain chain;chain.add(std::make_unique<ReferenceGain>(.5));chain.add(std::make_unique<ReferenceGain>(.5));chain.add(std::make_unique<ReferenceGain>(.1),true);
            check("Serial gain and bypass","dB",db(.25),measureTone(chain,s,1000,.5,n).gainDb,.001);
        });
        if(rate==48000&&block==512){
            group("Stepped sine pole",[&]{Pole p;poleCheck("Stepped sine",measureSteadyResponse(p,s,.1));});
            group("Dynamics",[&]{
                Compressor c;auto a=measureDynamics(c,s,1000,-36,-6,.5,.5,1);
                require(a.curve.size()==31,"Missing static curve");
                check("4:1 compressor output at 0 dBFS","dBFS",-13.5,a.curve.back().outputDb,.01);
                check("Compressor high gain","dB",-9,a.highGainDb,.01);
                check("Attack 63.2 percent","ms",20,a.attackMs,2);
                check("Release 63.2 percent","ms",80,a.releaseMs,3);
            });
            group("Hammerstein",[&]{
                Polynomial p(Polynomial::mixed);auto a=measureHammerstein(p,s,.5,n);
                check("Hammerstein holdout residual","ratio",0,a.validationResidualRatio,1e-9);
                double err=0;unsigned mask=0;
                for(auto& k:a.points)if(k.order>=1&&k.order<=3){
                    require(std::isfinite(k.db),"Nonfinite kernel");mask|=1u<<k.order;
                    err=std::max(err,std::abs(k.db-db(k.order==1?.5:k.order==2?.1:.025)));
                }
                require(mask==14,"Missing polynomial kernels");
                check("Hammerstein kernel max error","dB",0,err,.01);
            });
        }
    }
    return rows;
}
void writeValidationReport(std::ostream& out,const std::vector<ValidationRow>& rows){
    out.imbue(std::locale::classic());out<<std::scientific<<std::setprecision(15);
    out<<"validation_version=1\nvalidation_total="<<rows.size()<<"\nvalidation_passed="<<std::count_if(rows.begin(),rows.end(),[](auto& r){return r.passed();})<<"\n";
    out<<"validation_header=version,test,sample_rate_hz,block_samples,unit,expected,measured,absolute_error,tolerance,result,diagnostic\n";
    for(auto& r:rows){
        out<<"validation_row=" OPA_APP_VERSION ","<<csvCell(r.test)<<','<<r.rate<<','<<r.block<<','<<csvCell(r.unit)<<',';
        if(r.error.empty()&&std::isfinite(r.measured))out<<r.expected<<','<<r.measured<<','<<std::abs(r.measured-r.expected)<<','<<r.tolerance;
        else out<<",,,";
        auto error=r.error;std::replace(error.begin(),error.end(),'\n',' ');std::replace(error.begin(),error.end(),'\r',' ');
        out<<','<<(r.passed()?"PASS":r.error.empty()?"FAIL":"ERROR")<<','<<csvCell(error)<<'\n';
    }
    out<<"validation_end=1\n";
}
}

