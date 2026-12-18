// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/deep_capture.hpp"
namespace opa {
// Shared parser for GUI preflight and both offline adapters. Every matrix cell
// is a normal independent, checkpointed dataset with one actual processing rate
// and one exact fixed control value, in addition to the two usual sweep axes.
struct DeepMatrixPlan {
    deepfs::path root,resumeRoot;
    std::vector<std::string> resumeRequest;
    bool matrix=false;
    std::vector<DeepOptions> children;
    int points()const{int n=0;for(auto& o:children)n+=static_cast<int>(o.pointCount());return n;}
    int units()const{int n=1;for(auto& o:children)n+=deepWorkUnits(o)-1;return n;}
    int analyses()const{int n=0;for(auto& o:children)n+=static_cast<int>(o.pointCount()*o.testsPerPoint());return n;}
    int pairs()const{int n=0;for(auto& o:children)n+=static_cast<int>(o.pointCount()*o.levels.size()*(o.training.size()+1));return n;}
    std::size_t cells()const{std::size_t n=0;for(auto& o:children)n+=o.pointCount()*o.gridCellsPerPoint();return n;}
    double staticSeconds()const{double n=0;for(auto& o:children)n+=o.pointCount()*o.staticAudioSecondsPerPoint();return n;}
};
inline DeepMatrixPlan parseDeepMatrix(const std::vector<std::string>& args){
    if(args.size()<8)throw std::invalid_argument("Incomplete Deep Capture plan");
    DeepMatrixPlan plan;plan.root=deepfs::u8path(args[5]);
    std::vector<std::string> base(args.begin(),args.begin()+8);
    plan.resumeRequest=base;plan.resumeRequest[5]="OPA-resume-destination";
    bool stateSeen=false;
    std::vector<double> rates,modes;std::string modeId;
    std::optional<std::pair<double,double>> reference;
    for(std::size_t i=8;i<args.size();){
        auto start=i;auto flag=args[i++];
        if(flag=="--sample-rates"){
            if(i>=args.size()||!rates.empty())throw std::invalid_argument("Invalid sample rate list");
            rates=deepValues(args[i++],6);
            for(auto r:rates)if(r!=44100&&r!=48000&&r!=88200&&r!=96000&&r!=176400&&r!=192000)throw std::invalid_argument("Matrix rates: 44100,48000,88200,96000,176400,192000");
        }else if(flag=="--oversampling-axis"){
            if(i+1>=args.size()||!modeId.empty())throw std::invalid_argument("Invalid oversampling axis");
            modeId=args[i++];deepId(modeId);modes=deepValues(args[i++],16);
        }else if(flag=="--reference-transients"){
            if(i+1>=args.size()||reference)throw std::invalid_argument("Invalid reference condition");
            auto r=deepNumber(args[i++]),v=deepNumber(args[i++]);reference={{r,v}};
        }else{
            // Copy each complete ordinary argument group, not a token that
            // could be interpreted as a matrix flag inside a path/value.
            base.push_back(flag);
            int n=flag=="--param"||flag=="--axis"||flag=="--oversampling-mode"?2:
                flag=="--static-observation"?7:flag=="--step-observation"?6:flag=="--ramp-observation"?5:
                flag=="--state"||flag=="--stimulus-cache"||flag=="--resume"||flag=="--levels"||flag=="--training"||flag=="--seconds"||flag=="--density"||flag=="--tests"||flag=="--analysis"?1:0;
            if(i+static_cast<std::size_t>(n)>args.size())throw std::invalid_argument("Incomplete capture option");
            for(int j=0;j<n;++j)base.push_back(args[i++]);
        }
        if(flag=="--state")stateSeen=true;
        if(flag!="--state"&&flag!="--stimulus-cache"&&flag!="--resume")plan.resumeRequest.insert(plan.resumeRequest.end(),args.begin()+start,args.begin()+i);
    }
    plan.matrix=!rates.empty()||!modes.empty();
    if(!plan.matrix){
        if(reference)throw std::invalid_argument("Reference requires a matrix with explicit oversampling axis");
        plan.children.push_back(parseDeepOptions(base));return plan;
    }
    if(plan.root.empty())throw std::invalid_argument("Missing matrix destination");
    if(std::find(base.begin()+8,base.end(),"--oversampling-mode")!=base.end())throw std::invalid_argument("Matrix cannot combine a separate fixed mode option");
    auto resume=std::find(base.begin()+8,base.end(),"--resume");
    if(resume!=base.end()){
        plan.resumeRoot=deepfs::u8path(*(resume+1));base.erase(resume,resume+2);
        auto source=deepfs::canonical(plan.resumeRoot),destination=deepfs::weakly_canonical(plan.root);
        if(source==destination||source.parent_path()!=destination.parent_path()||deepfs::exists(source/"COMPLETE")||
           !deepfs::is_regular_file(source/"matrix-plan.csv")||
           deepCheckpointRead(source/"resume-request.txt",65536)!=deepRequestText(plan.resumeRequest,stateSeen))
            throw std::runtime_error("Matrix recovery plan or destination differs");
    }
    if(rates.empty())rates={deepNumber(base[0])};
    if(modes.empty())modes={0};
    if(reference&&(modeId.empty()||std::find(rates.begin(),rates.end(),reference->first)==rates.end()||
       std::find(modes.begin(),modes.end(),reference->second)==modes.end()))throw std::invalid_argument("Reference rate and mode must be in the selected matrix");
    std::size_t ordinal=0;
    for(double rate:rates)for(double mode:modes){
        auto child=base;child[0]=deepDecimal(rate);
        auto name="condition-"+std::to_string(++ordinal)+"-"+deepDecimal(rate)+"Hz";
        child[5]=deepUtf8(plan.root/name);
        if(!modeId.empty())child.insert(child.end(),{"--oversampling-mode",modeId,deepDecimal(mode)});
        auto parsed=parseDeepOptions(child);
        if(reference&&rate==reference->first&&mode==reference->second){
            if(parsed.analysis!="custom"||std::find(parsed.selectedTests.begin(),parsed.selectedTests.end(),"transient-history")==parsed.selectedTests.end())
                throw std::invalid_argument("Reference supplement requires selected transient history test");
            // Remove other selected tests and their custom observation arguments,
            // but retain raw/verification signals, all controls and exact rate.
            std::vector<std::string> reduced(child.begin(),child.begin()+8);
            for(std::size_t i=8;i<child.size();){
                const auto flag=child[i++];
                if(flag=="--tests"){++i;reduced.insert(reduced.end(),{"--tests","transient-history"});continue;}
                if(flag=="--static-observation"){i+=7;continue;}
                if(flag=="--step-observation"){i+=6;continue;}
                if(flag=="--ramp-observation"){i+=5;continue;}
                reduced.push_back(flag);
                int n=flag=="--param"||flag=="--axis"||flag=="--oversampling-mode"?2:
                    flag=="--state"||flag=="--stimulus-cache"||flag=="--levels"||flag=="--training"||flag=="--seconds"||flag=="--density"||flag=="--analysis"?1:0;
                for(int j=0;j<n;++j)reduced.push_back(child[i++]);
            }
            parsed=parseDeepOptions(reduced);
        }
        if(!plan.resumeRoot.empty()){
            auto previous=plan.resumeRoot/parsed.folder.filename();
            if(deepfs::exists(previous)){
                if(!deepfs::is_directory(previous)||deepfs::is_symlink(deepfs::symlink_status(previous)))throw std::runtime_error("Invalid matrix child checkpoint");
                // If a child was interrupted before its identity was committed,
                // it has no reusable measurements; rerun it from the frozen base.
                if(deepfs::is_regular_file(previous/"resume-identity.txt")){
                    parsed.resume=previous;parsed.matrixChildResume=true;
                }else{
                    for(auto& entry:deepfs::directory_iterator(previous))
                        if(entry.is_directory()&&deepfs::exists(entry.path()/"POINT_COMPLETE"))throw std::runtime_error("Matrix child checkpoint identity missing");
                    if(deepfs::exists(previous/"COMPLETE"))throw std::runtime_error("Completed matrix child identity missing");
                }
            }
        }
        plan.children.push_back(std::move(parsed));
    }
    return plan;
}
inline std::string deepMatrixIdentity(const DeepMatrixPlan& plan,const std::string& format,const std::string& path,unsigned index,const std::string& identifier,const std::string& version,const std::string& executionMode){
    if(!plan.matrix)return {};
    DeepFingerprint hash;hash.field(format);hash.field(path);hash.field(std::to_string(index));hash.field(identifier);hash.field(version);hash.field(executionMode);
    hash.field(deepTreeFingerprint(deepfs::canonical(deepfs::u8path(path))));
    const auto& state=plan.children.front().state;if(!state.empty())hash.field(deepTreeFingerprint(state));
    hash.field(deepRequestText(plan.resumeRequest,!state.empty()));
    return hash.hex();
}
class DeepMatrixRun {
    const DeepMatrixPlan& plan_;
    int points_=0,units_=0,lastPoints_=0;
    std::size_t completed_=0,unavailable_=0,next_=0;
    std::ostringstream rows_;
public:
    explicit DeepMatrixRun(DeepMatrixPlan& plan,const std::string& identity):plan_(plan){
        if(!plan_.matrix)return;
        if(identity.empty())throw std::runtime_error("Missing matrix identity");
        if(!plan.resumeRoot.empty()&&deepCheckpointRead(plan.resumeRoot/"matrix-identity.txt",128)!=identity+"\n")throw std::runtime_error("Matrix target, state or application version differs");
        // Conservative stereo WAV estimate, before creating any output. Actual
        // per-child byte limits and free-space checks remain authoritative.
        long double estimate=0;
        for(auto& o:plan.children){
            estimate+=(std::ceil(o.settings.spec.sampleRate*(o.seconds+1.25))+o.settings.spec.blockSize)*16.L*o.pointCount()*o.levels.size()*(o.training.size()+1);
            if(std::find(o.selectedTests.begin(),o.selectedTests.end(),"transient-history")!=o.selectedTests.end())
                estimate+=9.L*o.settings.spec.sampleRate*32.L*o.pointCount()*(o.repeatFixed?o.levels.size():1);
        }
        auto parent=plan.root.has_parent_path()?plan.root.parent_path():deepfs::current_path();
        if(estimate>deepfs::space(parent).available)throw std::runtime_error("Insufficient disk space for nominal matrix WAVs");
        if(!deepfs::create_directory(plan_.root))throw std::runtime_error("Cannot create matrix directory");
        // Freeze the common base state once, so later conditions cannot
        // observe a state file modified externally during the capture.
        if(!plan.children.front().state.empty()){
            auto source=plan.children.front().state,copy=plan.root/"resume-base.state";
            auto fingerprint=deepTreeFingerprint(source);
            deepfs::copy_file(source,copy);
            if(deepTreeFingerprint(copy)!=fingerprint)throw std::runtime_error("Matrix base state copy mismatch");
            for(auto& o:plan.children)o.state=copy;
        }
        rows_.imbue(std::locale::classic());rows_<<"condition,directory,sample_rate_hz,oversampling_parameter_id,oversampling_requested_value,points,expected_analyses,selected_tests,extended_bandwidth,status\n";
        for(std::size_t i=0;i<plan_.children.size();++i){
            auto& o=plan_.children[i];std::string tests;for(auto& id:o.selectedTests){if(!tests.empty())tests+=",";tests+=id;}
            rows_<<i+1<<','<<csvCell(deepUtf8(o.folder.filename()))<<','<<o.settings.spec.sampleRate<<','<<csvCell(o.oversamplingParameter)<<','<<(o.oversamplingParameter=="-"?"":deepDecimal(o.oversamplingValue))<<','<<o.pointCount()<<','<<o.pointCount()*o.testsPerPoint()<<','<<csvCell(tests)<<','<<(o.extendedBandwidth?"1":"0")<<",planned\n";
        }
        deepWrite(plan_.root/"matrix-plan.csv",rows_.str());
        deepWrite(plan_.root/"matrix-identity.txt",identity+"\n");
        deepWrite(plan_.root/"resume-request.txt",deepRequestText(plan_.resumeRequest,!plan_.children.front().state.empty()));
        deepWrite(plan_.root/"matrix-completed.csv","condition,directory,completed_analyses,unavailable_analyses\n");
        deepReportProgress(plan_.root,{0,0,"Preparing matrix"});
    }
    std::function<void(const DeepProgress&)> callback(std::size_t index){
        if(!plan_.matrix)return {};
        if(index!=next_)throw std::runtime_error("Unexpected matrix condition");
        auto label=std::to_string(index+1)+"/"+std::to_string(plan_.children.size())+" "+deepDecimal(plan_.children[index].settings.spec.sampleRate)+" Hz";
        const auto& o=plan_.children[index];if(o.oversamplingParameter!="-")label+=" mode "+deepDecimal(o.oversamplingValue);
        return [this,index,label](const DeepProgress& p){
            auto cells=deepWorkUnits(plan_.children[index])-1;
            auto totalPoints=points_+p.points;
            deepReportProgress(plan_.root,{totalPoints,units_+std::min(p.units,cells),label+" | "+p.phase,p.cellDone,p.cellTotal});
            if(totalPoints>lastPoints_){lastPoints_=totalPoints;std::cout<<"deep_point="<<totalPoints<<std::endl;}
        };
    }
    void childFinished(const DeepDataset& ds,std::size_t index){
        if(!plan_.matrix)return;
        const auto& o=plan_.children.at(index);
        if(index!=next_||ds.completedPoints()!=o.pointCount()||!deepfs::is_regular_file(o.folder/"COMPLETE"))throw std::runtime_error("Incomplete matrix condition");
        std::ofstream out(plan_.root/"matrix-completed.csv",std::ios::binary|std::ios::app);
        out<<index+1<<','<<csvCell(deepUtf8(o.folder.filename()))<<','<<ds.completedAnalyses()<<','<<ds.unavailableAnalyses()<<'\n';
        out.close();if(!out)throw std::runtime_error("Cannot record matrix completion");
        points_+=static_cast<int>(o.pointCount());units_+=deepWorkUnits(o)-1;
        completed_+=ds.completedAnalyses();unavailable_+=ds.unavailableAnalyses();++next_;
    }
    void finish(){
        if(!plan_.matrix)return;
        if(next_!=plan_.children.size()||points_!=plan_.points())throw std::runtime_error("Incomplete matrix");
        deepWrite(plan_.root/"COMPLETE","OPA capture matrix schema 1\n");
        deepReportProgress(plan_.root,{points_,plan_.units(),"Complete"});
        std::cout<<"deep_points="<<points_<<"\ndeep_analysis_completed="<<completed_<<"\ndeep_analysis_unavailable="<<unavailable_<<"\ndeep_end=1\n";
    }
};
}
