// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/dsp.hpp"
#include "opa/validation.hpp"
#include <algorithm>
#include <string_view>
#include <cmath>
#include <iomanip>
#include <iostream>
int main(int argc,char** argv) {
    if(argc==2&&std::string_view(argv[1])=="--version"){std::cout<<"OpenPluginAnalyzer " OPA_APP_VERSION "\n";return 0;}
    if(argc==2&&std::string_view(argv[1])=="--validate"){
        auto rows=opa::runValidationLab();
        opa::writeValidationReport(std::cout,rows);
        return rows.size()==392&&std::all_of(rows.begin(),rows.end(),[](auto& r){return r.passed();})?0:1;
    }
    constexpr std::size_t n=65536, bin=1365;
    constexpr double rate=48000;
    auto signal=opa::sine(n,bin,0.5);
    for(auto& x:signal) x=std::tanh(3.0*x);
    auto spectrum=opa::fft(signal);
    std::cout<<"OpenPluginAnalyzer " OPA_APP_VERSION " - built-in soft clipping demonstration\n"
             <<"No external plugin loaded.\n"<<std::fixed<<std::setprecision(6)
             <<"Frequency: "<<rate*bin/n<<" Hz\n"
             <<"THD (harmonics 2-10): "<<100*opa::thd(spectrum,bin,10)<<"%\n";
}
