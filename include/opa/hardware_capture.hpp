// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/null_test.hpp"
#include <array>
#include <iosfwd>
#include <optional>
namespace opa {
struct HardwareStimulus {
    unsigned rate=48000;
    std::size_t pilotStart=0,pilotLength=0,payloadStart=0,payloadLength=0,period=0,maxDelay=0;
    std::vector<double> samples;
};
struct HardwareCalibration {
    std::size_t delay=0;
    double correlation=0,gainDb=0,noiseDbfs=0;
    int polarity=1;
    double repeatabilityDb=0; // RMS difference of final two periods / final-period RMS; -300 = numerical floor.
};
HardwareStimulus makeHardwareStimulus(unsigned rate,double peak,NullSignal kind,double seconds=2,double hz=1000);
HardwareCalibration estimateHardwareLoopback(const HardwareStimulus&,std::span<const double> captured);
struct HardwareVoltageReference {
    double voltsRms=0,outputDigitalRms=0,inputDigitalRms=0;
    double outputOffsetDbu()const;
    double inputOffsetDbu()const;
};
struct HardwareProfile {
    std::string route;
    unsigned rate=0;
    int peakDbfs=-36;
    HardwareCalibration calibration;
    ResponseResult response{};
    std::optional<HardwareVoltageReference> voltage;
};
HardwareVoltageReference hardwareVoltageReference(const HardwareStimulus&,std::span<const double>,std::size_t delay,double voltsRms);
void writeHardwareProfile(std::ostream&,const HardwareProfile&);
HardwareProfile readHardwareProfile(std::istream&);
ResponseResult relativeHardwareResponse(const ResponseResult&,const ResponseResult&);
ResponseResult hardwareResponse(const HardwareStimulus&,std::span<const double> captured,std::size_t delay);
void writeStereoFloatWav(const std::filesystem::path&,unsigned rate,std::span<const double> left,std::span<const double> right);
}
