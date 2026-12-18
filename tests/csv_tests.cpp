// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/measurement_csv.hpp"
#include <iostream>
int main(){
    auto tables=opa::measurementTables("gain_db=-6.02\npoint=1000,-6.02,0,0\nwave=1,0.2,0.1\npoint=bad,0,0,0\n",{{"plugin","=danger\"name"},{"requested_peak_dbfs","-18"}});
    if(tables.size()!=3||tables[0].id!="point"||tables[0].csv!="frequency_hz,magnitude_db,wrapped_phase_deg,unwrapped_phase_deg\r\n1000,-6.02,0,0\r\n"||
       tables[1].csv!="time_ms,input_amplitude,output_amplitude\r\n1,0.2,0.1\r\n"||
       tables[2].csv.find("\"'=danger\"\"name\"")==std::string::npos||
       tables[2].csv.find("\"requested_peak_dbfs\",-18")==std::string::npos)return 1;
    auto h=opa::measurementTables("kernel=2,100,-80,42\nkernel=1,20,1.23456789,-3\nkernel=1,100,2.25,-4\nkernel=7,20,-100,15\n", {});
    if(h.size()!=1||h[0].id!="kernel")return 1;
    std::istringstream lines(h[0].csv);std::string line;int count=0;
    while(std::getline(lines,line)){
        if(std::count(line.begin(),line.end(),',')!=14)return 1;
        if(count==1&&(line.rfind("20,1.23456789",0)!=0||line.find("-100")==std::string::npos))return 1;
        if(count==2&&line.rfind("100,2.25,-80",0)!=0)return 1;
        ++count;
    }
    if(count!=3)return 1;
    auto imd=opa::measurementTables("imd_product=1,-1,2,1000,-90,-60\nimd_level=-18,1e-5,2e-5,3e-5,1\n",{});
    if(imd.size()!=2||imd[0].id!="imd_product"||imd[0].csv.find("1,-1,2,1000,-90,-60\r\n")==std::string::npos||imd[1].id!="imd_level")return 1;
    auto ratio=opa::measurementTables("effective_compression_ratio=-18.5,-19,-18,1,1,1,0,0,1,1,1,0\n"
                                      "effective_compression_ratio=-17.5,-18,-17,0,0,0,0,0,0,1,0,5\n"
                                      "effective_compression_ratio=-16.5,-17,-16,0,0,0,0,0,nan,1,0,5\n"
                                      "effective_compression_regression=-18,-20,-16,5,.5,.5,.5,.1,.1,0,0,2,1,1,0\n",{});
    if(ratio.size()!=2||ratio[0].id!="effective_compression_ratio"||ratio[1].id!="effective_compression_regression"||
       ratio[0].csv.find("-17.5,-18,-17,0,0,0,0,0,0,1,0,5\r\n")==std::string::npos||
       ratio[0].csv.find("nan")!=std::string::npos||ratio[1].csv.find("ascending_fit_rmse_db")==std::string::npos)return 1;
    std::cout<<"Rectangular CSV tables and Hammerstein pivot passed\n";
}

