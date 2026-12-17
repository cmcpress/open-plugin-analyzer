// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cmath>
#include <algorithm>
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
struct CsvTable { std::string id,label,csv; };
inline std::vector<CsvTable> measurementTables(const std::string& raw,const std::map<std::string,std::string>& metadata){
    struct Schema {std::string id,label;std::vector<std::string> columns;};
    const std::vector<Schema> schemas={
        {"imd_pair_cell","IMD frequency-pair map",{"low_axis_index","high_axis_index","actual_low_hz","actual_high_hz","second_order_ratio","third_order_ratio","total_ratio","second_order_products","third_order_products","total_products","excluded_products","output_low_peak","output_high_peak","latency_samples"}},
        {"imd_pair_axis","IMD frequency-pair requested grid",{"axis_index","requested_frequency_hz"}},
        {"imd_pair_skipped","IMD frequency-pair skipped cells",{"low_axis_index","high_axis_index","reason_code"}},
        {"imd_map","IMD frequency-level map",{"column_index","combined_peak_dbfs","actual_low_hz","actual_high_hz","second_order_ratio","third_order_ratio","total_ratio","second_order_products","third_order_products","total_products","excluded_products","output_low_peak","output_high_peak"}},
        {"imd_map_column","IMD map frequency grid",{"column_index","requested_low_hz","requested_high_hz"}},
        {"imd_map_skipped","IMD map skipped cells",{"column_index","combined_peak_dbfs","reason_code"}},
        {"imd_product","IMD products",{"low_tone_multiplier","high_tone_multiplier","minimum_order","frequency_hz","peak_dbfs","db_relative_to_combined_carriers"}},
        {"imd_level","IMD vs input level",{"combined_peak_dbfs","second_order_ratio","third_order_ratio","total_ratio","excluded_products"}},
        {"imd_skipped_point","IMD skipped points",{"requested_low_hz","requested_high_hz","combined_peak_dbfs","reason_code"}},
        {"imd_swept_frequency","IMD vs swept frequency",{"swept_frequency_hz","actual_low_hz","actual_high_hz","second_order_ratio","third_order_ratio","total_ratio","excluded_products"}},
        {"imd_frequency","IMD vs tone frequency",{"high_tone_hz","low_tone_hz","second_order_ratio","third_order_ratio","total_ratio","excluded_products"}},
        {"stereo_null","Stereo null metrics",{"basis_0_L_1_R_2_M_3_S","mode_0_raw_1_aligned_2_selected","reference_rms","residual_rms","peak","relative_db_or_zero","perfect","reference_silent"}},
        {"null_spectrum","Null residual spectrum",{"frequency_hz","peak_dbfs_per_bin"}},
        {"stereo_point","Stereo transfer matrix",{"path_index","frequency_hz","magnitude_db","wrapped_phase_deg","unwrapped_phase_deg","real","imaginary","phase_valid"}},
        {"point","Frequency response",{"frequency_hz","magnitude_db","wrapped_phase_deg","unwrapped_phase_deg"}},
        {"kernel","Hammerstein orders 1-7",{"polynomial_order","frequency_hz","scaled_magnitude_db","phase_deg"}},
        {"hardware_kernel_bin","Hardware Hammerstein full complex kernels",{"fft_bin","frequency_hz","h1_real","h1_imag","h2_real","h2_imag","h3_real","h3_imag","h4_real","h4_imag","h5_real","h5_imag","h6_real","h6_imag","h7_real","h7_imag"}},
        {"perf_block","Performance blocks",{"block_index","elapsed_us"}},
        {"alias","Alias candidates",{"harmonic_order","unfolded_frequency_hz","folded_frequency_hz","relative_dbc"}},
        {"distortion_map_cell","Frequency x level distortion map",{"input_peak_dbfs","channel","actual_frequency_hz","fundamental_gain_db","thd_ratio","thdn_ratio","thd_valid","carrier_valid","observable_harmonics"}},
        {"distortion_map_harmonic","Frequency x level individual harmonics",{"input_peak_dbfs","channel","actual_input_frequency_hz","harmonic_order","output_frequency_hz","peak_dbfs","relative_dbc","relative_valid"}},
        {"distortion_map_frequency","Distortion map frequency grid",{"column_index","actual_frequency_hz"}},
        {"frequency_sweep","1D harmonic frequency sweep",{"channel","actual_frequency_hz","fundamental_gain_db","thd_ratio","thdn_ratio","thd_valid","carrier_valid","observable_harmonics"}},
        {"frequency_alias_candidate","1D foldback candidates",{"channel","actual_input_frequency_hz","harmonic_order","unfolded_frequency_hz","folded_frequency_hz","peak_dbfs","relative_dbc"}},
        {"frequency_harmonic","1D individual harmonics",{"channel","actual_input_frequency_hz","harmonic_order","output_frequency_hz","peak_dbfs","relative_dbc","relative_valid"}},
        {"sweep","Distortion sweep",{"input_peak_dbfs","thd_ratio","thdn_ratio","gain_db"}},
        {"reverb_fit","Reverberation decay estimates",{"band_center_hz_0_broadband","captured_energy","last_10_percent_energy_db","edt_s_or_minus1","edt_r_squared","t20_rt60_s_or_minus1","t20_r_squared","t30_rt60_s_or_minus1","t30_r_squared"}},
        {"reverb_decay","Energy decay curves",{"band_center_hz_0_broadband","time_s","relative_energy_db"}},
        {"noise_summary","Noise measurements",{"input_peak_dbfs_silence_floor_minus300","output_ac_or_nonrepeatable_rms","output_rms_dbfs","output_dc","output_carrier_peak","carrier_to_nonrepeatable_db","ratio_valid"}},
        {"noise_psd","Noise power spectral density",{"frequency_hz","power_per_hz","dbfs_per_hz","dbfs_per_bin"}},
        {"noise_peak","Spectral peak candidates",{"frequency_hz","dbfs_per_hz"}},
        {"static_compressor_point","Settled compressor transfer curve",{"direction_1_up_2_down","input_peak_dbfs","output_fundamental_dbfs","gain_db","dwell_seconds","last_three_windows_span_db","settled"}},
        {"static_compressor_observation","Static compressor observation details",{"direction_1_up_2_down","input_peak_dbfs","total_dwell_seconds","post_latency_observation_seconds","observation_windows","last_three_windows_span_db","settled","termination_code"}},
        {"effective_compression_ratio","Effective compression ratio vs input level",{"input_midpoint_dbfs","input_low_dbfs","input_high_dbfs","ascending_slope_db_per_db","descending_slope_db_per_db","mean_slope_db_per_db","max_branch_endpoint_difference_db","branch_slope_difference_db_per_db","effective_ratio_or_zero","slope_valid","ratio_valid","status_code"}},
        {"effective_compression_regression","Effective compression ratio local regression",{"input_dbfs","window_low_dbfs","window_high_dbfs","window_point_count","ascending_slope_db_per_db","descending_slope_db_per_db","mean_slope_db_per_db","ascending_fit_rmse_db","descending_fit_rmse_db","max_branch_window_difference_db","branch_slope_difference_db_per_db","effective_ratio_or_zero","slope_valid","ratio_valid","status_code"}},
        {"dynamic_sample","Continuous dynamics capture",{"time_ms","segment","input_fundamental_dbfs","output_fundamental_dbfs","gain_db"}},
        {"curve","Dynamics curve",{"input_peak_dbfs","output_fundamental_dbfs","gain_db"}},
        {"envelope","Dynamics envelope",{"time_ms","input_peak_dbfs","output_fundamental_dbfs","gain_db"}},
        {"spectrum","Spectrum",{"frequency_hz","peak_dbfs_per_bin"}},
        {"harmonic","Harmonics",{"order","frequency_hz","peak_dbfs","relative_dbc"}},
        {"scope_sample","Scope input and latency-aligned output",{"sample_index","time_ms","input_amplitude","output_amplitude"}},
        {"wave","Waveform / transfer",{"time_ms","input_amplitude","output_amplitude"}}
    };
    using Row=std::vector<std::string>;
    std::map<std::string,std::vector<Row>> data;
    std::map<std::string,std::string> summary;
    std::istringstream in(raw);std::string line;
    while(std::getline(in,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        auto eq=line.find('=');if(eq==std::string::npos)continue;
        auto key=line.substr(0,eq),value=line.substr(eq+1);
        auto schema=std::find_if(schemas.begin(),schemas.end(),[&](const Schema& x){return x.id==key;});
        if(schema==schemas.end()){
            if(csvNumber(value))summary[key]=value;
            continue;
        }
        Row values;std::istringstream vs(value);std::string v;
        while(std::getline(vs,v,','))values.push_back(v);
        if(values.size()!=schema->columns.size()||!std::all_of(values.begin(),values.end(),csvNumber))continue;
        data[key].push_back(std::move(values));
    }
    auto writeRow=[](std::ostream& out,const Row& row,bool numeric){
        for(std::size_t i=0;i<row.size();++i){
            if(i)out<<',';
            if(numeric){if(!row[i].empty())out<<row[i];}
            else out<<row[i]; // internal fixed ASCII headers
        }out<<"\r\n";
    };
    std::vector<CsvTable> tables;
    for(auto& schema:schemas){
        auto it=data.find(schema.id);if(it==data.end()||it->second.empty())continue;
        std::ostringstream out;
        if(schema.id=="kernel"){
            // Pivot by actual frequency, not row index. Retain blank cells if an order is missing.
            struct FrequencyRow {std::string hz;Row values=Row(14);};
            std::map<double,FrequencyRow> grid;
            for(auto& row:it->second){
                auto order=std::stod(row[0]),frequency=std::stod(row[1]);
                if(order<1||order>7||order!=std::floor(order)||frequency<=0)continue;
                auto& cell=grid[frequency];cell.hz=row[1];auto j=static_cast<std::size_t>(order)-1;
                cell.values[j]=row[2];cell.values[j+7]=row[3];
            }
            Row columns={"frequency_hz"};
            for(int i=1;i<=7;++i)columns.push_back("order_"+std::to_string(i)+"_magnitude_db");
            for(int i=1;i<=7;++i)columns.push_back("order_"+std::to_string(i)+"_phase_deg");
            writeRow(out,columns,false);
            for(auto& [f,cell]:grid){Row row={cell.hz};row.insert(row.end(),cell.values.begin(),cell.values.end());writeRow(out,row,true);}
            if(grid.empty())continue;
        }else{
            writeRow(out,schema.columns,false);
            for(auto& row:it->second)writeRow(out,row,true);
        }
        tables.push_back({schema.id,schema.label,out.str()});
    }
    if(!metadata.empty()||!summary.empty()){
        std::ostringstream out;out<<"field,value\r\n";
        auto put=[&](const std::string& key,const std::string& value){
            out<<csvCell(key)<<','<<(csvNumber(value)?value:csvCell(value))<<"\r\n";
        };
        for(auto& [key,value]:metadata)put(key,value);
        for(auto& [key,value]:summary)put(key,value);
        tables.push_back({"settings","Test settings and summary",out.str()});
    }
    return tables;
}
inline std::string measurementCsv(const std::string& raw,const std::map<std::string,std::string>& metadata){
    auto tables=measurementTables(raw,metadata);
    return tables.empty()?std::string{}:tables.front().csv;
}
}

