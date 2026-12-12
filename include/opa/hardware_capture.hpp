// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/null_test.hpp"
#include <array>
namespace opa {
struct HardwareStimulus {
    unsigned rate=48000;
    std::size_t pilotStart=0,pilotLength=0,payloadStart=0,payloadLength=0,period=0,maxDelay=0;
    std::vector<double> samples;
};
struct HardwareCalibration {
    std::size_t delay=0;
    double correlation=0,gainDb=0,noiseDbfs=0;
};
HardwareStimulus makeHardwareStimulus(unsigned rate,double peak,NullSignal kind,double seconds=2);
HardwareCalibration estimateHardwareLoopback(const HardwareStimulus&,std::span<const double> captured);
ResponseResult hardwareResponse(const HardwareStimulus&,std::span<const double> captured,std::size_t delay);
void writeStereoFloatWav(const std::filesystem::path&,unsigned rate,std::span<const double> left,std::span<const double> right);
}
