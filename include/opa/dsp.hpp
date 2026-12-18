// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <complex>
#include <cstddef>
#include <span>
#include <vector>
#include <map>
#include <tuple>
#include <cstdint>
namespace opa {
using Spectrum = std::vector<std::complex<double>>;
// Unnormalized forward DFT, in natural bin order; requires power-of-two length.
Spectrum fft(std::span<const double> signal);
// Optional scoped, bounded coherent-tone cache used by Deep Capture only.
class SineStimulusCache {
    using Key=std::tuple<std::size_t,std::size_t,std::uint64_t>;
    struct Entry {std::vector<double> values;std::uint64_t touched;};
    std::map<Key,Entry> entries_;
    std::size_t bytes_=0;
    std::uint64_t serial_=0;
public:
    std::uint64_t hits=0,misses=0;
    std::vector<double> get(std::size_t n,std::size_t bin,double amplitude);
};
class SineCacheScope {
    SineStimulusCache* previous_;
public:
    explicit SineCacheScope(SineStimulusCache&);
    ~SineCacheScope();
    SineCacheScope(const SineCacheScope&)=delete;
    SineCacheScope& operator=(const SineCacheScope&)=delete;
};
// Coherent sine, amplitude is linear peak relative to digital full scale.
std::vector<double> sine(std::size_t n, std::size_t bin, double amplitude);
// One-sided peak magnitude, DC and Nyquist are not doubled.
double peak(const Spectrum& spectrum, std::size_t bin);
// Coherent tone THD, only harmonics strictly below Nyquist, ratio not percent.
double thd(const Spectrum& spectrum, std::size_t fundamental, std::size_t harmonics);
}

