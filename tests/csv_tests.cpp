// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/measurement_csv.hpp"
#include <iostream>
int main(){
    auto csv=opa::measurementCsv("gain_db=-6.02\npoint=1000,-6.02,0,0\nwave=1,0.2,0.1\npoint=bad,0,0,0\n",{{"plugin","=danger\"name"}});
    if(csv.find("\"magnitude_db\",-6.02")==std::string::npos||
       csv.find("\"time_ms\",1")==std::string::npos||
       csv.find("\"'=danger\"\"name\"")==std::string::npos||
       csv.find("bad")!=std::string::npos)return 1;
    std::cout<<"CSV schema and escaping passed\n";
}
