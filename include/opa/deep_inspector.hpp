// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/deep_capture.hpp"
#include <map>
#include <set>
#include <tuple>
#include <limits>
namespace opa {
using InspectorRow=std::vector<std::string>;
struct InspectorTable{
    InspectorRow columns;
    std::vector<InspectorRow> rows;
    bool truncated=false;
    std::size_t column(const std::string& name)const{
        auto it=std::find(columns.begin(),columns.end(),name);
        if(it==columns.end())throw std::runtime_error("Missing CSV column: "+name);
        return static_cast<std::size_t>(it-columns.begin());
    }
    std::string get(const InspectorRow& row,const std::string& name,std::string fallback={})const{
        auto it=std::find(columns.begin(),columns.end(),name);return it==columns.end()?fallback:row.at(it-columns.begin());
    }
};
// Strict rectangular CSV including quoted embedded newlines. Metadata/indices
// are bounded and must be complete; large analysis tables may be previewed.
inline std::vector<InspectorRow> inspectorCsv(std::istream& in,std::size_t limit,std::size_t byteLimit,bool& truncated){
    std::vector<InspectorRow> rows;InspectorRow row;std::string cell;
    enum State{start,plain,quoted,closed};State state=start;
    std::size_t count=0;bool touched=false;
    auto finishCell=[&]{if(row.size()>=256)throw std::runtime_error("Too many CSV columns");row.push_back(std::move(cell));cell.clear();state=start;};
    auto finishRow=[&]{finishCell();rows.push_back(std::move(row));row.clear();touched=false;};
    char c;
    while(in.get(c)){
        if(++count>byteLimit){truncated=true;break;}
        touched=true;
        if(state==quoted){if(c=='"')state=closed;else cell+=c;}
        else if(state==closed&&c=='"'){cell+='"';state=quoted;}
        else if(c==','){finishCell();}
        else if(c=='\n'||c=='\r'){
            if(c=='\r'&&in.peek()=='\n'){in.get();++count;}
            finishRow();if(rows.size()>=limit){if(in.peek()!=EOF)truncated=true;break;}
        }else if(state==closed)throw std::runtime_error("Malformed quoted CSV");
        else if(c=='"'){if(state!=start)throw std::runtime_error("Malformed CSV quote");state=quoted;}
        else {state=plain;cell+=c;}
        if(cell.size()>65536)throw std::runtime_error("CSV cell exceeds inspector limit");
    }
    if(!truncated&&touched){if(state==quoted)throw std::runtime_error("Unterminated quoted CSV");finishRow();}
    if(in.bad())throw std::runtime_error("CSV read failed");
    return rows;
}
inline InspectorTable inspectorTable(std::istream& in,std::size_t maxRows=2000,std::size_t maxBytes=16*1024*1024,bool preview=true){
    InspectorTable t;auto rows=inspectorCsv(in,maxRows+1,maxBytes,t.truncated);
    if(rows.empty()||(!preview&&t.truncated))throw std::runtime_error("Missing or oversized CSV");
    t.columns=std::move(rows.front());std::set<std::string> names;
    for(auto& c:t.columns)if(c.empty()||!names.insert(c).second)throw std::runtime_error("Invalid CSV header");
    for(std::size_t i=1;i<rows.size();++i){if(rows[i].size()!=t.columns.size())throw std::runtime_error("CSV row width differs from header");t.rows.push_back(std::move(rows[i]));}
    return t;
}
inline std::size_t inspectorCount(const std::string& s,std::size_t max){
    auto n=deepNumber(s);if(n<0||n>max||n!=std::floor(n))throw std::runtime_error("Invalid dataset integer");return static_cast<std::size_t>(n);
}
inline bool inspectorInside(const deepfs::path& root,const deepfs::path& p){
    auto relative=p.lexically_relative(root);
    return !relative.empty()&&!relative.is_absolute()&&*relative.begin()!=".."&&relative!=".";
}
inline deepfs::path inspectorPath(const deepfs::path& root,const std::string& relative,bool directory=false){
    if(relative.empty()||relative.find_first_of("\\:\r\n\0")!=std::string::npos||relative.find('\0')!=std::string::npos)
        throw std::runtime_error("Invalid dataset path");
    auto part=deepfs::u8path(relative);if(part.is_absolute()||part.has_root_path())throw std::runtime_error("Absolute dataset path");
    auto full=root;
    for(auto& p:part){
        if(p=="."||p==".."||p.empty())throw std::runtime_error("Dataset path traversal");
        full/=p;auto st=deepfs::symlink_status(full);if(deepfs::is_symlink(st))throw std::runtime_error("Dataset symlink not supported");
    }
    if(!inspectorInside(root,deepfs::canonical(full)))throw std::runtime_error("Dataset path escapes root");
    if(directory?!deepfs::is_directory(full):!deepfs::is_regular_file(full))throw std::runtime_error("Missing dataset file or directory: "+relative);
    return full;
}
inline InspectorTable inspectorRead(const deepfs::path& root,const std::string& relative,bool preview=true,std::size_t maxRows=2000){
    std::ifstream in(inspectorPath(root,relative),std::ios::binary);
    if(!in)throw std::runtime_error("Cannot open dataset CSV");
    return inspectorTable(in,maxRows,16*1024*1024,preview);
}
inline void inspectorWav(const deepfs::path& file,std::size_t frames,std::size_t channels,std::size_t rate){
    std::ifstream in(file,std::ios::binary);std::array<unsigned char,56> h{};
    in.read(reinterpret_cast<char*>(h.data()),h.size());if(!in)throw std::runtime_error("Truncated WAV header");
    auto tag=[&](std::size_t i,const char* value){return std::equal(h.begin()+i,h.begin()+i+4,value);};
    auto u=[&](std::size_t i,unsigned n){std::uint32_t value=0;for(unsigned j=0;j<n;++j)value|=std::uint32_t(h[i+j])<<(j*8);return value;};
    auto bytes=4ull*frames*channels;
    if(!tag(0,"RIFF")||!tag(8,"WAVE")||!tag(12,"fmt ")||!tag(36,"fact")||!tag(48,"data")||u(16,4)!=16||u(20,2)!=3||
       u(22,2)!=channels||u(24,4)!=rate||u(28,4)!=rate*channels*4||u(32,2)!=channels*4||u(34,2)!=32||
       u(40,4)!=4||u(44,4)!=frames||u(52,4)!=bytes||u(4,4)!=48ull+bytes||deepfs::file_size(file)!=56ull+bytes)
        throw std::runtime_error("WAV format or length differs from index");
}
struct InspectorAnalysis{
    std::size_t point=0,level=0;std::string db,id,status,directory,arguments;
};
struct InspectorDataset{
    deepfs::path root;
    std::map<std::string,std::string> manifest;
    InspectorTable captures,analyses;
    std::vector<InspectorAnalysis> jobs;
    std::set<std::size_t> points;
    std::vector<std::string> issues;
    std::size_t schema=0,rate=0,block=0,expected=0,expectedPairs=0;
    bool completeMarker=false,checkpointed=false;
    std::string meta(const std::string& key)const{auto i=manifest.find(key);return i==manifest.end()?"":i->second;}
    bool structurallyComplete()const{return completeMarker&&issues.empty()&&points.size()==expected&&captures.rows.size()==expectedPairs;}
};
inline InspectorDataset inspectDataset(const deepfs::path& path){
    InspectorDataset d;d.root=deepfs::canonical(path);
    auto meta=inspectorRead(d.root,"manifest.csv",false,256);
    if(meta.columns!=InspectorRow{"field","value"})throw std::runtime_error("Not an OPA dataset manifest");
    for(auto& r:meta.rows)if(!d.manifest.emplace(r[0],r[1]).second)throw std::runtime_error("Duplicate manifest field");
    d.schema=inspectorCount(d.meta("schema_version"),4);
    d.rate=inspectorCount(d.meta("sample_rate"),192000);d.block=inspectorCount(d.meta("block_size"),65536);
    d.expected=inspectorCount(d.meta("expected_points"),32);
    d.expectedPairs=d.schema==1&&d.meta("expected_audio_pairs").empty()?d.expected*3:inspectorCount(d.meta("expected_audio_pairs"),192);
    if(d.schema<1||d.rate<8000||!d.block||!d.expected||!d.expectedPairs||d.meta("target_format").empty())throw std::runtime_error("Unsupported OPA dataset manifest");
    d.completeMarker=deepfs::exists(d.root/"COMPLETE");
    if(d.completeMarker){
        auto f=inspectorPath(d.root,"COMPLETE");auto marker=deepCheckpointRead(f,1024);
        if(marker!="OPA behavioural dataset schema "+std::to_string(d.schema)+"\n")
            d.issues.push_back("Unexpected COMPLETE marker contents");
    }
    d.checkpointed=d.meta("setting_checkpoints")=="fnv1a64_v1";
    d.captures=inspectorRead(d.root,"captures.csv",false,192);
    const auto& c=d.captures;
    for(auto& name:{"point","role","stimulus","input_wav","output_wav","channels","frames","preroll_frames","active_frames","latency_frames","parameter_file"})c.column(name);
    std::set<std::string> paths;std::set<std::tuple<std::size_t,std::size_t,std::string,std::string>> keys;
    for(const auto& row:c.rows){
        const auto p=inspectorCount(c.get(row,"point"),d.expected),l=inspectorCount(c.get(row,"level_index","1"),4);
        const auto frames=inspectorCount(c.get(row,"frames"),maxNullSamples),channels=inspectorCount(c.get(row,"channels"),2);
        const auto pre=inspectorCount(c.get(row,"preroll_frames"),frames),active=inspectorCount(c.get(row,"active_frames"),frames),delay=inspectorCount(c.get(row,"latency_frames"),frames);
        const auto role=c.get(row,"role"),stimulus=c.get(row,"stimulus");
        if(!p||!l||!channels||!frames||!active||pre+active>frames||delay>=frames||!keys.emplace(p,l,role,stimulus).second)
            throw std::runtime_error("Invalid or duplicate capture index row");
        d.points.insert(p);auto prefix="point-"+std::to_string(p)+"/";
        auto validate=[&](const std::string& field,const std::string& suffix){
            auto rel=c.get(row,field);
            if(!rel.starts_with(prefix)||!rel.ends_with(suffix)||!paths.insert(rel).second)throw std::runtime_error("Unexpected or duplicate WAV path");
            try{inspectorWav(inspectorPath(d.root,rel),frames,channels,d.rate);}catch(const std::exception& e){d.issues.push_back(rel+": "+e.what());}
        };
        validate("input_wav","-input.wav");validate("output_wav","-output.wav");
        auto input=c.get(row,"input_wav");if(c.get(row,"output_wav")!=input.substr(0,input.size()-10)+"-output.wav")
            throw std::runtime_error("Capture input/output stems differ");
        if(role!="training"&&role!="validation")throw std::runtime_error("Unknown capture role");
        auto params=c.get(row,"parameter_file");if(params!=prefix+"parameters.csv")throw std::runtime_error("Unexpected parameter file path");
        try{inspectorPath(d.root,params);auto state=c.get(row,"state_file");if(!state.empty()){if(!state.starts_with(prefix))throw std::runtime_error("Unexpected state path");inspectorPath(d.root,state);}}
        catch(const std::exception& e){d.issues.push_back(e.what());}
    }
    if(deepfs::exists(d.root/"analyses.csv")){
        d.analyses=inspectorRead(d.root,"analyses.csv",false,3200);const auto& a=d.analyses;
        std::set<std::tuple<std::size_t,std::size_t,std::string>> seen;
        for(auto& row:a.rows){
            InspectorAnalysis j{inspectorCount(a.get(row,"point"),d.expected),inspectorCount(a.get(row,"level_index","1"),4),a.get(row,"input_dbfs"),a.get(row,"analysis_id"),a.get(row,"status"),a.get(row,"relative_directory"),a.get(row,"arguments")};
            if(!j.point||!j.level||j.id.empty()||!seen.emplace(j.point,j.level,j.id).second)throw std::runtime_error("Invalid/duplicate analysis entry");
            if(j.status=="complete"){
                auto prefix="point-"+std::to_string(j.point)+"/analyses/";
                if(!j.directory.starts_with(prefix)||!j.directory.ends_with("/"+j.id))throw std::runtime_error("Unexpected analysis path");
                try{inspectorPath(d.root,j.directory+"/measurement.txt");}catch(const std::exception& e){d.issues.push_back(e.what());}
            }else if(j.status!="not_applicable_mono"&&j.status!="unavailable_imd")d.issues.push_back("Unrecognized analysis status: "+j.status);
            d.jobs.push_back(std::move(j));
        }
    }else if(!d.meta("expected_analysis_tasks").empty()&&d.meta("expected_analysis_tasks")!="0")d.issues.push_back("Missing analysis index");
    // If available, validate the exact per-setting planned excitation/job
    // identities instead of trusting only aggregate row totals.
    if(deepfs::exists(d.root/"excitation-plan.csv")){
        auto plan=inspectorRead(d.root,"excitation-plan.csv",false,192);
        std::set<std::tuple<std::size_t,std::string,std::string>> expected;
        for(auto& row:plan.rows){
            auto l=inspectorCount(plan.get(row,"level_index"),4);
            if(!l||!expected.emplace(l,plan.get(row,"role"),plan.get(row,"stimulus")).second)throw std::runtime_error("Invalid excitation plan");
        }
        if(expected.size()*d.expected!=d.expectedPairs)d.issues.push_back("Excitation plan disagrees with expected audio pairs");
        for(auto& [p,l,role,stimulus]:keys)if(!expected.contains({l,role,stimulus}))d.issues.push_back("Unplanned indexed excitation");
        if(d.completeMarker)for(std::size_t p=1;p<=d.expected;++p)for(auto& [l,role,stimulus]:expected)
            if(!keys.contains({p,l,role,stimulus}))d.issues.push_back("Missing planned excitation at point "+std::to_string(p));
    }
    if(deepfs::exists(d.root/"analysis-plan.csv")){
        auto plan=inspectorRead(d.root,"analysis-plan.csv",false,128);
        std::map<std::pair<std::size_t,std::string>,std::string> expected;
        for(auto& row:plan.rows){
            auto l=inspectorCount(plan.get(row,"level_index"),4);
            if(!l||!expected.emplace(std::pair{l,plan.get(row,"analysis_id")},plan.get(row,"arguments")).second)throw std::runtime_error("Invalid analysis plan");
        }
        std::set<std::tuple<std::size_t,std::size_t,std::string>> observed;
        for(auto& j:d.jobs){auto it=expected.find({j.level,j.id});
            if(it==expected.end()||it->second!=j.arguments)d.issues.push_back("Unplanned analysis or argument mismatch: "+j.id);
            observed.emplace(j.point,j.level,j.id);
        }
        if(d.completeMarker)for(std::size_t p=1;p<=d.expected;++p)for(auto& [key,args]:expected)
            if(!observed.contains({p,key.first,key.second}))d.issues.push_back("Missing planned analysis at point "+std::to_string(p)+": "+key.second);
    }
    if(d.completeMarker){
        if(d.captures.rows.size()!=d.expectedPairs||d.points.size()!=d.expected)d.issues.push_back("Completion marker disagrees with indexed captures/settings");
        auto e=d.meta("expected_analysis_tasks");if(!e.empty()&&d.jobs.size()!=inspectorCount(e,3200))d.issues.push_back("Completion marker disagrees with expected analyses");
    }
    return d;
}
inline std::vector<std::string> inspectorFiles(const InspectorDataset& d,std::size_t point){
    std::vector<std::string> result;
    auto optional=[&](const std::string& rel){try{inspectorPath(d.root,rel);result.push_back(rel);}catch(...){}};
    for(auto f:{"manifest.csv","parameter-plan.csv","excitation-plan.csv","analysis-plan.csv","captures.csv","analyses.csv","timings.csv"})optional(f);
    if(!point)return result;
    optional("point-"+std::to_string(point)+"/parameters.csv");
    for(auto& j:d.jobs)if(j.point==point&&j.status=="complete"){
        try{
            auto directory=inspectorPath(d.root,j.directory,true);
            std::vector<std::string> files;std::size_t scanned=0;
            for(auto& e:deepfs::directory_iterator(directory)){
                if(++scanned>1024||files.size()>=128)throw std::runtime_error("Too many analysis files");
                if(e.path().extension()==".csv"&&e.is_regular_file()&&!e.is_symlink()){
                    auto rel=checkpointPath(e.path().lexically_relative(d.root));inspectorPath(d.root,rel);files.push_back(rel);
                }
            }
            std::sort(files.begin(),files.end());result.insert(result.end(),files.begin(),files.end());
        }catch(...){}
    }
    return result;
}
// Explicit, potentially expensive validation; never rewrite source files.
inline std::string inspectorVerifyPoint(const InspectorDataset& d,std::size_t point){
    if(!d.checkpointed)return "Legacy/uncheckpointed setting: structural checks only";
    auto prefix="point-"+std::to_string(point);
    auto marker=inspectorPath(d.root,prefix+"/POINT_COMPLETE");
    auto identity=deepCheckpointRead(inspectorPath(d.root,"resume-identity.txt"),128);
    auto folder=inspectorPath(d.root,prefix,true);
    std::uint64_t bytes=0;std::size_t files=0;
    for(auto& e:deepfs::recursive_directory_iterator(folder)){
        if(++files>10000||e.is_symlink()||!inspectorInside(d.root,deepfs::canonical(e.path())))throw std::runtime_error("Invalid checkpoint contents");
        if(e.is_regular_file()){auto n=e.file_size();if(n>deepAudioBudget+deepAnalysisBudget-bytes)throw std::runtime_error("Checkpoint exceeds size limit");bytes+=n;}
    }
    if(deepCheckpointRead(marker,1024)!=identity+std::to_string(point)+"\n"+deepTreeFingerprint(folder,true)+"\n")throw std::runtime_error("Setting checkpoint fingerprint mismatch");
    auto checkRows=[&](const InspectorTable& table,const std::string& file){
        auto raw=deepCheckpointRead(inspectorPath(d.root,prefix+"/"+file));std::istringstream in(raw);bool truncated=false;
        auto local=inspectorCsv(in,3200,1024*1024,truncated);std::vector<InspectorRow> global;
        if(!table.columns.empty())for(auto& r:table.rows)if(table.get(r,"point")==std::to_string(point))global.push_back(r);
        if(truncated||local!=global)throw std::runtime_error("Checkpoint rows disagree with global index");
    };
    checkRows(inspectorRead(d.root,"captures.csv",false,192),"checkpoint-captures.csv");checkRows(inspectorRead(d.root,"analyses.csv",false,3200),"checkpoint-analyses.csv");
    return "Point "+std::to_string(point)+": fingerprint and index rows verified";
}
struct InspectorComparison {InspectorTable table;std::string note;};
inline InspectorComparison inspectorCompare(const InspectorDataset& a,const InspectorDataset& b,const std::string& selected){
    if(!a.structurallyComplete()||!b.structurallyComplete())throw std::runtime_error("Comparison needs two structurally complete datasets");
    if(a.schema==4||b.schema==4||a.meta("plugin_identifier").empty()||a.meta("plugin_identifier")!=b.meta("plugin_identifier")||
       a.meta("target_format")!=b.meta("target_format")||a.rate!=b.rate||a.block!=b.block||
       a.meta("parameter_id")!=b.meta("parameter_id")||a.meta("second_parameter_id")!=b.meta("second_parameter_id"))
        throw std::runtime_error("Different/unsupported target, parameter axes, sample rate or block size");
    const InspectorAnalysis* ja=nullptr;std::string filename;
    for(auto& j:a.jobs)if(j.status=="complete"&&selected.starts_with(j.directory+"/")){
        auto name=selected.substr(j.directory.size()+1);
        if(name.find('/')==std::string::npos){ja=&j;filename=name;break;}
    }
    if(!ja)throw std::runtime_error("Select an analysis measurement CSV in capture A");
    struct Rule{std::string metric,validity;std::vector<std::string> keys;};
    const std::map<std::string,Rule> rules{
        {"point.csv",{"magnitude_db","",{"frequency_hz"}}},
        {"harmonic.csv",{"peak_dbfs","",{"order","frequency_hz"}}},
        {"static_compressor_point.csv",{"output_fundamental_dbfs","settled",{"direction_1_up_2_down","input_peak_dbfs"}}},
        {"effective_compression_ratio.csv",{"effective_ratio_or_zero","ratio_valid",{"input_low_dbfs","input_high_dbfs"}}},
        {"effective_compression_regression.csv",{"effective_ratio_or_zero","ratio_valid",{"input_dbfs","window_low_dbfs","window_high_dbfs","window_point_count"}}},
        {"frequency_sweep.csv",{"fundamental_gain_db","carrier_valid",{"channel","actual_frequency_hz"}}},
        {"distortion_map_cell.csv",{"fundamental_gain_db","carrier_valid",{"channel","input_peak_dbfs","actual_frequency_hz"}}},
        {"dynamic_sample.csv",{"gain_db","",{"time_ms","segment","input_fundamental_dbfs"}}},
        {"stereo_point.csv",{"magnitude_db","",{"path_index","frequency_hz"}}}
    };
    auto rule=rules.find(filename);if(rule==rules.end())throw std::runtime_error("This table has no defined comparison metric yet");
    auto parameterIdentity=[](const InspectorDataset& d,std::size_t p){
        auto table=inspectorRead(d.root,"point-"+std::to_string(p)+"/parameters.csv",false,8192);
        std::map<std::string,std::pair<std::string,double>> values;
        for(auto& row:table.rows)if(!values.emplace(table.get(row,"id"),std::pair{table.get(row,"name"),deepNumber(table.get(row,"value"))}).second)throw std::runtime_error("Duplicate parameter readback");
        return values;
    };
    auto values=parameterIdentity(a,ja->point);
    const InspectorAnalysis* jb=nullptr;
    for(auto& j:b.jobs)if(j.status=="complete"&&j.id==ja->id&&j.level==ja->level&&j.db==ja->db&&j.arguments==ja->arguments&&parameterIdentity(b,j.point)==values){
        if(jb)throw std::runtime_error("Ambiguous matching setting in capture B");jb=&j;
    }
    if(!jb)throw std::runtime_error("No matching setting, analysis arguments and level in capture B");
    auto va=inspectorVerifyPoint(a,ja->point),vb=inspectorVerifyPoint(b,jb->point);
    auto x=inspectorRead(a.root,selected,false,100000),y=inspectorRead(b.root,jb->directory+"/"+filename,false,100000);
    if(x.columns!=y.columns||x.rows.empty()||y.rows.empty())throw std::runtime_error("Measurement columns differ or table is empty");
    auto key=[&](const InspectorTable& t,const InspectorRow& r){std::vector<double> k;for(auto& f:rule->second.keys)k.push_back(deepNumber(t.get(r,f)));return k;};
    std::map<std::vector<double>,const InspectorRow*> ym;
    for(auto& r:y.rows)if(!ym.emplace(key(y,r),&r).second)throw std::runtime_error("Duplicate comparison coordinate");
    InspectorComparison output;output.table.columns=rule->second.keys;
    const auto metric=rule->second.metric;
    output.table.columns.insert(output.table.columns.end(),{"A_"+metric,"B_"+metric,"B_minus_A","valid_both","A_point","B_point","analysis_id","A_opa_version","B_opa_version","A_checkpointed","B_checkpointed"});
    std::set<std::vector<double>> matched;
    for(auto& r:x.rows){
        auto k=key(x,r);auto it=ym.find(k);
        if(it==ym.end()||!matched.insert(k).second)throw std::runtime_error("Measurement axes differ or contain duplicates");
        auto& other=*it->second;InspectorRow out;for(auto& f:rule->second.keys)out.push_back(x.get(r,f));
        const auto v=x.get(r,metric),w=y.get(other,metric);
        bool valid=rule->second.validity.empty()||(x.get(r,rule->second.validity)=="1"&&y.get(other,rule->second.validity)=="1");
        out.insert(out.end(),{v,w,valid?deepDecimal(deepNumber(w)-deepNumber(v)):"",valid?"1":"0",std::to_string(ja->point),std::to_string(jb->point),ja->id,a.meta("application_version"),b.meta("application_version"),a.checkpointed?"1":"0",b.checkpointed?"1":"0"});output.table.rows.push_back(std::move(out));
    }
    if(matched.size()!=ym.size())throw std::runtime_error("Measurement axes differ");
    output.note="A point "+std::to_string(ja->point)+" vs B point "+std::to_string(jb->point)+"; "+metric+"; "+va+"; "+vb+"; no interpolation or gain matching. OPA versions "+a.meta("application_version")+" / "+b.meta("application_version")+". State bytes and external resources not asserted equal.";
    return output;
}
}
