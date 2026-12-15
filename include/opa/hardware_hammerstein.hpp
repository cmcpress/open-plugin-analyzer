// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/dsp.hpp"
#include "opa/measurement_runner.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <numbers>
#include <ostream>

namespace opa {
// Periodic, amplitude-scaled broadband identification of a parallel
// Hammerstein model. u = digital input / selected peak, y = sum(h_k * u^k).
// Two independent training waveforms; a third is reserved for prediction.
// Converter filtering/nonlinearity remains part of the observed system.
inline constexpr std::size_t hardwareHammersteinPoints=17;
inline std::vector<double> hammersteinSequence(std::size_t n,std::uint32_t seed){
    std::vector<double> x(n);double mx=0;
    for(auto& v:x){
        seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
        v=2.*static_cast<double>(seed)/4294967295.-1.;mx=std::max(mx,std::abs(v));
    }
    for(auto& v:x)v/=mx;
    return x;
}
inline void emitHardwareHammerstein(Processor& p,ProcessSpec s,double peak,std::size_t n,
                                   std::ostream& out,const MeasurementRunner& runner){
    if(!std::isfinite(peak)||peak<=0||peak>std::pow(10.,-12./20)+1e-12||
       !std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>192000||
       !s.blockSize||s.blockSize>65536||!std::has_single_bit(n)||n<1024||n>65536)
        throw std::invalid_argument("Hardware Hammerstein requires safe peak and FFT 1024-65536");
    constexpr int settlePeriods=2, averages=3;
    const auto bins=n/2+1;
    // Chebyshev-Lobatto amplitude nodes reduce interpolation conditioning
    // problems versus equally spaced nodes. Fit the constant term too.
    std::array<double,8> nodes{};
    std::array<std::array<double,16>,8> a{};
    for(int i=0;i<8;++i){
        nodes[i]=std::cos(std::numbers::pi*static_cast<double>(i)/7.);
        double v=1;
        for(int k=0;k<8;++k){a[i][k]=v;v*=nodes[i];}
        a[i][8+i]=1;
    }
    for(int k=0;k<8;++k){
        int pivot=k;
        for(int i=k+1;i<8;++i)if(std::abs(a[i][k])>std::abs(a[pivot][k]))pivot=i;
        if(std::abs(a[pivot][k])<1e-12)throw std::runtime_error("Singular amplitude fit");
        std::swap(a[k],a[pivot]);auto d=a[k][k];for(auto& v:a[k])v/=d;
        for(int i=0;i<8;++i)if(i!=k){auto f=a[i][k];for(int j=0;j<16;++j)a[i][j]-=f*a[k][j];}
    }
    double worstRepeat=0;
    auto capture=[&](const std::vector<double>& x,double amplitude){
        std::vector<double> mean(n),first(n);
        double difference=0,power=0;
        runner([&](Processor& point){
            // The planner calls this once, then the replay calls it again.
            std::fill(mean.begin(),mean.end(),0.);difference=power=0;
            point.prepare(s);point.reset();
            if(point.latency()!=0)throw std::runtime_error("Hardware replay must be delay aligned");
            std::vector<double> block(std::min(n,s.blockSize));
            for(int period=0;period<settlePeriods+averages;++period){
                for(std::size_t off=0;off<n;){
                    auto count=std::min(block.size(),n-off);
                    for(std::size_t j=0;j<count;++j)block[j]=peak*amplitude*x[off+j];
                    point.process(std::span<double>(block.data(),count));
                    for(std::size_t j=0;j<count;++j){
                        auto v=block[j];if(!std::isfinite(v))throw std::runtime_error("Nonfinite hardware Hammerstein return");
                        if(period>=settlePeriods){
                            auto i=off+j;mean[i]+=v/averages;power+=v*v;
                            if(period==settlePeriods)first[i]=v;
                            else{auto d=v-first[i];difference+=d*d;}
                        }
                    }
                    off+=count;
                }
            }
        });
        if(power>1e-30)worstRepeat=std::max(worstRepeat,std::sqrt(difference*averages/((averages-1)*power)));
        return fft(mean);
    };
    std::array<Spectrum,7> numerator;
    std::array<std::vector<double>,7> denominator;
    for(int k=0;k<7;++k){numerator[k].resize(bins);denominator[k].resize(bins);}
    std::complex<double> baseline{};
    for(std::uint32_t seed:{0x31415926u,0x27182818u}){
        auto x=hammersteinSequence(n,seed);
        std::array<Spectrum,8> observed;
        for(int i=0;i<8;++i)observed[i]=capture(x,nodes[i]);
        for(int i=0;i<8;++i)baseline+=a[0][8+i]*observed[i][0]/2.;
        auto powers=x;
        for(int k=1;k<=7;++k){
            auto excitation=fft(powers);
            for(std::size_t b=0;b<bins;++b){
                std::complex<double> fitted{};
                for(int i=0;i<8;++i)fitted+=a[k][8+i]*observed[i][b];
                numerator[k-1][b]+=std::conj(excitation[b])*fitted;
                denominator[k-1][b]+=std::norm(excitation[b]);
            }
            for(std::size_t i=0;i<n;++i)powers[i]*=x[i];
        }
    }
    // Two-waveform least squares with a small per-order ridge floor.
    // Exclude DC from the reference excitation maximum (even powers have DC).
    std::array<double,7> support{};
    for(int k=0;k<7;++k){
        auto maxPower=*std::max_element(denominator[k].begin()+1,denominator[k].end());
        if(!(maxPower>0)||!std::isfinite(maxPower))throw std::runtime_error("Invalid identification excitation");
        support[k]=*std::min_element(denominator[k].begin()+1,denominator[k].end())/maxPower;
        for(std::size_t b=0;b<bins;++b)numerator[k][b]/=denominator[k][b]+maxPower*1e-10;
    }
    auto hold=hammersteinSequence(n,0x9e3779b9u);
    constexpr double holdLevel=.625;
    auto measured=capture(hold,holdLevel);
    for(auto& v:hold)v*=holdLevel;
    Spectrum predicted(bins);predicted[0]=baseline;
    auto powers=hold;
    for(int k=0;k<7;++k){
        auto excitation=fft(powers);
        for(std::size_t b=0;b<bins;++b)predicted[b]+=numerator[k][b]*excitation[b];
        for(std::size_t i=0;i<n;++i)powers[i]*=hold[i];
    }
    // Parseval-weighted AC prediction error on an independent waveform.
    // Excludes DC; baseline offset is reported separately.
    double error=0,power=0;
    for(std::size_t b=1;b<bins;++b){
        auto weight=b==n/2?1.:2.;
        error+=weight*std::norm(measured[b]-predicted[b]);
        power+=weight*std::norm(measured[b]);
    }
    if(!std::isfinite(error)||!std::isfinite(power)||power<=1e-24*static_cast<double>(n)*n)
        throw std::runtime_error("No measurable AC return for Hammerstein validation");
    out<<std::scientific<<std::setprecision(12)
       <<"hammerstein_version=1\nlatency_samples=0\nsample_rate="<<s.sampleRate
       <<"\nhardware_hammerstein=1\nhammerstein_fft_size="<<n
       <<"\nhammerstein_input_peak="<<peak<<"\nhammerstein_training_waveforms=2"
       <<"\nhammerstein_settle_periods="<<settlePeriods<<"\nhammerstein_average_periods="<<averages
       <<"\nhammerstein_holdout_relative_peak="<<holdLevel
       <<"\nhammerstein_worst_period_residual_ratio="<<worstRepeat
       <<"\nhammerstein_baseline_dc="<<baseline.real()/n
       <<"\nvalidation_residual_ratio="<<std::sqrt(error/power)<<'\n';
    for(int k=0;k<7;++k)out<<"hammerstein_min_excitation_ratio_order_"<<k+1<<'='<<support[k]<<'\n';
    // Legacy graph format: magnitude normalized by selected peak; actual bins.
    auto step=s.sampleRate/n,lo=std::max(step,20.),hi=std::min(20000.,s.sampleRate/2);
    for(int k=0;k<7;++k){
        std::size_t prev=0;
        for(int i=0;i<=400;++i){
            auto b=static_cast<std::size_t>(std::llround(lo*std::pow(hi/lo,i/400.)/step));
            if(b<=prev||b>=bins)continue;prev=b;
            auto h=numerator[k][b];
            out<<"kernel="<<k+1<<','<<b*step<<','<<20*std::log10(std::max(1e-12,std::abs(h)/peak))<<','<<std::arg(h)*180/std::numbers::pi<<'\n';
        }
    }
    // Full complex positive-frequency grid (including DC and Nyquist).
    // h_k multiplies the FFT of u^k; reconstruct negative bins by conjugation.
    for(std::size_t b=0;b<bins;++b){
        out<<"hardware_kernel_bin="<<b<<','<<b*step;
        for(int k=0;k<7;++k)out<<','<<numerator[k][b].real()<<','<<numerator[k][b].imag();
        out<<'\n';
    }
    out<<"hammerstein_end=1\n";
}
}
