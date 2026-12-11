// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/dsp.hpp"
#include <bit>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>
namespace opa {
Spectrum fft(std::span<const double> signal) {
    const auto n = signal.size();
    if (!std::has_single_bit(n) || n < 2) throw std::invalid_argument("FFT length must be a power of two >= 2");
    Spectrum a(signal.begin(), signal.end());
    for (std::size_t i=1,j=0; i<n; ++i) {
        auto bit=n>>1;
        for (; j&bit; bit>>=1) j^=bit;
        j^=bit;
        if (i<j) std::swap(a[i],a[j]);
    }
    for (std::size_t len=2;; len*=2) {
        const auto wstep=std::polar(1.0,-2.0*std::numbers::pi/static_cast<double>(len));
        for (std::size_t i=0;i<n;i+=len) {
            std::complex<double> w=1.0;
            for (std::size_t j=0;j<len/2;++j) {
                const auto u=a[i+j], v=a[i+j+len/2]*w;
                a[i+j]=u+v; a[i+j+len/2]=u-v; w*=wstep;
            }
        }
        if (len==n) break;
    }
    return a;
}
std::vector<double> sine(std::size_t n,std::size_t bin,double amplitude) {
    if(n<3 || bin==0 || bin>=n/2+(n%2) || !std::isfinite(amplitude) || amplitude<0) throw std::invalid_argument("Invalid sine settings");
    std::vector<double> y(n);
    for(std::size_t i=0;i<n;++i) y[i]=amplitude*std::sin(2.0*std::numbers::pi*static_cast<double>(bin)*static_cast<double>(i)/static_cast<double>(n));
    return y;
}
double peak(const Spectrum& s,std::size_t bin) {
    if(s.size()<2 || bin>s.size()/2) throw std::invalid_argument("Invalid spectrum bin");
    const bool edge=bin==0 || (s.size()%2==0 && bin==s.size()/2);
    return std::abs(s[bin])*(edge?1.0:2.0)/static_cast<double>(s.size());
}
double thd(const Spectrum& s,std::size_t f,std::size_t h) {
    if(s.size()<4 || f==0 || f>(s.size()-1)/2 || h<2) throw std::invalid_argument("Invalid THD settings");
    const auto fundamental=peak(s,f);
    if(!std::isfinite(fundamental) || fundamental<=1e-15) throw std::domain_error("No measurable fundamental");
    if (f>(s.size()-1)/4) throw std::invalid_argument("No harmonics below Nyquist");
    double sum=0;
    for(std::size_t k=2;k<=h && k<=(s.size()-1)/2/f;++k) {auto a=peak(s,k*f);sum+=a*a;}
    return std::sqrt(sum)/fundamental;
}
}
