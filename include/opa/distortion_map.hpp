// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/frequency_sweep.hpp"
#include <sstream>
#include <locale>
#include <string>
#include <stdexcept>
namespace opa {
inline constexpr std::size_t distortionMapMaxCells=3000;
using DistortionMapRowProvider=std::function<bool(int,std::ostream&,const std::function<void(std::size_t,std::size_t)>&)>;
// Keep the existing harmonic sweep mathematics, including all in-band THD
// orders and explicit unavailable flags. Each cell is an independent tone.
// One selected channel, ascending input levels, logarithmically spaced bins.
inline void emitDistortionMap(Processor& p,ProcessSpec spec,std::size_t n,double start,double stop,
        int divisions,int low,int high,int levelStep,int channel,std::ostream& out,const MeasurementRunner* runner=nullptr,const std::function<void(std::size_t,std::size_t)>& onCell={},const DistortionMapRowProvider& rowProvider={}){
    if(low<-100||high>0||low>=high||levelStep<1||levelStep>20||(high-low)%levelStep||channel<0||channel>4)
        throw std::invalid_argument("Invalid distortion map level grid or channel");
    auto bins=harmonicFrequencyBins(spec,n,start,stop,divisions);
    auto levels=static_cast<std::size_t>((high-low)/levelStep+1);
    if(bins.size()>distortionMapMaxCells/levels)
        throw std::invalid_argument("Distortion map exceeds 3000 cells: reduce resolution or level range");
    out<<std::scientific<<std::setprecision(12)<<"distortion_map_version=1\nsample_rate="<<spec.sampleRate
       <<"\ndistortion_map_fft="<<n<<"\ndistortion_map_channel="<<channel<<"\ndistortion_map_columns="<<bins.size()
       <<"\ndistortion_map_rows="<<levels<<"\ndistortion_map_low_dbfs="<<low<<"\ndistortion_map_high_dbfs="<<high
       <<"\ndistortion_map_level_step="<<levelStep<<"\ndistortion_map_divisions="<<divisions<<'\n';
    std::size_t col=0;
    for(auto bin:bins)out<<"distortion_map_frequency="<<col++<<','<<bin*spec.sampleRate/n<<'\n';
    std::string latency;
    for(int db=low;db<=high;db+=levelStep){
        std::ostringstream row;row.imbue(std::locale::classic());
        auto rowProgress=[&](std::size_t done,std::size_t){if(onCell)onCell(static_cast<std::size_t>((db-low)/levelStep)*bins.size()+done,bins.size()*levels);};
        if(!rowProvider||!rowProvider(db,row,rowProgress))
            emitFrequencySweep(p,spec,std::pow(10.,db/20.),n,start,stop,divisions,channel==0?0:channel<=2?1:2,row,channel,runner,false,rowProgress);
        std::istringstream lines(row.str());std::string line;std::size_t count=0;
        while(std::getline(lines,line)){
            if(line.starts_with("latency_samples=")){
                auto value=line.substr(16);if(latency.empty()){latency=value;out<<line<<'\n';}else if(latency!=value)throw std::runtime_error("Plugin latency changed between map levels");
            }else if(line.starts_with("frequency_sweep=")){
                out<<"distortion_map_cell="<<db<<','<<line.substr(16)<<'\n';++count;
            }else if(line.starts_with("frequency_harmonic=")){
                out<<"distortion_map_harmonic="<<db<<','<<line.substr(19)<<'\n';
            }
        }
        if(count!=bins.size())throw std::runtime_error("Incomplete distortion map row");
    }
    out<<"distortion_map_end=1\n";
}
}

