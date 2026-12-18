// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include "opa/null_test.hpp"
#include "opa/deep_timing.hpp"
#include "opa/transient_history.hpp"
#include <bit>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <cstdint>
#include <optional>
#include <map>
#include <set>
namespace opa {
struct DeepAnalysisTask{
    std::string id,marker;
    ProbeSettings settings;
    bool linear=false,stereoOnly=false;
    std::string options;
    bool staticWithRamp=true; // historical combined full-suite analysis
    bool adaptiveFrequency=false,settingScoped=false,foldedCandidates=false;
    StaticObservation staticObservation;
    double dynamicsTolerance=.1;
};
inline std::string deepDecimal(double v){
    std::ostringstream s;s.imbue(std::locale::classic());s<<std::setprecision(17)<<v;return s.str();
}
inline std::vector<DeepAnalysisTask> deepAnalysisPlan(const ProbeSettings& base,double db,const std::string& profile,const std::string& density="standard",bool extendedBandwidth=false){
    if(density!="standard"&&density!="compact"&&density!="fine"&&density!="adaptive")throw std::invalid_argument("Unknown capture grid density");
    if(profile=="none")return {};
    if(profile!="core"&&profile!="full")throw std::invalid_argument("Unknown analysis profile");
    // Explicit preset resolution, not dependent on the currently displayed tab.
    auto n=std::clamp<std::size_t>(std::bit_floor(base.fftSize),16384,65536);
    auto rate=base.spec.sampleRate;
    auto hi=deepDecimal(std::min(extendedBandwidth?40000.:20000.,rate*.45));
    if(!extendedBandwidth)hi=deepDecimal(std::min(20000.,rate*.4));
    auto harmonicHi=deepDecimal(extendedBandwidth?std::min(40000.,rate*.45):std::min(10000.,rate*.2));
    auto tone=deepDecimal(std::clamp(base.frequency,20.,rate/8.));
    auto imdHi=deepDecimal(std::min(7000.,rate*.35));
    std::vector<DeepAnalysisTask> jobs;
    auto add=[&](std::string id,std::string marker,std::vector<std::string> mode={},bool linear=false,bool stereo=false){
        std::vector<std::string> args{deepDecimal(rate),std::to_string(base.spec.blockSize),std::to_string(n),deepDecimal(db),tone};
        args.insert(args.end(),mode.begin(),mode.end());
        std::string opts;for(auto& a:args){if(!opts.empty())opts+=' ';opts+=a;}
        jobs.push_back({std::move(id),std::move(marker),parseSettings(args),linear,stereo,std::move(opts)});
    };
    add("linear","response_end",{},true);
    add("harmonic","tone_end");
    add("stereo","stereo_end",{"stereo"},false,true);
    add("imd","imd_end",{"imd","60",imdHi,"4"});
    add("hammerstein","hammerstein_end",{"hammerstein"});
    add("dynamics-step","dynamic_capture_end",{"dynamics-step","-36","-6","0.5","1","3","0"});
    add("noise-silent","noise_end",{"noise","0","8","0","0.25"});
    add("reverb","reverb_end",{"reverb","1","0","0.25"});
    if(profile=="full"){
        const auto freqDiv=density=="compact"?"1":density=="fine"?"6":"3";
        const auto mapDiv=density=="compact"?"1":density=="fine"?"4":"2";
        const auto imdDiv=density=="compact"?"1":density=="fine"?"3":"2";
        const auto levelStep=density=="fine"?"10":"20";
        add("linear-broadband","response_end",{"broadband"},true);
        add("stereo-broadband","stereo_end",{"stereo-broadband"},false,true);
        add("aliasing","alias_end",{"aliasing"});
        if(extendedBandwidth){
            auto& job=jobs.back();auto aliasHz=std::min(17000.,rate*.39);
            std::vector<std::string> args{deepDecimal(rate),std::to_string(base.spec.blockSize),std::to_string(n),deepDecimal(db),deepDecimal(aliasHz),"aliasing"};
            job.settings=parseSettings(args);job.options.clear();for(auto& arg:args){if(!job.options.empty())job.options+=' ';job.options+=arg;}
        }
        add("scope","scope_end",{"scope","0","4","0"});
        add("level-sweep","sweep_end",{"sweep"});
        add("frequency-sweep","frequency_sweep_end",{"frequency-sweep","100",harmonicHi,freqDiv,"0"});
        jobs.back().foldedCandidates=extendedBandwidth;
        add("distortion-map","distortion_map_end",{"distortion-map","100",harmonicHi,mapDiv,"-60","0",levelStep,"0"});
        add("imd-level","imd_end",{"imd-sweep","60",imdHi,"4","0","250","2000","2","10",levelStep});
        add("imd-frequency","imd_end",{"imd-frequency-sweep","60",imdHi,"4","2","250","2000",imdDiv,"10","20"});
        add("imd-map","imd_end",{"imd-map","60",imdHi,"4","2","250","2000",imdDiv,"10",levelStep});
        add("imd-pair-map","imd_end",{"imd-pair-map","0","0","4","4","250","2000",imdDiv,"10","20"});
        add("dynamics-ramp","dynamic_capture_end",{"dynamics-ramp","-60","0","0.25","1","1","0"});
        add("noise-driven","noise_end",{"noise","1","8","0","0.25"});
        add("noise-level","noise_end",{"noise","2","4","0","0.25"});
        add("spectrogram","spectrogram_end",{"spectrogram","20",hi,"1","1024","2","0","1"});
        add("reverb-stereo","reverb_end",{"reverb","1","6","0.25"},false,true);
    }
    return jobs;
}
inline std::string deepStaticObservationText(const StaticObservation& o){
    return deepDecimal(o.low)+" "+deepDecimal(o.high)+" "+deepDecimal(o.step)+" "+deepDecimal(o.minSeconds)+" "+deepDecimal(o.maxSeconds)+" "+deepDecimal(o.tolerance)+" "+(o.adaptive?"adaptive":"fixed");
}
struct DeepDynamicObservation{
    double low,high,baseline,hold,release,tolerance=.1;
};
inline std::string deepDynamicObservationText(const DeepDynamicObservation& d){
    return deepDecimal(d.low)+" "+deepDecimal(d.high)+" "+deepDecimal(d.baseline)+" "+deepDecimal(d.hold)+" "+deepDecimal(d.release)+" "+deepDecimal(d.tolerance);
}
// Individual analysis IDs are stable and shared by CLI, UI and manifest.
inline std::vector<DeepAnalysisTask> deepAnalysisCatalogue(const ProbeSettings& base,double db,const std::string& density="standard",bool extendedBandwidth=false){
    auto tasks=deepAnalysisPlan(base,db,"full",density,extendedBandwidth);
    if(density=="adaptive")for(auto& task:tasks)if(task.id=="frequency-sweep")task.adaptiveFrequency=true;
    auto ramp=std::find_if(tasks.begin(),tasks.end(),[](auto& task){return task.id=="dynamics-ramp";});
    if(ramp!=tasks.end()){
        ramp->staticWithRamp=false;
        auto stat=*ramp;stat.id="static-compression";stat.marker="static_compressor_end";
        auto history=stat;history.id="transient-history";history.marker="transient_history_end";
        history.options=deepDecimal(base.spec.sampleRate)+" "+std::to_string(base.spec.blockSize)+" transient-history-v1";
        history.settings.dynamicsRamp=false;
        tasks.push_back(std::move(stat));tasks.push_back(std::move(history));
    }
    return tasks;
}
inline std::vector<std::string> deepAnalysisIds(){
    std::vector<std::string> ids;
    for(const auto& task:deepAnalysisCatalogue(ProbeSettings{},-18))ids.push_back(task.id);
    return ids;
}
inline std::vector<DeepAnalysisTask> deepSelectedAnalysisPlan(const ProbeSettings& base,double db,const std::vector<std::string>& ids,const std::string& density="standard",bool extendedBandwidth=false){
    auto all=deepAnalysisCatalogue(base,db,density,extendedBandwidth);
    std::vector<DeepAnalysisTask> selected;
    for(const auto& id:ids){
        auto it=std::find_if(all.begin(),all.end(),[&](const auto& task){return task.id==id;});
        if(it==all.end()||std::any_of(selected.begin(),selected.end(),[&](const auto& task){return task.id==id;}))
            throw std::invalid_argument("Unknown or duplicate analysis: "+id);
        selected.push_back(*it);
    }
    return selected;
}
// These jobs use their own absolute levels or silence, not the selected raw input level.
// Keep repeated measurements available explicitly for repeatability studies.
inline bool deepFixedRangeTest(const std::string& id){
    return id=="transient-history"||id=="static-compression"||id=="dynamics-ramp"||id=="dynamics-step"||
           id=="level-sweep"||id=="distortion-map"||id=="imd-level"||id=="imd-map"||
           id=="noise-level"||id=="noise-silent";
}
// Exact grid cell count, or upper bound for explicitly adaptive sweep.
inline std::size_t deepGridCells(const DeepAnalysisTask& job){
    const auto& s=job.settings;
    if(job.id=="transient-history")return 2;
    if(job.id=="static-compression"||(job.id=="dynamics-ramp"&&job.staticWithRamp))return 2*staticObservationCount(job.staticObservation);
    if(job.adaptiveFrequency)return 96;
    if(s.sweep)return 13;
    if(s.frequencySweep)return harmonicFrequencyBins(s.spec,s.fftSize,s.frequencyStart,s.frequencyStop,s.frequencyDivisions).size();
    if(s.distortionMap)return harmonicFrequencyBins(s.spec,s.fftSize,s.frequencyStart,s.frequencyStop,s.frequencyDivisions).size()*static_cast<std::size_t>((s.mapHigh-s.mapLow)/s.mapStep+1);
    if(s.imdSweep||s.imdFrequencySweep||s.imdMap||s.imdPairMap)return ImdSweepJob(s).size();
    return 0;
}
inline constexpr std::uint64_t deepAnalysisBudget=2ull*1024*1024*1024;
inline void deepAnalysisWrite(const std::filesystem::path& file,const std::string& contents,std::uint64_t& used){
    if(contents.size()>deepAnalysisBudget-used)throw std::runtime_error("2 GiB analysis export budget reached");
    if(std::filesystem::space(file.parent_path()).available<contents.size()+1024*1024)throw std::runtime_error("Insufficient free space for analysis");
    std::ofstream out(file,std::ios::binary|std::ios::trunc);
    out.write(contents.data(),static_cast<std::streamsize>(contents.size()));out.close();
    if(!out)throw std::runtime_error("Cannot write analysis result");
    used+=contents.size();
}
inline bool deepHasMarker(const std::string& text,const std::string& marker){
    std::istringstream in(text);std::string line;while(std::getline(in,line))if(line==marker+"=1")return true;return false;
}
// Pair only the two catalogue modes with the exact same acquisition arguments.
inline bool deepShareTone(const std::vector<DeepAnalysisTask>& jobs){
    auto h=std::find_if(jobs.begin(),jobs.end(),[](auto& j){return j.id=="harmonic";});
    auto a=std::find_if(jobs.begin(),jobs.end(),[](auto& j){return j.id=="aliasing";});
    if(h==jobs.end()||a==jobs.end())return false;
    const auto& x=h->settings;const auto& y=a->settings;
    return !h->linear&&!a->linear&&!x.aliasing&&y.aliasing&&
        h->options+" aliasing"==a->options&&x.spec.sampleRate==y.spec.sampleRate&&
        x.spec.blockSize==y.spec.blockSize&&x.fftSize==y.fftSize&&
        x.frequency==y.frequency&&x.peak==y.peak;
}
// Lifetime is exactly one setting and selected input level. Shared results are
// multiple views of one observation, not independent repeatability measurements.
struct DeepSharedTone{
    std::optional<AliasResult> result;
    std::string acquisitionTask;
    std::set<std::string> tasks{"harmonic","aliasing"};
    double sweepPeak=0;
    bool includes(const std::string& task)const{return tasks.contains(task);}
    const AliasResult& observe(Processor& p,const DeepAnalysisTask& job,double peak){
        if(!result){
            auto& s=job.settings;
            if(includes("aliasing"))result=measureAliasing(p,s.spec,s.frequency,peak,s.fftSize);
            else{AliasResult a;a.measured=measureHarmonics(p,s.spec,s.frequency,peak,s.fftSize);result=std::move(a);}
            acquisitionTask=job.id;
        }
        return *result;
    }
};
inline std::optional<DeepSharedTone> deepTonePlan(const std::vector<DeepAnalysisTask>& jobs,bool repeatFixed=false){
    DeepSharedTone plan;plan.tasks.clear();
    const bool pair=deepShareTone(jobs);
    if(pair){plan.tasks.insert("harmonic");plan.tasks.insert("aliasing");}
    if(!repeatFixed){
        auto sweep=std::find_if(jobs.begin(),jobs.end(),[](auto& j){return j.id=="level-sweep"&&j.settings.sweep&&!j.linear;});
        if(sweep!=jobs.end()){
            for(auto& j:jobs)if((j.id=="harmonic"||j.id=="aliasing")&&!j.linear){
                auto& x=j.settings;auto& y=sweep->settings;
                if(x.spec.sampleRate!=y.spec.sampleRate||x.spec.blockSize!=y.spec.blockSize||x.fftSize!=y.fftSize||x.frequency!=y.frequency)continue;
                for(int db=-60;db<=0;db+=5)if(x.peak==std::pow(10.0,db/20.0)){
                    // If both detailed modes exist but do not match, pair
                    // only one with the sweep, never share one result across peaks.
                    if(plan.includes("level-sweep")&&plan.sweepPeak!=x.peak)continue;
                    if(!pair&&plan.includes("level-sweep"))continue;
                    plan.sweepPeak=x.peak;plan.tasks.insert(j.id);plan.tasks.insert("level-sweep");
                }
            }
        }
    }
    if(plan.tasks.size()<2)return {};
    return plan;
}
// Shared fixed-grid row: one coherent observation for each unique FFT bin at
// exactly the same drive level. Not a cross-setting cache or repeatability test.
struct DeepSharedGrid{
    ProbeSettings sweep;
    int db=0;bool foldedCandidates=false;
    std::set<std::size_t> sweepBins,mapBins,unionBins;
    std::string acquisitionTask,record;
    std::size_t overlap()const{return sweepBins.size()+mapBins.size()-unionBins.size();}
    void view(Processor& p,bool mapView,std::ostream& out,const std::function<void(std::size_t,std::size_t)>& onCell){
        const auto& requested=mapView?mapBins:sweepBins;
        const bool acquiring=record.empty();
        if(acquiring){
            std::ostringstream raw;raw.imbue(std::locale::classic());
            auto it=unionBins.begin();std::size_t completed=0;
            emitFrequencySweep(p,sweep.spec,sweep.peak,sweep.fftSize,sweep.frequencyStart,sweep.frequencyStop,
                sweep.frequencyDivisions,0,raw,0,nullptr,false,[&](std::size_t,std::size_t){
                    if(it==unionBins.end())throw std::runtime_error("Unexpected shared grid progress");
                    if(requested.contains(*it)){++completed;if(onCell)onCell(completed,requested.size());}
                    ++it;
                },&unionBins,foldedCandidates);
            if(it!=unionBins.end())throw std::runtime_error("Incomplete shared grid");
            record=raw.str();acquisitionTask=mapView?"distortion-map":"frequency-sweep";
        }
        // Split the original measured records by the exact acquisition order.
        // Numeric payload is preserved verbatim; no floating-text frequency matching.
        std::istringstream lines(record);std::string line;
        auto it=unionBins.begin();std::size_t count=0;bool keep=false,end=false;
        while(std::getline(lines,line)){
            if(line.starts_with("frequency_sweep_points=")){
                out<<"frequency_sweep_points="<<requested.size()<<'\n';
            }else if(line.starts_with("frequency_sweep=")){
                if(it==unionBins.end())throw std::runtime_error("Unexpected shared grid cell");
                keep=requested.contains(*it++);if(keep){out<<line<<'\n';++count;}
            }else if(line.starts_with("frequency_harmonic=")){
                if(keep)out<<line<<'\n';
            }else if(line.starts_with("frequency_alias_candidate=")){
                if(keep&&!mapView)out<<line<<'\n';
            }else{
                out<<line<<'\n';if(line=="frequency_sweep_end=1")end=true;
            }
        }
        if(!end||it!=unionBins.end()||count!=requested.size()||!out)throw std::runtime_error("Incomplete shared grid view");
        if(!acquiring&&onCell)onCell(requested.size(),requested.size());
    }
};
inline std::optional<DeepSharedGrid> deepShareGrid(const std::vector<DeepAnalysisTask>& jobs){
    auto a=std::find_if(jobs.begin(),jobs.end(),[](auto& j){return j.id=="frequency-sweep";});
    auto b=std::find_if(jobs.begin(),jobs.end(),[](auto& j){return j.id=="distortion-map";});
    if(a==jobs.end()||b==jobs.end()||a->adaptiveFrequency||a->linear||b->linear)return {};
    const auto& x=a->settings;const auto& y=b->settings;
    if(!x.frequencySweep||!y.distortionMap||x.frequencyBasis!=0||y.mapChannel!=0||
       x.spec.sampleRate!=y.spec.sampleRate||x.spec.blockSize!=y.spec.blockSize||x.fftSize!=y.fftSize||
       x.frequencyStart!=y.frequencyStart||x.frequencyStop!=y.frequencyStop||y.mapStep<=0)return {};
    for(int db=y.mapLow;db<=y.mapHigh;db+=y.mapStep)if(x.peak==std::pow(10.,db/20.)){
        DeepSharedGrid g;g.sweep=x;g.db=db;g.foldedCandidates=a->foldedCandidates;
        g.sweepBins=harmonicFrequencyBins(x.spec,x.fftSize,x.frequencyStart,x.frequencyStop,x.frequencyDivisions);
        g.mapBins=harmonicFrequencyBins(y.spec,y.fftSize,y.frequencyStart,y.frequencyStop,y.frequencyDivisions);
        g.unionBins=g.sweepBins;g.unionBins.insert(g.mapBins.begin(),g.mapBins.end());
        if(g.overlap()&&g.unionBins.size()<=1600)return g;
    }
    return {};
}
// Only exact keys requested by distinct IMD reports are retained. Shared
// observations cannot be interpreted as independent repeatability runs.
struct DeepSharedImd{
    struct Entry{
        std::set<std::string> tasks;
        std::optional<ImdResult> result;
        std::optional<ImdUnavailableReason> unavailable;
        std::string owner,message;
    };
    struct Usage{std::size_t acquired=0,reused=0;std::string rows;};
    std::map<ImdObservationKey,Entry> entries;
    std::map<std::string,Usage> usage;
    ImdResult observe(const std::string& task,Processor& p,const ProbeSettings& s,double lo,double hi,double peak,bool spectrum){
        auto key=imdObservationKey(s,lo,hi,peak);
        auto it=entries.find(key);
        if(it==entries.end()||!it->second.tasks.contains(task))
            return measureImd(p,s.spec,lo,hi,s.imdRatio,peak,s.fftSize,spectrum);
        auto& e=it->second;auto& u=usage[task];
        const bool acquire=e.owner.empty();
        if(acquire){
            // Always retain the spectrum of a shared observation: it may
            // become the first valid point in a different report.
            try{e.result=measureImd(p,s.spec,lo,hi,s.imdRatio,peak,s.fftSize,true);}
            catch(const ImdUnavailable& error){e.unavailable=error.reason;e.message=error.what();}
            e.owner=task;++u.acquired;
        }else ++u.reused;
        std::ostringstream row;row.imbue(std::locale::classic());row<<std::setprecision(17)
            <<lo<<','<<hi<<','<<peak<<','<<s.imdRatio<<','<<e.owner<<','<<(acquire?"acquired":"reused")<<','
            <<(e.unavailable?static_cast<int>(*e.unavailable):0)<<'\n';
        u.rows+=row.str();
        if(e.unavailable)throw ImdUnavailable(*e.unavailable,e.message.c_str());
        if(!e.result)throw std::runtime_error("Missing shared IMD observation");
        auto result=*e.result;if(!spectrum)result.spectrum.clear();return result;
    }
    const Usage* used(const std::string& task)const{
        auto it=usage.find(task);return it==usage.end()?nullptr:&it->second;
    }
};
inline std::optional<DeepSharedImd> deepShareImd(const std::vector<DeepAnalysisTask>& jobs){
    DeepSharedImd cache;
    for(auto& job:jobs){
        auto& s=job.settings;if(job.linear||!s.imd)continue;
        if(s.imdSweep||s.imdFrequencySweep||s.imdMap||s.imdPairMap){
            ImdSweepJob sweep(s);
            for(auto& key:sweep.observationKeys())cache.entries[key].tasks.insert(job.id);
        }else cache.entries[imdObservationKey(s,s.imdLow,s.imdHigh,s.peak)].tasks.insert(job.id);
    }
    std::erase_if(cache.entries,[](const auto& x){return x.second.tasks.size()<2;});
    if(cache.entries.empty())return {};
    return cache;
}
inline void exportSharedImdUsage(const DeepSharedImd* cache,const std::string& task,const std::filesystem::path& dir,std::uint64_t& used){
    if(cache)if(auto u=cache->used(task))
        deepAnalysisWrite(dir/"shared-imd-observations.csv","requested_f1_hz,requested_f2_hz,combined_input_peak,amplitude_ratio,acquisition_task,role,status_code\n"+u->rows,used);
}
// Use the original measurement engine. Only expected domain unavailability
// is skipped; unexpected processing or I/O failures abort the dataset.
inline std::string exportTransientHistory(Processor& p,const DeepAnalysisTask& job,const std::filesystem::path& dir,std::uint64_t& used,DeepTiming* timing,const std::function<void(std::size_t,std::size_t)>& onCell){
    const auto spec=job.settings.spec;
    double outputSeconds=0;auto started=DeepClock::now();
    std::ostringstream summary;summary.imbue(std::locale::classic());
    summary<<"protocol=transient-history-v1\nsample_rate="<<spec.sampleRate<<"\nblock_size="<<spec.blockSize<<"\n";
    for(unsigned probe=0;probe<2;++probe){
        auto generating=DeepClock::now();
        auto r=cachedTransientHistory(spec,probe!=0);
        if(timing)timing->stimulus+=deepSeconds(generating);
        renderTransientHistory(p,spec,r);
        auto name=probe?"broadband":"carrier";
        auto exporting=DeepClock::now();
        const auto channels=r.rightOutput.empty()?1:2;
        const auto bytes=2*(56ull+4ull*channels*r.input.size());
        if(bytes>deepAnalysisBudget-used||std::filesystem::space(dir).available<bytes+1024*1024)throw std::runtime_error("Transient WAVs exceed analysis budget or available disk space");
        writeFloatWav(dir/(std::string(name)+"-input.wav"),static_cast<unsigned>(spec.sampleRate),r.input,r.rightInput);
        writeFloatWav(dir/(std::string(name)+"-output.wav"),static_cast<unsigned>(spec.sampleRate),r.output,r.rightOutput);
        used+=bytes;
        std::ostringstream events;events.imbue(std::locale::classic());
        events<<"event_index,event,start_frame,frames,nominal_peak_dbfs,output_start_frame_reported_latency\n";
        for(std::size_t j=0;j<r.events.size();++j){
            const auto& e=r.events[j];events<<j<<','<<e.label<<','<<e.start<<','<<e.frames<<','<<e.peakDb<<','<<e.start+r.latency<<'\n';
        }
        deepAnalysisWrite(dir/(std::string(name)+"-events.csv"),events.str(),used);
        summary<<name<<"_latency_samples="<<r.latency<<"\n"<<name<<"_channels="<<channels<<"\n"<<name<<"_active_frames="<<r.activeFrames<<"\n"<<name<<"_total_frames="<<r.input.size()<<"\n";
        outputSeconds+=deepSeconds(exporting);
        if(!probe){
            summary<<"carrier_frequency_hz="<<deepDecimal(spec.sampleRate/r.period)<<"\ncarrier_cycle_frames="<<r.period<<"\n";
            std::ostringstream gain;gain.imbue(std::locale::classic());gain<<std::setprecision(10);
            gain<<"event_index,start_frame,center_ms,fundamental_gain_left_db,fundamental_gain_right_db\n";
            for(std::size_t j=0;j<r.events.size();++j){
                const auto& e=r.events[j];
                for(auto i=e.start;i<e.start+e.frames;i+=r.period){
                    gain<<j<<','<<i<<','<<1000*(i+.5*r.period)/spec.sampleRate<<','<<transientCycleGain(r,i,r.output)<<',';
                    if(channels==2)gain<<transientCycleGain(r,i,r.rightOutput);
                    gain<<'\n';
                }
            }
            exporting=DeepClock::now();deepAnalysisWrite(dir/"carrier-cycle-gain.csv",gain.str(),used);outputSeconds+=deepSeconds(exporting);
        }
        if(onCell)onCell(probe+1,2);
    }
    summary<<"transient_history_end=1\n";
    auto exporting=DeepClock::now();
    deepAnalysisWrite(dir/"measurement.txt",summary.str(),used);
    for(auto& table:measurementTables(summary.str(),{{"analysis_id",job.id},{"arguments",job.options},{"measurement_scope","setting_fixed_range"},{"requested_sample_rate",deepDecimal(spec.sampleRate)},{"requested_block_size",std::to_string(spec.blockSize)}}))deepAnalysisWrite(dir/(table.id+".csv"),table.csv,used);
    outputSeconds+=deepSeconds(exporting);
    if(timing){timing->output=outputSeconds;timing->compute=std::max(0.,deepSeconds(started)-timing->setup-timing->process-timing->stimulus-outputSeconds);}
    return "complete";
}
inline std::string exportDeepAnalysis(Processor& p,const DeepAnalysisTask& job,const std::filesystem::path& dir,std::uint64_t& used,DeepTiming* timing=nullptr,const std::function<void(std::size_t,std::size_t)>& onCell={},DeepSharedTone* sharedTone=nullptr,DeepSharedGrid* sharedGrid=nullptr,DeepSharedImd* sharedImd=nullptr){
    if(job.stereoOnly&&!p.supportsStereo())return "not_applicable_mono";
    if(!std::filesystem::create_directory(dir))throw std::runtime_error("Cannot create analysis folder");
    if(job.id=="transient-history")return exportTransientHistory(p,job,dir,used,timing,onCell);
    std::ostringstream out;out.imbue(std::locale::classic());
    auto measuring=DeepClock::now();
    try{
        // Preserve exact float32 impulse chunks and spectrogram cells in the
        // source record, in addition to decoded CSV exports.
        if(sharedTone&&sharedTone->includes(job.id)&&job.id!="level-sweep"){
            auto& s=job.settings;
            auto& r=sharedTone->observe(p,job,s.peak);
            emitToneRecord(r.measured,s.aliasing?&r:nullptr,out);
        }else if(job.id=="level-sweep"){
            LevelSweepProvider provider;
            if(sharedTone&&sharedTone->includes(job.id))provider=[&](double peak){
                auto& s=job.settings;
                if(peak==sharedTone->sweepPeak){
                    auto& r=sharedTone->observe(p,job,peak).measured;
                    return HarmonicMetrics{r.tone,r.thdnRatio};
                }
                return measureHarmonicMetrics(p,s.spec,s.frequency,peak,s.fftSize);
            };
            emitLevelSweep(p,job.settings,out,0,nullptr,provider,onCell);
        }else if(job.id=="static-compression"){
            auto& s=job.settings;emitStaticCompression(measureStaticCompression(p,s.spec,s.frequency,job.staticObservation,onCell),out);
        }else if(job.id=="dynamics-step"){
            auto& s=job.settings;emitDynamicCapture(measureDynamicCapture(p,s.spec,s.frequency,s.lowDb,s.highDb,s.settle,s.hold,s.release,s.dynamicsChannel,false,job.dynamicsTolerance),out);
        }else if(job.id=="dynamics-ramp"){
            // Retain the original short bidirectional ramp as a memory/hysteresis
            // observation, not as a static curve estimate. Add a separately
            // settled transfer curve and explicitly qualified fit.
            auto& s=job.settings;
            auto ramp=measureDynamicCapture(p,s.spec,s.frequency,s.lowDb,s.highDb,s.settle,s.hold,s.release,s.dynamicsChannel,true);
            ramp.fit.valid=false;
            out<<"compressor_fit_source=transient_ramp_not_static\n";
            if(job.staticWithRamp)emitStaticCompression(measureStaticCompression(p,s.spec,s.frequency,job.staticObservation,onCell),out);
            emitDynamicCapture(ramp,out);
        }else if(job.adaptiveFrequency||job.settings.frequencySweep){
            auto& s=job.settings;
            if(sharedGrid)sharedGrid->view(p,false,out,onCell);
            else emitFrequencySweep(p,s.spec,s.peak,s.fftSize,s.frequencyStart,s.frequencyStop,s.frequencyDivisions,s.frequencyBasis,out,-1,nullptr,job.adaptiveFrequency,onCell,nullptr,job.foldedCandidates);
        }else if(job.settings.distortionMap){
            auto& s=job.settings;
            DistortionMapRowProvider provider;
            if(sharedGrid)provider=[&](int db,std::ostream& row,const auto& progress){
                if(db!=sharedGrid->db)return false;
                sharedGrid->view(p,true,row,progress);return true;
            };
            emitDistortionMap(p,s.spec,s.fftSize,s.frequencyStart,s.frequencyStop,s.frequencyDivisions,s.mapLow,s.mapHigh,s.mapStep,s.mapChannel,out,nullptr,onCell,provider);
        }else if(job.settings.imdSweep||job.settings.imdFrequencySweep||job.settings.imdMap||job.settings.imdPairMap){
            ImdSweepJob sweep(job.settings);
            ImdObservationProvider provider;
            if(sharedImd)provider=[&](Processor& point,const ProbeSettings& s,double lo,double hi,double peak,bool spectrum){
                return sharedImd->observe(job.id,point,s,lo,hi,peak,spectrum);
            };
            while(sweep.completed()<sweep.size()){
                sweep.advance(p,false,nullptr,provider);if(onCell)onCell(sweep.completed(),sweep.size());
            }
            out<<sweep.output(true);
        }else if(sharedImd&&job.id=="imd"){
            const auto& s=job.settings;
            emitImdSummary(sharedImd->observe(job.id,p,s,s.imdLow,s.imdHigh,s.peak,true),s,out);
            out<<"imd_end=1\n";
        }else emitMeasurement(p,job.linear,job.settings,out);
    }catch(const ImdUnavailable& e){
        if(timing)timing->compute=std::max(0.,deepSeconds(measuring)-timing->setup-timing->process);
        auto exporting=DeepClock::now();
        deepAnalysisWrite(dir/"unavailable.txt",e.what(),used);
        exportSharedImdUsage(sharedImd,job.id,dir,used);
        if(timing)timing->output=deepSeconds(exporting);
        return "unavailable_imd";
    }
    if(timing)timing->compute=std::max(0.,deepSeconds(measuring)-timing->setup-timing->process);
    auto exporting=DeepClock::now();
    auto raw=out.str();
    if(job.id=="dynamics-ramp"&&job.staticWithRamp&&!deepHasMarker(raw,"static_compressor_end"))throw std::runtime_error("Incomplete static compression analysis");
    if((job.id=="static-compression"||(job.id=="dynamics-ramp"&&job.staticWithRamp))&&!deepHasMarker(raw,"effective_compression_end"))throw std::runtime_error("Incomplete effective compression result");
    if(!deepHasMarker(raw,job.marker))throw std::runtime_error("Incomplete analysis: "+job.id);
    deepAnalysisWrite(dir/"measurement.txt",raw,used);
    std::map<std::string,std::string> metadata{{"analysis_id",job.id},{"arguments",job.options},{"linear",job.linear?"1":"0"},{"requested_sample_rate",deepDecimal(job.settings.spec.sampleRate)},{"requested_block_size",std::to_string(job.settings.spec.blockSize)},{"requested_fft_size",std::to_string(job.settings.fftSize)},{"requested_input_peak_dbfs",deepDecimal(20*std::log10(job.settings.peak))},{"measurement_scope",job.settingScoped?"setting_fixed_range":"selected_input_level"},{"frequency_sampling",job.adaptiveFrequency?"adaptive":"fixed"}};
    if(sharedTone&&sharedTone->includes(job.id)){
        metadata["acquisition_policy"]="shared_coherent_tone";
        metadata["acquisition_task"]=sharedTone->acquisitionTask;
        if(sharedTone->includes("level-sweep"))metadata["shared_tone_level_dbfs"]=deepDecimal(20*std::log10(sharedTone->sweepPeak));
    }
    if(sharedGrid&&(job.id=="frequency-sweep"||job.id=="distortion-map")){
        metadata["acquisition_policy"]="shared_fixed_grid_row";
        metadata["acquisition_task"]=sharedGrid->acquisitionTask;
        metadata["shared_grid_level_dbfs"]=std::to_string(sharedGrid->db);
        metadata["shared_grid_overlap_bins"]=std::to_string(sharedGrid->overlap());
    }
    if(sharedImd)if(auto u=sharedImd->used(job.id)){
        metadata["acquisition_policy"]="shared_exact_imd_observations";
        metadata["shared_imd_acquired"]=std::to_string(u->acquired);
        metadata["shared_imd_reused"]=std::to_string(u->reused);
        exportSharedImdUsage(sharedImd,job.id,dir,used);
    }
    if(job.foldedCandidates)metadata["folded_candidate_policy"]="unique_orders_2_to_20_same_fft";
    for(auto& table:measurementTables(raw,metadata))deepAnalysisWrite(dir/(table.id+".csv"),table.csv,used);
    if(job.settings.spectrogram){
        auto spec=parseSpectrogram(raw);std::ostringstream csv;writeSpectrogramCsv(spec,csv);
        deepAnalysisWrite(dir/"spectrogram.csv",csv.str(),used);
    }
    if(job.settings.reverb){
        auto count=static_cast<std::size_t>(std::stoull(reverbField(raw,"reverb_samples")));
        int channels=std::stoi(reverbField(raw,"reverb_channels"));
        if((channels!=1&&channels!=2&&channels!=4)||!count||count>reverbMaxSamples/channels)throw std::runtime_error("Invalid IR export dimensions");
        std::ostringstream irMeta;
        irMeta<<"path_index,path_name,sample_rate_hz,reported_latency_samples,input_excitation_peak,sample_count,time_origin,units\n";
        ReverbCapture info;info.channel=job.settings.reverbChannel;
        for(int c=0;c<channels;++c)irMeta<<c<<','<<info.pathName(c)<<','<<reverbField(raw,"sample_rate")<<','<<reverbField(raw,"latency_samples")<<','<<reverbField(raw,"reverb_peak")<<','<<count<<','<<reverbField(raw,"reverb_time_origin")<<",output_amplitude\n";
        deepAnalysisWrite(dir/"ir-metadata.csv",irMeta.str(),used);
        // Store unnormalized measured amplitude, not convolution-normalized IR.
        for(int c=0;c<channels;++c){
            auto data=decodeReverbRaw(raw,count,c);std::vector<double> samples(data.begin(),data.end());
            auto bytes=56ull+4ull*count;
            if(bytes>deepAnalysisBudget-used||std::filesystem::space(dir).available<bytes+1024*1024)throw std::runtime_error("Analysis IR export exceeds budget or disk space");
            writeFloatWav(dir/("ir-path-"+std::to_string(c)+".wav"),static_cast<unsigned>(job.settings.spec.sampleRate),samples);
            used+=bytes;
        }
    }
    if(timing)timing->output=deepSeconds(exporting);
    return "complete";
}
}

