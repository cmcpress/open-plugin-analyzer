// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <string>
#include <vector>
#include <iosfwd>
namespace opa {
struct ValidationRow {
    std::string test,unit;
    double rate=0;
    unsigned block=0;
    double expected=0,measured=0,tolerance=0;
    std::string error;
    bool passed()const;
};
std::vector<ValidationRow> runValidationLab();
void writeValidationReport(std::ostream&,const std::vector<ValidationRow>&);
}
