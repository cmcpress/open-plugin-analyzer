// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/null_test.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <stdexcept>
namespace opa {
namespace deepfs=std::filesystem;
struct DeepOptions{
    ProbeSettings settings;
    deepfs::path folder,state;
    std::string parameter;
    std::vector<double> values;
    std::vector<std::pair<std::string,double>> overrides;
};
inline double deepNumber(const std::string& t){
    std::size_t used=0;auto v=std::stod(t,&used);
    if(used!=t.size()||!std::isfinite(v))throw std::invalid_argument("Invalid capture parameter value");
    return v;
}
inline unsigned deepId(const std::string& t){
    if(t.empty()||t.find_first_not_of("0123456789")!=std::string::npos)throw std::invalid_argument("Invalid parameter ID");
    auto v=std::stoull(t);if(v>4294967295ull)throw std::invalid_argument("Parameter ID too large");return static_cast<unsigned>(v);
}
inline DeepOptions parseDeepOptions(const std::vector<std::string>& args){
    if(args.size()<8)throw std::invalid_argument("Expected rate block fft dBFS frequency output-directory parameter-id values");
    DeepOptions o;o.settings=parseSettings({args[0],args[1],args[2],args[3],args[4]});
    if(o.settings.spec.sampleRate>192000)throw std::invalid_argument("Deep Capture maximum sample rate is 192 kHz");
    o.folder=deepfs::u8path(args[5]);o.parameter=args[6];
    if(o.parameter=="-"){
        if(args[7]!="-")throw std::invalid_argument("Baseline requires '-' values");
        o.values.push_back(0);
    }else{
        deepId(o.parameter);std::istringstream in(args[7]);std::string t;
        if(args[7].empty()||args[7].back()==',')throw std::invalid_argument("Missing sweep values");
        while(std::getline(in,t,',')){
            auto first=t.find_first_not_of(" \t"),last=t.find_last_not_of(" \t");
            if(first==std::string::npos)throw std::invalid_argument("Empty sweep value");
            auto v=deepNumber(t.substr(first,last-first+1));
            if(std::find(o.values.begin(),o.values.end(),v)!=o.values.end())throw std::invalid_argument("Duplicate value");
            o.values.push_back(v);if(o.values.size()>16)throw std::invalid_argument("Maximum 16 settings");
        }
    }
    for(std::size_t i=8;i<args.size();){
        auto flag=args[i++];
        if(flag=="--state"&&i<args.size()&&o.state.empty())o.state=deepfs::u8path(args[i++]);
        else if(flag=="--param"&&i+1<args.size()){
            auto id=args[i++];deepId(id);auto value=deepNumber(args[i++]);o.overrides.emplace_back(id,value);
        }else throw std::invalid_argument("Invalid Deep Capture option");
    }
    if(o.folder.empty()||o.values.empty())throw std::invalid_argument("Missing capture destination or values");
    if(!o.state.empty()&&!deepfs::is_regular_file(o.state))throw std::invalid_argument("Saved plugin state missing");
    return o;
}
inline std::string deepUtf8(const deepfs::path& p){auto s=p.u8string();return std::string(s.begin(),s.end());}
inline void deepWrite(const deepfs::path& path,const std::string& text){
    std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<text;out.close();if(!out)throw std::runtime_error("Cannot write dataset metadata");
}
struct DeepPair{NullAudio input,output;std::size_t preroll=0,active=0;};
// The host adapters use float32. Quantize the stimulus before processing.
// Capture all measured silence and raw latency, not just the active payload.
inline DeepPair captureDeepPair(Processor& p,ProcessSpec s,double peak,NullSignal kind){
    if(!s.blockSize||s.blockSize>65536)throw std::invalid_argument("Invalid block size");
    auto x=makeNullSignal(s,peak,1000.,kind,2.);
    auto active=static_cast<std::size_t>(x.rate)*2;
    bool stereo=p.supportsStereo();if(stereo)makeStereoNullSignal(x,active);
    p.reset();auto latency=p.latency();
    auto pre=((static_cast<std::size_t>(x.rate)+s.blockSize-1)/s.blockSize)*s.blockSize;
    if(latency>x.rate*10ull||pre+x.samples.size()+latency>maxNullSamples)throw std::runtime_error("Capture length exceeds limit");
    auto frames=pre+x.samples.size()+latency;
    DeepPair r;r.preroll=pre;r.active=active;
    r.input={x.rate,0,std::vector<double>(frames)};r.output={x.rate,latency,std::vector<double>(frames)};
    if(stereo){r.input.right.resize(frames);r.output.right.resize(frames);}
    for(std::size_t i=0;i<x.samples.size();++i){r.input.samples[pre+i]=static_cast<float>(x.samples[i]);if(stereo)r.input.right[pre+i]=static_cast<float>(x.right[i]);}
    std::vector<double> l(s.blockSize),right(s.blockSize);
    for(std::size_t off=0;off<frames;){
        auto count=std::min(s.blockSize,frames-off);
        std::copy_n(r.input.samples.begin()+off,count,l.begin());
        if(stereo){std::copy_n(r.input.right.begin()+off,count,right.begin());p.processStereo({l.data(),count},{right.data(),count});}
        else p.process({l.data(),count});
        for(std::size_t j=0;j<count;++j){
            if(!std::isfinite(l[j])||(stereo&&!std::isfinite(right[j])))throw std::runtime_error("Non-finite capture return");
            r.output.samples[off+j]=l[j];if(stereo)r.output.right[off+j]=right[j];
        }
        off+=count;
    }
    if(p.latency()!=latency)throw std::runtime_error("Latency changed during capture");return r;
}
class DeepDataset{
    DeepOptions o_;
    std::ostringstream rows_;
    std::size_t points_=0;
public:
    DeepDataset(const DeepOptions& o,const std::string& format,const std::string& path,unsigned index,const std::string& name,const std::string& version,const std::string& identifier):o_(o){
        if(!deepfs::create_directory(o.folder))throw std::runtime_error("Dataset directory already exists or cannot be created");
        std::ostringstream m;m.imbue(std::locale::classic());
        m<<"field,value\nschema_version,1\napplication_version,"<<csvCell(version)<<"\ntarget_format,"<<csvCell(format)
         <<"\nplugin_path,"<<csvCell(path)<<"\nplugin_index,"<<index<<"\nplugin_name,"<<csvCell(name)
         <<"\nplugin_identifier,"<<csvCell(identifier)<<"\nparameter_id,"<<csvCell(o.parameter)
         <<"\nparameter_units,"<<(format=="VST3"?"normalized":"native")<<"\nexpected_points,"<<o.values.size()
         <<"\nstate_source,"<<(o.state.empty()?(o.overrides.empty()?"defaults":"defaults_with_overrides"):"saved_state")
         <<"\nsample_rate,"<<o.settings.spec.sampleRate<<"\nblock_size,"<<o.settings.spec.blockSize
         <<"\nrequested_peak,"<<std::setprecision(17)<<o.settings.peak
         <<"\nactive_seconds,2\nnominal_preroll_seconds,1\nnominal_tail_seconds,0.25"
         <<"\nchannel_policy,native_mono_or_stereo_rotated_right_137_samples"
         <<"\naudio_format,float32_interleaved_wav\noutput_alignment,raw_no_alignment_or_gain_matching\n";
        deepWrite(o.folder/"manifest.csv",m.str());
        rows_.imbue(std::locale::classic());rows_<<std::setprecision(17);
        rows_<<"point,parameter_value,role,stimulus,input_wav,output_wav,channels,frames,preroll_frames,active_frames,latency_frames,state_file,parameter_file\n";
        deepWrite(o.folder/"captures.csv",rows_.str());
    }
    deepfs::path beginPoint(){
        auto dir=o_.folder/("point-"+std::to_string(points_+1));
        if(!deepfs::create_directory(dir))throw std::runtime_error("Cannot create capture point");return dir;
    }
    void capturePoint(Processor& p,const deepfs::path& dir,double actual,const std::string& state){
        auto prefix=dir.filename().string()+"/";
        struct Signal{const char* name;const char* role;NullSignal kind;};
        for(auto signal:{Signal{"sweep","training",NullSignal::sweep},Signal{"multitone","training",NullSignal::multitone},Signal{"pink","validation",NullSignal::pink}}){
            auto pair=captureDeepPair(p,o_.settings.spec,o_.settings.peak,signal.kind);
            auto in=std::string(signal.name)+"-input.wav",out=std::string(signal.name)+"-output.wav";
            writeFloatWav(dir/in,pair.input.rate,pair.input.samples,pair.input.right);
            writeFloatWav(dir/out,pair.output.rate,pair.output.samples,pair.output.right);
            rows_<<points_+1<<',';if(o_.parameter!="-")rows_<<actual;
            rows_<<','<<signal.role<<','<<signal.name<<','<<prefix<<in<<','<<prefix<<out<<','
                 <<(pair.input.right.empty()?1:2)<<','<<pair.input.samples.size()<<','<<pair.preroll<<','<<pair.active<<','<<pair.output.latency<<','
                 <<(state.empty()?"":prefix+state)<<','<<prefix<<"parameters.csv\n";
        }
        ++points_;deepWrite(o_.folder/"captures.csv",rows_.str());std::cout<<"deep_point="<<points_<<'\n';
    }
    void finish(){
        if(points_!=o_.values.size())throw std::runtime_error("Incomplete dataset");
        deepWrite(o_.folder/"COMPLETE","OPA behavioural dataset schema 1\n");
        std::cout<<"deep_points="<<points_<<"\ndeep_end=1\n";
    }
};
}
