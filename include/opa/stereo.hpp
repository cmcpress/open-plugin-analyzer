// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <array>
#include <complex>
namespace opa {
// Paths indexed by output then input: LL, LR (R->L), RL (L->R), RR,
// MM, MS (S->M), SM (M->S), SS. M=(L+R)/2, S=(L-R)/2.
// Impulse derives M/S from L/R; broadband independently excites all four inputs.
struct StereoResponse {
    std::size_t latencySamples=0;
    double sampleRate=0;
    std::array<std::vector<std::complex<double>>,8> paths;
};
StereoResponse measureStereoResponse(Processor&,ProcessSpec,double peak,std::size_t fftSize=65536);
StereoResponse measureStereoBroadband(Processor&,ProcessSpec,double peak,std::size_t fftSize=65536);
}
