// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cmath>
namespace opa {
inline std::string csvCell(std::string s){
    // Untrusted plugin labels must not become spreadsheet formulas.
    auto first=s.find_first_not_of(" \t\r\n");
    if(first!=std::string::npos&&(s[first]=='='||s[first]=='+'||s[first]=='-'||s[first]=='@'))s="'"+s;
    std::string out="\"";for(char c:s){if(c=='"')out+='"';out+=c;}return out+'"';
}
inline bool csvNumber(const std::string& s){
    if(s.empty()||s.find_first_not_of("0123456789.eE+-")!=std::string::npos)return false;
    try{std::size_t used=0;auto n=std::stod(s,&used);return used==s.size()&&std::isfinite(n);}catch(...){return false;}
}
inline std::string measurementCsv(const std::string& raw,const std::map<std::string,std::string>& metadata){
    std::ostringstream out;
    out<<"series,x_name,x_value,y_name,y_value,z_name,z_value,w_name,w_value\r\n";
    auto row=[&](const std::string& series,const std::vector<std::string>& names,const std::vector<std::string>& values,bool numeric){
        out<<csvCell(series);
        for(std::size_t i=0;i<4;++i){
            if(i>=names.size()){out<<",,";continue;}
            out<<','<<csvCell(names[i])<<',';
            if(numeric&&csvNumber(values[i]))out<<values[i];else out<<csvCell(values[i]);
        }out<<"\r\n";
    };
    for(auto& [key,value]:metadata)row("metadata",{key},{value},false);
    const std::map<std::string,std::vector<std::string>> fields={
        {"kernel",{"polynomial_order","frequency_hz","scaled_magnitude_db","phase_deg"}},
        {"perf_block",{"block_index","elapsed_us"}},
        {"alias",{"harmonic_order","unfolded_frequency_hz","folded_frequency_hz","relative_dbc"}},
        {"point",{"frequency_hz","magnitude_db","wrapped_phase_deg","unwrapped_phase_deg"}},
        {"spectrum",{"frequency_hz","peak_dbfs_per_bin"}},
        {"harmonic",{"order","frequency_hz","peak_dbfs","relative_dbc"}},
        {"wave",{"time_ms","input_amplitude","output_amplitude"}},
        {"sweep",{"input_peak_dbfs","thd_ratio","thdn_ratio","gain_db"}},
        {"curve",{"input_peak_dbfs","output_fundamental_dbfs","gain_db"}},
        {"envelope",{"time_ms","input_peak_dbfs","output_fundamental_dbfs","gain_db"}}
    };
    std::istringstream in(raw);std::string line;
    while(std::getline(in,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        auto eq=line.find('=');if(eq==std::string::npos)continue;
        auto key=line.substr(0,eq),value=line.substr(eq+1);
        auto it=fields.find(key);
        if(it==fields.end()){
            if(csvNumber(value))row("summary",{key},{value},true);
            continue;
        }
        std::vector<std::string> values;std::istringstream vs(value);std::string v;
        while(std::getline(vs,v,','))values.push_back(v);
        if(values.size()!=it->second.size())continue;
        bool ok=true;for(auto& x:values)ok=ok&&csvNumber(x);
        if(ok)row(key,it->second,values,true);
    }
    return out.str();
}
}
