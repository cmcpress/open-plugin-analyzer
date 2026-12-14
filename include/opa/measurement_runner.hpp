// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <functional>
namespace opa {
// Optional per-independent-point executor. Ordinary plugin callers use their
// existing processor directly; hardware captures and replays one point at a time.
using MeasurementPoint=std::function<void(Processor&)>;
using MeasurementRunner=std::function<void(const MeasurementPoint&)>;
inline void runMeasurementPoint(Processor& p,const MeasurementRunner* runner,const MeasurementPoint& point){if(runner)(*runner)(point);else point(p);}
}
