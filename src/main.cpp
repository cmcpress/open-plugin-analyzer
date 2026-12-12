// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/dsp.hpp"
#include <cmath>
#include <iomanip>
#include <iostream>
int main() {
    constexpr std::size_t n=65536, bin=1365;
    constexpr double rate=48000;
    auto signal=opa::sine(n,bin,0.5);
    for(auto& x:signal) x=std::tanh(3.0*x);
    auto spectrum=opa::fft(signal);
    std::cout<<"OpenPluginAnalyzer 0.1.13 - built-in soft clipping demonstration\n"
             <<"No external plugin loaded.\n"<<std::fixed<<std::setprecision(6)
             <<"Frequency: "<<rate*bin/n<<" Hz\n"
             <<"THD (harmonics 2-10): "<<100*opa::thd(spectrum,bin,10)<<"%\n";
}
