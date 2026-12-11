// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <complex>
#include <cstddef>
#include <span>
#include <vector>
namespace opa {
using Spectrum = std::vector<std::complex<double>>;
// Unnormalized forward DFT, in natural bin order; requires power-of-two length.
Spectrum fft(std::span<const double> signal);
// Coherent sine, amplitude is linear peak relative to digital full scale.
std::vector<double> sine(std::size_t n, std::size_t bin, double amplitude);
// One-sided peak magnitude, DC and Nyquist are not doubled.
double peak(const Spectrum& spectrum, std::size_t bin);
// Coherent tone THD, only harmonics strictly below Nyquist, ratio not percent.
double thd(const Spectrum& spectrum, std::size_t fundamental, std::size_t harmonics);
}
