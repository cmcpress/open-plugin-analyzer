// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/dsp.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
void near(double actual,double expected,double tolerance,const char* name) {
    if(!std::isfinite(actual) || std::abs(actual-expected)>tolerance) throw std::runtime_error(name);
}
int main() {
    try {
        constexpr std::size_t n=4096, f=37;
        auto x=opa::sine(n,f,0.5);
        auto s=opa::fft(x);
        near(opa::peak(s,f),0.5,1e-11,"coherent sine amplitude");
        near(s[f].real(),0,1e-8,"sine real component");
        near(s[f].imag(),-1024,1e-8,"sine phase");
        near(opa::thd(s,f,10),0,1e-11,"clean sine THD");
        for(auto& v:x) v=v*v*v;
        s=opa::fft(x);
        near(opa::peak(s,f),0.09375,1e-11,"cubic fundamental");
        near(opa::peak(s,3*f),0.03125,1e-11,"cubic third harmonic");
        near(opa::thd(s,f,10),1.0/3.0,1e-11,"cubic THD");
        std::vector<double> impulse(n); impulse[0]=1;
        s=opa::fft(impulse);
        for(const auto& v:s) near(std::abs(v),1,1e-12,"impulse flat response");
        std::vector<double> dc(n,0.25);
        near(opa::peak(opa::fft(dc),0),0.25,1e-12,"DC scaling");
        for(std::size_t i=0;i<n;++i) dc[i]=(i%2? -0.25:0.25);
        near(opa::peak(opa::fft(dc),n/2),0.25,1e-12,"Nyquist scaling");
        bool rejected=false; try {opa::fft(std::vector<double>(3));} catch(const std::invalid_argument&) {rejected=true;}
        if(!rejected) throw std::runtime_error("non-power-of-two rejection");
        std::cout<<"All DSP checks passed\n";
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
