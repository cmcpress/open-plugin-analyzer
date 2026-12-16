// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
namespace opa {
// Advisory progress only: never used to establish dataset completeness.
struct DeepProgress {
    int points=0, units=0;
    std::string phase="Preparing worker";
    int cellDone=0,cellTotal=0;
};
inline void deepReportProgress(const std::filesystem::path& folder,const DeepProgress& p) noexcept {
    // Append and close so the desktop can read even while stdout is redirected.
    // A transient sharing or disk error must not abort a measurement.
    try {
        std::ofstream out(folder/"progress.csv",std::ios::binary|std::ios::app);
        out<<p.points<<','<<p.units<<','<<p.phase;
        if(p.cellTotal>0)out<<','<<p.cellDone<<','<<p.cellTotal;
        out<<'\n';
    } catch (...) {}
}
inline DeepProgress deepReadProgress(const std::filesystem::path& folder,int totalPoints,int totalUnits,DeepProgress previous={}) {
    std::ifstream in(folder/"progress.csv",std::ios::binary);
    std::string line;
    // Cell-level progress can produce many records. Only the newest complete
    // record is relevant; bound polling cost and discard a split leading row.
    constexpr std::streamoff window=16384;
    if(!in)return previous;
    in.seekg(0,std::ios::end);const auto length=in.tellg();
    if(length<0)return previous;
    if(length>window){in.seekg(length-window);std::getline(in,line);}
    else in.seekg(0,std::ios::beg);

    while(std::getline(in,line)){
        if(in.eof())break; // writer may still be appending this record
        if(!line.empty()&&line.back()=='\r')line.pop_back(); // accept Windows CRLF journals
        std::istringstream row(line);int points=0,units=0;char a=0,b=0;std::string phase;
        if(!(row>>points>>a>>units>>b)||a!=','||b!=','||!std::getline(row,phase,',')||phase.empty()||
           points<previous.points||units<previous.units||points>totalPoints||units>totalUnits)continue;
        int done=0,total=0;
        if(!row.eof()){
            char comma=0;if(!(row>>done>>comma>>total)||comma!=','||done<0||total<=0||done>total||total>3000)continue;
            row>>std::ws;if(!row.eof())continue;
        }
        previous={points,units,phase,done,total};
    }
    return previous;
}
// Estimate from completed settings, not equal-cost assumptions about tasks.
inline std::optional<int> deepRemainingSeconds(int totalPoints,int completedPoints,int elapsed,int lastPointElapsed){
    if(completedPoints==totalPoints&&totalPoints>0)return 0;
    if(completedPoints<=0||completedPoints>totalPoints||lastPointElapsed<=0||elapsed<lastPointElapsed)return {};
    const double remaining=double(lastPointElapsed)/completedPoints*(totalPoints-completedPoints)-(elapsed-lastPointElapsed);
    if(remaining<=0)return {}; // slower than observed pace; wait for more evidence
    return static_cast<int>(std::ceil(remaining));
}
}
