// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/null_test.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include "opa/deep_analysis.hpp"
#include "opa/deep_progress.hpp"
#include "opa/deep_stimulus.hpp"
#include "opa/deep_timing.hpp"
#include "opa/deep_checkpoint.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <stdexcept>
namespace opa {
namespace deepfs=std::filesystem;
struct DeepOptions{
    ProbeSettings settings;
    deepfs::path folder,state,stimulusCache,resume;
    std::vector<std::string> resumeRequest;
    std::string parameter;
    std::vector<double> values;
    std::vector<std::pair<std::string,double>> overrides;
    std::string secondParameter="-",oversamplingParameter="-";
    double oversamplingValue=0;
    bool extendedBandwidth=false,matrixChildResume=false;
    std::vector<double> secondValues{0},levels;
    std::vector<std::string> training{"sweep","multitone"};
    double seconds=2;
    std::string analysis="none";
    std::vector<std::string> selectedTests;
    std::string density="standard";
    bool repeatFixed=false,tryLightReset=false;
    StaticObservation staticObservation;
    DeepDynamicObservation stepObservation{-36,-6,.5,1,3,.1},rampObservation{-60,0,.25,1,1,.1};
    std::vector<DeepAnalysisTask> analysisPlan(double db)const{
        auto jobs=analysis=="custom"?deepSelectedAnalysisPlan(settings,db,selectedTests,density,extendedBandwidth):deepAnalysisPlan(settings,db,analysis);
        for(auto& job:jobs){
            auto& s=job.settings;
            if(job.id=="dynamics-step"||job.id=="dynamics-ramp"){
                const auto& d=job.id=="dynamics-step"?stepObservation:rampObservation;
                s.lowDb=d.low;s.highDb=d.high;s.settle=d.baseline;s.hold=d.hold;s.release=d.release;job.dynamicsTolerance=d.tolerance;
                validateDynamicObservation(s.spec,s.frequency,s.lowDb,s.highDb,s.settle,s.hold,s.release,s.dynamicsChannel,s.dynamicsRamp,d.tolerance);
                job.options=deepDecimal(s.spec.sampleRate)+" "+std::to_string(s.spec.blockSize)+" "+std::to_string(s.fftSize)+" "+deepDecimal(db)+" "+deepDecimal(s.frequency)+" "+job.id+" "+deepDecimal(d.low)+" "+deepDecimal(d.high)+" "+deepDecimal(d.baseline)+" "+deepDecimal(d.hold)+" "+deepDecimal(d.release)+" "+std::to_string(s.dynamicsChannel)+" stability_tolerance_db="+deepDecimal(d.tolerance);
            }
            if(job.id=="static-compression"||(job.id=="dynamics-ramp"&&job.staticWithRamp)){
                job.staticObservation=staticObservation;staticObservationCount(staticObservation);
                if(job.id=="static-compression")job.options=deepDecimal(s.spec.sampleRate)+" "+std::to_string(s.spec.blockSize)+" "+std::to_string(s.fftSize)+" "+deepDecimal(db)+" "+deepDecimal(s.frequency)+" static-compression";
                job.options+=" --static-observation "+deepStaticObservationText(staticObservation);
            }
        }
        return jobs;
    }
    std::vector<DeepAnalysisTask> scheduledAnalysis(std::size_t level)const{
        auto jobs=analysisPlan(levels.at(level));
        if(analysis=="custom"&&!repeatFixed&&level>0)std::erase_if(jobs,[](auto& job){return deepFixedRangeTest(job.id);});
        for(auto& job:jobs)job.settingScoped=deepFixedRangeTest(job.id);
        return jobs;
    }
    std::size_t testsPerPoint()const{std::size_t total=0;for(std::size_t i=0;i<levels.size();++i)total+=scheduledAnalysis(i).size();return total;}
    std::size_t gridCellsPerPoint()const{std::size_t total=0;for(std::size_t i=0;i<levels.size();++i)for(auto& job:scheduledAnalysis(i))total+=deepGridCells(job);return total;}
    double staticAudioSecondsPerPoint()const{
        double total=0;
        for(std::size_t i=0;i<levels.size();++i)for(const auto& job:scheduledAnalysis(i)){
            if(job.id!="static-compression"&&!(job.id=="dynamics-ramp"&&job.staticWithRamp))continue;
            const auto schedule=staticObservationSchedule(job.settings.spec,job.settings.frequency,job.staticObservation);
            total+=2*staticObservationCount(job.staticObservation)*schedule.maxWindows*schedule.windowSeconds;
        }
        return total; // audio duration at max dwell, excluding unknown reported latency
    }
    std::size_t pointCount()const{return values.size()*secondValues.size();}
    std::vector<std::pair<unsigned,double>> controls(std::size_t point)const;
};
inline int deepWorkUnits(const DeepOptions& o){
    std::size_t units=1+o.levels.size()*(o.training.size()+1)+o.testsPerPoint();
    // One additional unit per setting for committing capture metadata.
    return static_cast<int>(1+o.pointCount()*units);
}
// A long safety watchdog, not a capture-time estimate.
inline constexpr int deepTimeoutMinutes(const DeepOptions&){return 360;}
inline double deepNumber(const std::string& t){
    std::size_t used=0;auto v=std::stod(t,&used);
    if(used!=t.size()||!std::isfinite(v))throw std::invalid_argument("Invalid capture parameter value");
    return v;
}
inline unsigned deepId(const std::string& t){
    if(t.empty()||t.find_first_not_of("0123456789")!=std::string::npos)throw std::invalid_argument("Invalid parameter ID");
    auto v=std::stoull(t);if(v>4294967295ull)throw std::invalid_argument("Parameter ID too large");return static_cast<unsigned>(v);
}
inline std::vector<std::string> deepTokens(const std::string& raw,std::size_t limit=16){
    if(raw.empty()||raw.back()==',')throw std::invalid_argument("Missing list values");
    std::vector<std::string> out;std::istringstream in(raw);std::string t;
    while(std::getline(in,t,',')){
        auto first=t.find_first_not_of(" \t"),last=t.find_last_not_of(" \t");
        if(first==std::string::npos)throw std::invalid_argument("Empty list value");
        t=t.substr(first,last-first+1);if(out.size()>=limit)throw std::invalid_argument("Too many list values");
        out.push_back(t);
    }
    return out;
}
inline std::vector<double> deepValues(const std::string& raw,std::size_t limit){
    std::vector<double> out;
    for(auto& t:deepTokens(raw)){
        auto v=deepNumber(t);
        if(std::find(out.begin(),out.end(),v)!=out.end())throw std::invalid_argument("Duplicate value");
        out.push_back(v);if(out.size()>limit)throw std::invalid_argument("Too many values");
    }
    return out;
}
inline std::vector<std::pair<unsigned,double>> DeepOptions::controls(std::size_t point)const{
    if(point>=pointCount())throw std::out_of_range("Invalid capture point");
    std::vector<std::pair<unsigned,double>> result;
    if(parameter!="-")result.emplace_back(deepId(parameter),values[point/secondValues.size()]);
    if(secondParameter!="-")result.emplace_back(deepId(secondParameter),secondValues[point%secondValues.size()]);
    if(oversamplingParameter!="-")result.emplace_back(deepId(oversamplingParameter),oversamplingValue);
    return result;
}
inline NullSignal deepSignal(const std::string& name){
    if(name=="sweep")return NullSignal::sweep;
    if(name=="multitone")return NullSignal::multitone;
    if(name=="white")return NullSignal::white;
    if(name=="sine")return NullSignal::sine;
    if(name=="impulse")return NullSignal::impulse;
    if(name=="pink")return NullSignal::pink;
    throw std::invalid_argument("Unknown capture stimulus");
}
inline constexpr std::uint64_t deepAudioBudget=2ull*1024*1024*1024;
inline DeepOptions parseDeepOptions(const std::vector<std::string>& args){
    if(args.size()<8)throw std::invalid_argument("Expected rate block fft dBFS frequency output-directory parameter-id values");
    DeepOptions o;o.settings=parseSettings({args[0],args[1],args[2],args[3],args[4]});
    if(o.settings.spec.sampleRate>192000||o.settings.spec.sampleRate!=std::floor(o.settings.spec.sampleRate))throw std::invalid_argument("Deep Capture requires integer sample rate <=192 kHz");
    bool axisSeen=false,levelsSeen=false,trainingSeen=false,secondsSeen=false,analysisSeen=false,densitySeen=false,staticSeen=false,stepSeen=false,rampSeen=false;
    o.folder=deepfs::u8path(args[5]);o.parameter=args[6];
    o.resumeRequest.assign(args.begin(),args.begin()+8);o.resumeRequest[5]="OPA-resume-destination";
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
        auto start=i;auto flag=args[i++];
        if(flag=="--resume"&&i<args.size()&&o.resume.empty()){o.resume=deepfs::u8path(args[i++]);if(o.resume.empty())throw std::invalid_argument("Missing resume source");}
        else if(flag=="--try-light-reset"&&!o.tryLightReset)o.tryLightReset=true;
        else if(flag=="--extended-bandwidth"&&!o.extendedBandwidth)o.extendedBandwidth=true;
        else if(flag=="--oversampling-mode"&&i+1<args.size()&&o.oversamplingParameter=="-"){
            o.oversamplingParameter=args[i++];deepId(o.oversamplingParameter);o.oversamplingValue=deepNumber(args[i++]);
        }
        else if(flag=="--state"&&i<args.size()&&o.state.empty())o.state=deepfs::u8path(args[i++]);
        else if(flag=="--stimulus-cache"&&i<args.size()&&o.stimulusCache.empty()){o.stimulusCache=deepfs::u8path(args[i++]);if(o.stimulusCache.empty())throw std::invalid_argument("Empty stimulus cache path");}
        else if(flag=="--param"&&i+1<args.size()){
            auto id=args[i++];deepId(id);auto value=deepNumber(args[i++]);o.overrides.emplace_back(id,value);
        }else if(flag=="--axis"&&i+1<args.size()&&!axisSeen){
            axisSeen=true;o.secondParameter=args[i++];
            if(o.parameter=="-"||deepId(o.secondParameter)==deepId(o.parameter))throw std::invalid_argument("Second axis needs a distinct primary parameter");
            o.secondValues=deepValues(args[i++],16);
        }else if(flag=="--levels"&&i<args.size()&&!levelsSeen){
            levelsSeen=true;o.levels=deepValues(args[i++],4);
            for(auto db:o.levels)if(db< -100||db>0)throw std::invalid_argument("Input levels must be -100 to 0 dBFS");
        }else if(flag=="--training"&&i<args.size()&&!trainingSeen){
            trainingSeen=true;o.training=deepTokens(args[i++]);std::vector<std::string> seen;
            for(auto& name:o.training){
                deepSignal(name);
                if(name=="pink"||std::find(seen.begin(),seen.end(),name)!=seen.end())throw std::invalid_argument("Pink is reserved for validation; no duplicate stimuli");
                seen.push_back(name);
            }
        }else if(flag=="--seconds"&&i<args.size()&&!secondsSeen){
            secondsSeen=true;o.seconds=deepNumber(args[i++]);
            if(o.seconds<.25||o.seconds>10)throw std::invalid_argument("Stimulus duration must be 0.25 to 10 seconds");
        }else if(flag=="--static-observation"&&i+6<args.size()&&!staticSeen){
            staticSeen=true;auto& v=o.staticObservation;
            v.low=deepNumber(args[i++]);v.high=deepNumber(args[i++]);v.step=deepNumber(args[i++]);
            v.minSeconds=deepNumber(args[i++]);v.maxSeconds=deepNumber(args[i++]);v.tolerance=deepNumber(args[i++]);
            auto mode=args[i++];if(mode!="adaptive"&&mode!="fixed")throw std::invalid_argument("Static observation mode must be adaptive or fixed");v.adaptive=mode=="adaptive";staticObservationCount(v);
        }else if(flag=="--step-observation"&&i+5<args.size()&&!stepSeen){
            stepSeen=true;auto& d=o.stepObservation;d.low=deepNumber(args[i++]);d.high=deepNumber(args[i++]);d.baseline=deepNumber(args[i++]);d.hold=deepNumber(args[i++]);d.release=deepNumber(args[i++]);d.tolerance=deepNumber(args[i++]);
        }else if(flag=="--ramp-observation"&&i+4<args.size()&&!rampSeen){
            rampSeen=true;auto& d=o.rampObservation;d.low=deepNumber(args[i++]);d.high=deepNumber(args[i++]);d.baseline=deepNumber(args[i++]);d.hold=deepNumber(args[i++]);d.release=deepNumber(args[i++]);
        }else if(flag=="--density"&&i<args.size()&&!densitySeen){
            densitySeen=true;o.density=args[i++];if(o.density!="standard"&&o.density!="compact"&&o.density!="fine"&&o.density!="adaptive")throw std::invalid_argument("Unknown grid density");
        }else if(flag=="--repeat-fixed"&&!o.repeatFixed){o.repeatFixed=true;
        }else if(flag=="--tests"&&i<args.size()&&!analysisSeen){
            analysisSeen=true;o.analysis="custom";auto list=args[i++];
            if(list!="-")o.selectedTests=deepTokens(list,deepAnalysisIds().size());
        }else if(flag=="--analysis"&&i<args.size()&&!analysisSeen){
            analysisSeen=true;o.analysis=args[i++];
            if(o.analysis!="none"&&o.analysis!="core"&&o.analysis!="full")throw std::invalid_argument("Analysis profile must be none, core or full");
        }else throw std::invalid_argument("Invalid Deep Capture option");
        if(flag!="--state"&&flag!="--stimulus-cache"&&flag!="--resume")o.resumeRequest.insert(o.resumeRequest.end(),args.begin()+start,args.begin()+i);
    }
    if(o.oversamplingParameter!="-"&&(o.oversamplingParameter==o.parameter||o.oversamplingParameter==o.secondParameter))throw std::invalid_argument("Oversampling control must be distinct from the two sweep controls");
    if(o.extendedBandwidth&&o.analysis!="custom")throw std::invalid_argument("Extended bandwidth requires selectable tests");
    if(o.folder.empty()||o.values.empty())throw std::invalid_argument("Missing capture destination or values");
    if(!o.state.empty()&&!deepfs::is_regular_file(o.state))throw std::invalid_argument("Saved plugin state missing");
    if(o.levels.empty())o.levels.push_back(20*std::log10(o.settings.peak));
    auto pointLevels=o.pointCount()*o.levels.size();
    auto pairs=pointLevels*(o.training.size()+1);
    if(o.pointCount()>32||pairs>192)
        throw std::invalid_argument("Plan: "+std::to_string(o.pointCount())+" settings, "+std::to_string(pairs)+" audio pairs. Maximum 32 settings / 192 pairs; reduce the grid, levels or signals.");
    if(o.analysis=="full"&&pointLevels>8)
        throw std::invalid_argument(std::to_string(pointLevels)+" setting/level combinations exceed Comprehensive's limit of 8. Use Core (up to 32) or reduce settings/levels.");
    if(o.analysis=="core"&&pointLevels>32)
        throw std::invalid_argument(std::to_string(pointLevels)+" setting/level combinations exceed Core's limit of 32. Use Raw audio only or reduce settings/levels.");
    // Preflight all measurement settings before creating a dataset.
    if((densitySeen||o.repeatFixed)&&o.analysis!="custom")throw std::invalid_argument("Density and fixed-range options require --tests");
    for(std::size_t i=0;i<o.levels.size();++i)for(auto& job:o.scheduledAnalysis(i))deepGridCells(job);
    // Explicit settings must be used by the selected tests, not silently discarded.
    auto jobs=o.analysisPlan(o.levels.front());
    auto contains=[&](const std::string& id){return std::any_of(jobs.begin(),jobs.end(),[&](const auto& j){return j.id==id;});};
    if((staticSeen&&!contains("static-compression")&&!(o.analysis=="full"&&contains("dynamics-ramp")))||
       (stepSeen&&!contains("dynamics-step"))||(rampSeen&&!contains("dynamics-ramp")))
        throw std::invalid_argument("Dynamics observation options require their corresponding selected measurement");
    // Conservative nominal stereo estimate; actual latency is checked before every write.
    auto nominal=std::ceil(o.settings.spec.sampleRate*(o.seconds+1.25))+o.settings.spec.blockSize;
    if(nominal*16*o.pointCount()*o.levels.size()*(o.training.size()+1)>deepAudioBudget)
        throw std::invalid_argument("Plan exceeds 2 GiB raw audio budget");
    return o;
}
inline std::string deepUtf8(const deepfs::path& p){auto s=p.u8string();return std::string(s.begin(),s.end());}
inline void deepWrite(const deepfs::path& path,const std::string& text){
    std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<text;out.close();if(!out)throw std::runtime_error("Cannot write dataset metadata");
}
struct DeepPair{NullAudio input,output;std::size_t preroll=0,active=0;std::string stimulusOrigin,stimulusId;};
// The host adapters use float32. Quantize the stimulus before processing.
// Capture all measured silence and raw latency, not just the active payload.
inline DeepPair captureDeepPair(Processor& p,ProcessSpec s,double peak,NullSignal kind,double seconds=2.,double hz=1000.,DeepStimulusLibrary* library=nullptr,DeepTiming* timing=nullptr){
    auto captureStarted=DeepClock::now();
    if(!s.blockSize||s.blockSize>65536)throw std::invalid_argument("Invalid block size");
    auto active=static_cast<std::size_t>(std::llround(s.sampleRate*seconds));
    bool stereo=p.supportsStereo();
    DeepStimulusLibrary local;
    auto stimulusStarted=DeepClock::now();
    auto cached=(library?*library:local).get(s,peak,hz,kind,seconds,stereo);
    const auto& x=*cached.audio;
    if(timing)timing->stimulus=deepSeconds(stimulusStarted);
    p.reset();auto latency=p.latency();
    auto pre=((static_cast<std::size_t>(x.rate)+s.blockSize-1)/s.blockSize)*s.blockSize;
    if(latency>x.rate*10ull||pre+x.samples.size()+latency>maxNullSamples)throw std::runtime_error("Capture length exceeds limit");
    auto frames=pre+x.samples.size()+latency;
    DeepPair r;r.preroll=pre;r.active=active;r.stimulusOrigin=cached.origin;r.stimulusId=cached.id;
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
    if(p.latency()!=latency)throw std::runtime_error("Latency changed during capture");
    if(timing)timing->compute=std::max(0.,deepSeconds(captureStarted)-timing->stimulus-timing->setup-timing->process);
    return r;
}
class DeepDataset{
    DeepOptions o_;
    DeepStimulusLibrary library_;
    SineStimulusCache sineLibrary_;
    bool timingWarning_=false;
    std::function<void(const DeepProgress&)> parentProgress_;
    DeepClock::time_point settingStart_=DeepClock::now();
    std::ostringstream rows_;
    std::size_t points_=0;
    std::uint64_t audioBytes_=0,analysisBytes_=0;
    std::ostringstream analysisRows_;
    std::size_t analysisCompleted_=0,analysisUnavailable_=0;
    int workUnits_=0;
    bool resumable_=false;
    std::string identity_;
    std::size_t captureStart_=0,analysisStart_=0,completedStart_=0,unavailableStart_=0;
    std::string marker(const deepfs::path& dir,std::size_t point)const{
        return identity_+"\n"+std::to_string(point)+"\n"+deepTreeFingerprint(dir,true)+"\n";
    }
    void restore(){
        const auto source=o_.resume;
        const auto perPoint=1+o_.levels.size()*(o_.training.size()+1)+o_.testsPerPoint();
        bool gap=false;
        for(std::size_t i=0;i<o_.pointCount();++i){
            auto name="point-"+std::to_string(i+1);auto old=source/name, fresh=o_.folder/(".restoring-"+name);
            if(!deepfs::exists(old/"POINT_COMPLETE")){gap=true;continue;}
            if(gap||deepCheckpointRead(old/"POINT_COMPLETE",1024)!=marker(old,i+1))throw std::runtime_error("Invalid or non-contiguous completed setting: "+name);
            auto captures=deepCheckpointRead(old/"checkpoint-captures.csv"),analyses=deepCheckpointRead(old/"checkpoint-analyses.csv");
            auto counts=deepCheckpointRead(old/"checkpoint-counts.txt",128);
            std::istringstream in(counts);std::size_t complete=0,unavailable=0;
            if(!(in>>complete>>unavailable)||complete>o_.testsPerPoint()||unavailable!=o_.testsPerPoint()-complete||
              std::count(captures.begin(),captures.end(),'\n')!=o_.levels.size()*(o_.training.size()+1)||
              std::count(analyses.begin(),analyses.end(),'\n')!=o_.testsPerPoint())throw std::runtime_error("Invalid checkpoint counts");
            std::uint64_t bytes=0;
            for(auto& e:deepfs::recursive_directory_iterator(old))if(e.is_regular_file()){
                auto n=e.file_size();if(n>deepAudioBudget+deepAnalysisBudget-bytes)throw std::runtime_error("Checkpoint exceeds size limit");bytes+=n;
                if(e.path().parent_path()==old&&e.path().extension()==".wav"){if(n>deepAudioBudget-audioBytes_)throw std::runtime_error("Restored audio exceeds budget");audioBytes_+=n;}
                else if(e.path().lexically_relative(old).begin()->string()=="analyses"){if(n>deepAnalysisBudget-analysisBytes_)throw std::runtime_error("Restored analyses exceed budget");analysisBytes_+=n;}
            }
            if(deepfs::space(o_.folder).available<bytes+1024*1024)throw std::runtime_error("Insufficient space to restore setting");
            progress("Verifying and copying "+name);
            deepfs::copy(old,fresh,deepfs::copy_options::recursive);
            if(deepCheckpointRead(fresh/"POINT_COMPLETE",1024)!=marker(fresh,i+1))throw std::runtime_error("Copied checkpoint failed verification");
            deepfs::rename(fresh,o_.folder/name);
            rows_<<captures;analysisRows_<<analyses;analysisCompleted_+=complete;analysisUnavailable_+=unavailable;
            timing(0,"setting-total","reused",0);
            ++points_;workUnits_+=static_cast<int>(perPoint);progress("Restored checkpoint");if(!parentProgress_)std::cout<<"deep_point="<<points_<<std::endl;
        }
        deepWrite(o_.folder/"captures.csv",rows_.str());deepWrite(o_.folder/"analyses.csv",analysisRows_.str());
        deepWrite(o_.folder/"resume-count.txt",std::to_string(points_)+"\n");
    }
    void timing(std::size_t level,const std::string& task,const std::string& status,double wall,const DeepTiming& t={},const std::string& origin={},const std::string& id={},std::uint64_t toneHits=0,std::uint64_t toneMisses=0){
        if(timingWarning_)return;
        // Advisory timing rows are append-only; an I/O problem in the
        // diagnostic file must not invalidate otherwise successful measurements.
        try{
            std::ofstream row(o_.folder/"timings.csv",std::ios::binary|std::ios::app);
            row.imbue(std::locale::classic());row<<std::setprecision(12)<<points_+1<<','<<level<<','<<task<<','<<status<<','<<wall<<','<<t.setup<<','<<t.process<<','<<t.stimulus<<','<<t.compute<<','<<t.output<<','<<t.blocks<<','<<t.samples<<','<<t.audioSeconds<<','<<origin<<','<<id<<','<<toneHits<<','<<toneMisses<<','<<t.prepareCalls<<','<<t.resetCalls<<','<<t.prepareSeconds<<','<<t.resetSeconds<<','<<t.resetDetail.flushSeconds<<','<<t.resetDetail.hostSeconds<<','<<t.resetDetail.fullCalls<<','<<t.resetDetail.lightCalls<<'\n';
            row.close();if(!row)throw std::runtime_error("timing row");
        }catch(...){if(!timingWarning_){std::cerr<<"deep_timing_warning=unable to append timing row\n";timingWarning_=true;}}
    }
    void progress(const std::string& phase,int done=0,int total=0){
        DeepProgress p{static_cast<int>(points_),workUnits_,phase,done,total};deepReportProgress(o_.folder,p);
        if(parentProgress_)parentProgress_(p);
    }
public:
    DeepDataset(const DeepOptions& o,const std::string& format,const std::string& path,unsigned index,const std::string& name,const std::string& version,const std::string& identifier,const std::string& executionMode="default",std::function<void(const DeepProgress&)> parentProgress={}):o_(o),library_(o.stimulusCache),parentProgress_(std::move(parentProgress)){
        std::string request,stateFingerprint;
        try{
            request=deepRequestText(o.resumeRequest,!o.state.empty());
            DeepFingerprint h;h.field(request);h.field(format);h.field(path);h.field(std::to_string(index));h.field(identifier);h.field(version);h.field(executionMode);
            h.field(deepTreeFingerprint(deepfs::canonical(deepfs::u8path(path))));
            if(!o.state.empty()){stateFingerprint=deepTreeFingerprint(o.state);h.field(stateFingerprint);}
            identity_=h.hex();resumable_=true;
        }catch(const std::exception& e){if(!o.resume.empty())throw;std::cerr<<"deep_resume_warning="<<e.what()<<'\n';}
        if(!o.resume.empty()){
            if(deepfs::exists(o.resume/"COMPLETE")&&!o.matrixChildResume)throw std::runtime_error("Cannot resume completed dataset");
            auto source=deepfs::canonical(o.resume),destination=deepfs::weakly_canonical(o.folder);
            bool validSibling=source.parent_path()==destination.parent_path();
            if(o.matrixChildResume)validSibling=source.filename()==destination.filename()&&source.parent_path().parent_path()==destination.parent_path().parent_path();
            if(source==destination||!validSibling)throw std::runtime_error("Resume destination must be a new sibling");
            if(deepCheckpointRead(o.resume/"resume-request.txt",65536)!=request||deepCheckpointRead(o.resume/"resume-identity.txt",128)!=identity_+"\n")throw std::runtime_error("Recovery plan, plug-in, state or application version differs");
        }
        if(!deepfs::create_directory(o.folder))throw std::runtime_error("Dataset directory already exists or cannot be created");
        std::ostringstream m;m.imbue(std::locale::classic());
        m<<"field,value\nschema_version,3\napplication_version,"<<csvCell(version)<<"\ntarget_format,"<<csvCell(format)
         <<"\nplugin_path,"<<csvCell(path)<<"\nplugin_index,"<<index<<"\nplugin_name,"<<csvCell(name)
         <<"\nplugin_identifier,"<<csvCell(identifier)<<"\nparameter_id,"<<csvCell(o.parameter)
         <<"\nparameter_units,"<<(format=="VST3"?"normalized":"native")<<"\nsecond_parameter_id,"<<csvCell(o.secondParameter)<<"\nexpected_points,"<<o.pointCount()
         <<"\nexpected_audio_pairs,"<<o.pointCount()*o.levels.size()*(o.training.size()+1)
         <<"\nanalysis_profile,"<<o.analysis<<"\nanalysis_tasks_per_level,"<<o.analysisPlan(o.levels.front()).size()
         <<"\nexpected_analysis_tasks,"<<o.pointCount()*o.testsPerPoint()<<"\nanalysis_density,"<<o.density<<"\nfixed_range_policy,"<<(o.analysis=="custom"&&!o.repeatFixed?"once_per_setting":"repeat_per_level")<<"\nanalysis_sweep_policy,internal_sweeps_and_explicit_dynamics_observation"
         <<"\nstimulus_library,deterministic_float32_v1\nstate_source,"<<(o.state.empty()?(o.overrides.empty()?"defaults":"defaults_with_overrides"):"saved_state")
         <<"\nsample_rate,"<<o.settings.spec.sampleRate<<"\nblock_size,"<<o.settings.spec.blockSize
         <<"\nrequested_peak,"<<std::setprecision(17)<<o.settings.peak
         <<"\nactive_seconds,"<<o.seconds<<"\nsine_frequency_hz,"<<o.settings.frequency<<"\nnominal_preroll_seconds,1\nnominal_tail_seconds,0.25"
         <<"\nchannel_policy,native_mono_or_stereo_rotated_right_137_samples"
         <<"\ntraining_noise_seed,2881561413\nvalidation_noise_seed,1831565813\naudio_format,float32_interleaved_wav\noutput_alignment,raw_no_alignment_or_gain_matching\n";
        if(o.analysis=="custom"){
            std::string ids;for(const auto& id:o.selectedTests){if(!ids.empty())ids+=",";ids+=id;}
            m<<"selected_analysis_ids,"<<csvCell(ids)<<'\n';
        }
        m<<"static_observation,"<<csvCell(deepStaticObservationText(o.staticObservation))
         <<"\nstep_observation,"<<csvCell(deepDynamicObservationText(o.stepObservation))
         <<"\nramp_observation,"<<csvCell(deepDynamicObservationText(o.rampObservation))
         <<"\nstatic_max_observation_audio_seconds_excluding_latency,"<<o.pointCount()*o.staticAudioSecondsPerPoint()<<'\n';
        m<<"oversampling_parameter_id,"<<csvCell(o.oversamplingParameter)<<"\noversampling_requested_value,"<<(o.oversamplingParameter=="-"?"":deepDecimal(o.oversamplingValue))<<"\nextended_bandwidth,"<<(o.extendedBandwidth?"1":"0")<<'\n';
        m<<"reset_policy,"<<(o.tryLightReset?"qualified_light_opt_in":"full")<<'\n';
        m<<"setting_checkpoints,"<<(resumable_?"fnv1a64_v1":"unavailable")<<'\n';
        if(!o.resume.empty())m<<"resumed_from,"<<csvCell(deepUtf8(o.resume))<<'\n';
        deepWrite(o.folder/"manifest.csv",m.str());
        if(resumable_){
            if(!o.state.empty()){
                deepfs::copy_file(o.state,o.folder/"resume-base.state");
                if(deepTreeFingerprint(o.folder/"resume-base.state")!=stateFingerprint)throw std::runtime_error("Base state copy mismatch");
                o_.state=o.folder/"resume-base.state";
            }
            deepWrite(o.folder/"resume-request.txt",request);deepWrite(o.folder/"resume-identity.txt",identity_+"\n");
        }
        std::ostringstream plan;plan.imbue(std::locale::classic());plan<<std::setprecision(17)<<"point,parameter_id,requested_value\n";
        for(std::size_t i=0;i<o.pointCount();++i)for(auto [id,value]:o.controls(i))plan<<i+1<<','<<id<<','<<value<<'\n';
        deepWrite(o.folder/"parameter-plan.csv",plan.str());
        std::ostringstream excitation;excitation.imbue(std::locale::classic());excitation<<std::setprecision(17)<<"level_index,input_dbfs,role,stimulus,seconds\n";
        for(std::size_t i=0;i<o.levels.size();++i){
            for(auto& name:o.training)excitation<<i+1<<','<<o.levels[i]<<",training,"<<name<<','<<o.seconds<<'\n';
            excitation<<i+1<<','<<o.levels[i]<<",validation,pink,"<<o.seconds<<'\n';
        }
        deepWrite(o.folder/"excitation-plan.csv",excitation.str());
        std::ostringstream analyses;analyses.imbue(std::locale::classic());analyses<<std::setprecision(17)<<"level_index,measurement_scope,input_dbfs,analysis_id,grid_cells_max,arguments,sampling\n";
        for(std::size_t i=0;i<o.levels.size();++i)for(auto& job:o.scheduledAnalysis(i)){
            analyses<<i+1<<','<<(job.settingScoped?"setting_fixed_range":"selected_input_level")<<',';
            if(!job.settingScoped)analyses<<o.levels[i];
            analyses<<','<<job.id<<','<<deepGridCells(job)<<','<<csvCell(job.options)<<','<<(job.adaptiveFrequency?"adaptive":"fixed")<<'\n';
        }
        deepWrite(o.folder/"analysis-plan.csv",analyses.str());
        rows_.imbue(std::locale::classic());rows_<<std::setprecision(17);
        rows_<<"point,parameter_value,role,stimulus,input_wav,output_wav,channels,frames,preroll_frames,active_frames,latency_frames,state_file,parameter_file,second_parameter_value,input_dbfs,level_index\n";
        deepWrite(o.folder/"captures.csv",rows_.str());
        analysisRows_<<"point,level_index,input_dbfs,analysis_id,status,relative_directory,arguments\n";
        deepWrite(o.folder/"analyses.csv",analysisRows_.str());
        try{deepWrite(o.folder/"timings.csv","point,level_index,task,status,wall_seconds,adapter_setup_seconds,adapter_process_seconds,stimulus_seconds,host_compute_seconds,export_seconds,process_blocks,processed_frames,processed_audio_seconds,stimulus_origin,stimulus_id,coherent_cache_hits,coherent_cache_misses,adapter_prepare_calls,adapter_reset_calls,adapter_prepare_seconds,adapter_reset_seconds,adapter_reset_flush_seconds,adapter_reset_host_seconds,adapter_full_reset_calls,adapter_light_reset_calls\n");}
        catch(...){std::cerr<<"deep_timing_warning=unable to create timing log\n";timingWarning_=true;}
        if(!o.resume.empty()){restore();if(o.matrixChildResume&&deepfs::exists(o.resume/"COMPLETE")&&points_!=o_.pointCount())throw std::runtime_error("Completed matrix condition has missing checkpoints");}
        settingStart_=DeepClock::now();progress("Preparing setting");
    }
    std::size_t completedPoints()const{return points_;}
    std::size_t completedAnalyses()const{return analysisCompleted_;}
    std::size_t unavailableAnalyses()const{return analysisUnavailable_;}
    const deepfs::path& baseState()const{return o_.state;}
    void resetQualificationProgress(){progress("Checking optional faster VST3 reset");}
    deepfs::path beginPoint(){
        progress("Preparing setting");
        captureStart_=rows_.str().size();analysisStart_=analysisRows_.str().size();completedStart_=analysisCompleted_;unavailableStart_=analysisUnavailable_;
        auto dir=o_.folder/("point-"+std::to_string(points_+1));
        if(!deepfs::create_directory(dir))throw std::runtime_error("Cannot create capture point");return dir;
    }
    void capturePoint(Processor& p,const deepfs::path& dir,const std::vector<double>& actual,const std::string& state,const std::function<void()>& verify={}){
        SineCacheScope sineScope(sineLibrary_);
        auto prefix=dir.filename().string()+"/";
        if(actual.size()!=o_.controls(points_).size())throw std::runtime_error("Missing parameter readback");
        auto signals=o_.training;signals.push_back("pink");
        for(std::size_t level=0;level<o_.levels.size();++level)for(auto& name:signals){
            progress("Recording "+name+" (level "+std::to_string(level+1)+")");
            if(verify)verify();
            auto peak=std::pow(10.,o_.levels[level]/20.);
            auto taskStart=DeepClock::now();DeepTiming t;
            TimedDeepProcessor timed(p,t,o_.settings.spec.sampleRate);
            auto pair=captureDeepPair(timed,o_.settings.spec,peak,deepSignal(name),o_.seconds,o_.settings.frequency,&library_,&t);
            if(verify)verify();
            auto channels=pair.input.right.empty()?1:2;
            std::uint64_t bytes=112+8ull*channels*pair.input.samples.size();
            if(bytes>deepAudioBudget-audioBytes_)throw std::runtime_error("2 GiB raw audio budget reached");
            if(deepfs::space(dir).available<bytes+1024*1024)throw std::runtime_error("Insufficient free space for capture");
            audioBytes_+=bytes;
            auto stem=(o_.levels.size()==1?std::string{}:"level-"+std::to_string(level+1)+"-")+name;
            auto in=stem+"-input.wav",out=stem+"-output.wav";
            auto exporting=DeepClock::now();
            writeFloatWav(dir/in,pair.input.rate,pair.input.samples,pair.input.right);
            writeFloatWav(dir/out,pair.output.rate,pair.output.samples,pair.output.right);
            t.output=deepSeconds(exporting);
            timing(level+1,"raw-"+name,"complete",deepSeconds(taskStart),t,pair.stimulusOrigin,pair.stimulusId);
            rows_<<points_+1<<',';if(o_.parameter!="-")rows_<<actual[0];
            rows_<<','<<(name=="pink"?"validation":"training")<<','<<name<<','<<prefix<<in<<','<<prefix<<out<<','
                 <<channels<<','<<pair.input.samples.size()<<','<<pair.preroll<<','<<pair.active<<','<<pair.output.latency<<','
                 <<(state.empty()?"":prefix+state)<<','<<prefix<<"parameters.csv,";
            if(o_.secondParameter!="-")rows_<<actual[1];
            rows_<<','<<o_.levels[level]<<','<<level+1<<'\n';
            ++workUnits_;progress("Recorded "+name);
        }
        if(o_.testsPerPoint()>0){
            auto root=dir/"analyses";
            if(!deepfs::create_directory(root))throw std::runtime_error("Cannot create analysis root");
            for(std::size_t level=0;level<o_.levels.size();++level){
                auto jobs=o_.scheduledAnalysis(level);if(jobs.empty())continue;
                auto levelName="level-"+std::to_string(level+1);
                auto sub=root/levelName;
                if(!deepfs::create_directory(sub))throw std::runtime_error("Cannot create analysis level");
                auto sharedTone=deepTonePlan(jobs,o_.repeatFixed);
                auto sharedGrid=o_.repeatFixed?std::optional<DeepSharedGrid>{}:deepShareGrid(jobs);
                auto sharedImd=o_.repeatFixed?std::optional<DeepSharedImd>{}:deepShareImd(jobs);
                for(auto& job:jobs){
                    progress("Analysing "+job.id+" (level "+std::to_string(level+1)+")");
                    if(verify)verify();
                    auto taskStart=DeepClock::now();DeepTiming t;
                    TimedDeepProcessor timed(p,t,o_.settings.spec.sampleRate);
                    auto hits=sineLibrary_.hits,misses=sineLibrary_.misses;
                    auto status=exportDeepAnalysis(timed,job,sub/job.id,analysisBytes_,&t,[&](std::size_t done,std::size_t total){
                        progress(job.id+": "+std::to_string(done)+(job.adaptiveFrequency?" samples (adaptive max ":"/")+std::to_string(total)+(job.adaptiveFrequency?")":" cells"),static_cast<int>(done),static_cast<int>(total));
                    },sharedTone?&*sharedTone:nullptr,sharedGrid?&*sharedGrid:nullptr,sharedImd?&*sharedImd:nullptr);
                    const bool paired=sharedTone&&sharedTone->includes(job.id);
                    const bool gridPaired=sharedGrid&&(job.id=="frequency-sweep"||job.id=="distortion-map");
                    const auto imdUsage=sharedImd?sharedImd->used(job.id):nullptr;
                    timing(level+1,job.id,status,deepSeconds(taskStart),t,
                        paired?(sharedTone->acquisitionTask==job.id?"shared-tone-acquired":"shared-tone-reused"):gridPaired?(sharedGrid->acquisitionTask==job.id?"shared-grid-row-acquired":"shared-grid-row-reused"):imdUsage?"shared-imd-observations":"",
                        paired?sharedTone->acquisitionTask:gridPaired?sharedGrid->acquisitionTask:imdUsage?("acquired="+std::to_string(imdUsage->acquired)+";reused="+std::to_string(imdUsage->reused)):"",sineLibrary_.hits-hits,sineLibrary_.misses-misses);
                    if(verify)verify();
                    if(status=="complete")++analysisCompleted_;else ++analysisUnavailable_;
                    analysisRows_<<points_+1<<','<<level+1<<','<<deepDecimal(o_.levels[level])<<','<<job.id<<','<<status<<','
                        <<(status=="not_applicable_mono"?"":prefix+"analyses/"+levelName+"/"+job.id)<<','<<csvCell(job.options)<<'\n';
                    deepWrite(o_.folder/"analyses.csv",analysisRows_.str());
                    ++workUnits_;progress("Finished "+job.id);
                }
            }
        }
        deepWrite(o_.folder/"captures.csv",rows_.str());
        if(resumable_){
            progress("Committing setting checkpoint");
            deepWrite(dir/"checkpoint-captures.csv",rows_.str().substr(captureStart_));
            deepWrite(dir/"checkpoint-analyses.csv",analysisRows_.str().substr(analysisStart_));
            deepWrite(dir/"checkpoint-counts.txt",std::to_string(analysisCompleted_-completedStart_)+" "+std::to_string(analysisUnavailable_-unavailableStart_)+"\n");
            deepWrite(dir/"POINT_PENDING",marker(dir,points_+1));
            deepfs::rename(dir/"POINT_PENDING",dir/"POINT_COMPLETE");
        }
        timing(0,"setting-total","complete",deepSeconds(settingStart_));settingStart_=DeepClock::now();++points_;++workUnits_;progress("Setting saved");if(!parentProgress_)std::cout<<"deep_point="<<points_<<std::endl;
    }
    void finish(){
        if(points_!=o_.pointCount())throw std::runtime_error("Incomplete dataset");
        deepWrite(o_.folder/"COMPLETE","OPA behavioural dataset schema 3\n");
        ++workUnits_;progress("Complete");
        if(!parentProgress_)std::cout<<"deep_points="<<points_<<"\ndeep_analysis_completed="<<analysisCompleted_<<"\ndeep_analysis_unavailable="<<analysisUnavailable_<<"\ndeep_end=1\n";
    }
};
}

