// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/deep_matrix.hpp"
#include "opa/reset_qualification.hpp"
#include "opa/deep_validation.hpp"
#include "opa/hardware_deep.hpp"
#include "opa/hardware_null.hpp"
#include <iostream>
// A deterministic nonlinear reference, including harmonics above order ten.
class SharedToneFixture final:public opa::Processor{
public:
    void prepare(opa::ProcessSpec)override{}
    void reset()override{}
    std::size_t latency()const override{return 0;}
    void process(std::span<double> b)override{for(auto& x:b)x=std::tanh(8*x);}
};
static void testSharedTone(){
    using namespace opa;
    auto root=deepfs::current_path()/"deep-shared-tone-fixture";
    deepfs::remove_all(root);deepfs::create_directory(root);
    SharedToneFixture p;ProbeSettings base;base.fftSize=16384;base.frequency=500;
    auto jobs=deepSelectedAnalysisPlan(base,-3,{"harmonic","aliasing"});
    if(!deepShareTone(jobs))throw std::runtime_error("Expected matching tone pair");
    auto mismatch=jobs;mismatch[1].settings.peak*=.5;
    if(deepShareTone(mismatch)||deepShareTone({jobs[0]}))throw std::runtime_error("Unexpected shared tone");
    std::uint64_t used=0;
    DeepTiming independent,shared;
    TimedDeepProcessor old(p,independent,48000),now(p,shared,48000);
    auto before=DeepClock::now();
    for(auto& j:jobs)if(exportDeepAnalysis(old,j,root/("old-"+j.id),used)!="complete")throw std::runtime_error("Independent export");
    const auto oldSeconds=deepSeconds(before);
    DeepSharedTone pair;
    before=DeepClock::now();
    for(auto& j:jobs)if(exportDeepAnalysis(now,j,root/("new-"+j.id),used,nullptr,{},&pair)!="complete")throw std::runtime_error("Shared export");
    const auto newSeconds=deepSeconds(before);
    if(!shared.blocks||independent.blocks!=2*shared.blocks||independent.samples!=2*shared.samples)throw std::runtime_error("Tone acquisition not halved");
    for(auto& j:jobs){
        if(deepCheckpointRead(root/("old-"+j.id)/"measurement.txt")!=deepCheckpointRead(root/("new-"+j.id)/"measurement.txt"))throw std::runtime_error("Shared tone changed measurement");
        auto meta=deepCheckpointRead(root/("new-"+j.id)/"settings.csv");
        if(meta.find("shared_coherent_tone")==std::string::npos||meta.find("\"acquisition_task\",\"harmonic\"")==std::string::npos)throw std::runtime_error("Missing acquisition provenance");
    }
    // Reverse order must produce the same records without another render.
    DeepSharedTone reversed;DeepTiming rev;TimedDeepProcessor reverse(p,rev,48000);
    for(auto it=jobs.rbegin();it!=jobs.rend();++it)
        if(exportDeepAnalysis(reverse,*it,root/("rev-"+it->id),used,nullptr,{},&reversed)!="complete"||
           deepCheckpointRead(root/("rev-"+it->id)/"measurement.txt")!=deepCheckpointRead(root/("old-"+it->id)/"measurement.txt"))throw std::runtime_error("Reverse pair");
    if(rev.samples!=shared.samples||reversed.acquisitionTask!="aliasing")throw std::runtime_error("Reverse acquisition");
    std::cout<<"shared_tone_frames_before="<<independent.samples<<" after="<<shared.samples<<" blocks_before="<<independent.blocks<<" after="<<shared.blocks<<" export_wall_before="<<oldSeconds<<" after="<<newSeconds<<"\n";
    // Full dataset scheduler: two settings, two levels, no cross-level/point reuse.
    auto data=root/"capture";
    auto plan=parseDeepOptions({"48000","512","16384","-18","500",deepUtf8(data),"0","0,1","--levels","-18,-6","--training","sine","--seconds","0.25","--tests","aliasing,harmonic"});
    DeepDataset dataset(plan,"test","fixture",0,"Tone fixture","test","fixture");
    for(int k=0;k<2;++k){auto point=dataset.beginPoint();dataset.capturePoint(p,point,{double(k)},"");}
    dataset.finish();
    auto rows=deepCheckpointRead(data/"timings.csv");
    auto count=[&](const std::string& token){std::size_t n=0,pos=0;while((pos=rows.find(token,pos))!=std::string::npos){++n;pos+=token.size();}return n;};
    if(count("shared-tone-acquired,aliasing")!=4||count("shared-tone-reused,aliasing")!=4||!deepfs::exists(data/"COMPLETE"))throw std::runtime_error("Shared tone scope");
    deepfs::remove_all(root);
}
// Fully resettable nonlinear filter; same-bin observations include memory.
class SharedGridFixture final:public opa::Processor{
    double z=0;
public:
    void prepare(opa::ProcessSpec)override{z=0;}
    void reset()override{z=0;}
    std::size_t latency()const override{return 0;}
    void process(std::span<double> b)override{for(auto& x:b){z=.85*z+.15*x;x=std::tanh(4*z);}}
};
static void testSharedGrid(){
    using namespace opa;
    auto root=deepfs::current_path()/"deep-shared-grid-fixture";
    deepfs::remove_all(root);deepfs::create_directory(root);
    SharedGridFixture p;ProbeSettings base;base.fftSize=16384;base.spec.blockSize=512;
    auto jobs=deepSelectedAnalysisPlan(base,-20,{"frequency-sweep","distortion-map"});
    auto plan=deepShareGrid(jobs);
    if(!plan||!plan->overlap()||plan->overlap()>=plan->sweepBins.size())throw std::runtime_error("Expected partial grid overlap");
    auto mismatch=jobs;mismatch[1].settings.mapChannel=1;
    if(deepShareGrid(mismatch)||deepShareGrid({jobs[0]})||deepShareGrid(deepSelectedAnalysisPlan(base,-18,{"frequency-sweep","distortion-map"}))||
       deepShareGrid(deepSelectedAnalysisPlan(base,-20,{"frequency-sweep","distortion-map"},"adaptive")))throw std::runtime_error("Incompatible grid shared");
    auto compact=deepShareGrid(deepSelectedAnalysisPlan(base,-20,{"frequency-sweep","distortion-map"},"compact"));
    if(!compact||compact->overlap()!=compact->sweepBins.size()||compact->overlap()!=compact->mapBins.size())throw std::runtime_error("Identical compact grid");
    std::uint64_t used=0;
    DeepTiming independent,shared,reversed;
    TimedDeepProcessor old(p,independent,48000),now(p,shared,48000),rev(p,reversed,48000);
    auto before=DeepClock::now();
    for(auto& j:jobs)if(exportDeepAnalysis(old,j,root/("old-"+j.id),used)!="complete")throw std::runtime_error("Independent grid export");
    auto oldSeconds=deepSeconds(before);before=DeepClock::now();
    for(auto& j:jobs){
        std::size_t last=0;
        if(exportDeepAnalysis(now,j,root/("new-"+j.id),used,nullptr,[&](auto done,auto total){
            if(done<=last||done>total)throw std::runtime_error("Shared grid progress");last=done;
        },nullptr,&*plan)!="complete"||last!=deepGridCells(j))throw std::runtime_error("Shared grid export");
        if(deepCheckpointRead(root/("old-"+j.id)/"measurement.txt")!=deepCheckpointRead(root/("new-"+j.id)/"measurement.txt"))throw std::runtime_error("Shared grid changed measurement");
        auto meta=deepCheckpointRead(root/("new-"+j.id)/"settings.csv");
        if(meta.find("shared_fixed_grid_row")==std::string::npos||meta.find("frequency-sweep")==std::string::npos)throw std::runtime_error("Missing grid provenance");
    }
    auto newSeconds=deepSeconds(before);auto reversePlan=deepShareGrid(jobs);
    for(auto it=jobs.rbegin();it!=jobs.rend();++it)
        if(exportDeepAnalysis(rev,*it,root/("rev-"+it->id),used,nullptr,{},nullptr,&*reversePlan)!="complete"||
           deepCheckpointRead(root/("rev-"+it->id)/"measurement.txt")!=deepCheckpointRead(root/("old-"+it->id)/"measurement.txt"))throw std::runtime_error("Reverse shared grid changed measurement");
    auto framesPerBin=((48000+16384+511)/512)*512;
    if(independent.samples-shared.samples!=plan->overlap()*framesPerBin||reversed.samples!=shared.samples||
       reversePlan->acquisitionTask!="distortion-map")throw std::runtime_error("Incorrect grid savings");
    std::cout<<"shared_grid_overlap="<<plan->overlap()<<" sweep_bins="<<plan->sweepBins.size()<<" map_bins="<<plan->mapBins.size()
        <<" frames_before="<<independent.samples<<" after="<<shared.samples<<" wall_before="<<oldSeconds<<" after="<<newSeconds<<"\n";
    // Actual scheduler: compact rows shared only at matching level, repeat-fixed opt-out.
    for(bool repeat:{false,true}){
        auto data=root/(repeat?"repeat":"shared");
        std::vector<std::string> args={"48000","512","16384","-20","500",deepUtf8(data),"-","-","--levels","-20,-18","--training","sine","--seconds","0.25","--tests","distortion-map,frequency-sweep","--density","compact"};
        if(repeat)args.push_back("--repeat-fixed");
        auto options=parseDeepOptions(args);
        DeepDataset dataset(options,"test","fixture",0,"Grid fixture","test","fixture");
        auto point=dataset.beginPoint();dataset.capturePoint(p,point,{},"");dataset.finish();
        auto rows=deepCheckpointRead(data/"timings.csv");
        auto exists=rows.find("shared-grid-row-acquired,distortion-map")!=std::string::npos&&rows.find("shared-grid-row-reused,distortion-map")!=std::string::npos;
        if(exists==repeat||!deepfs::exists(data/"COMPLETE"))throw std::runtime_error("Grid scheduling policy");
    }
    deepfs::remove_all(root);
}
static void testSharedImd(){
    using namespace opa;
    auto root=deepfs::current_path()/"deep-shared-imd-fixture";
    deepfs::remove_all(root);deepfs::create_directory(root);
    SharedGridFixture p;ProbeSettings base;base.fftSize=16384;base.spec.blockSize=512;
    const std::vector<std::string> ids={"imd","imd-level","imd-frequency","imd-map","imd-pair-map"};
    auto jobs=deepSelectedAnalysisPlan(base,-20,ids);
    auto shared=deepShareImd(jobs);
    if(!shared||shared->entries.size()!=8||deepShareImd({jobs[0]})||
       deepShareImd(deepSelectedAnalysisPlan(base,-18,ids)))throw std::runtime_error("Unexpected default IMD overlap");
    auto mismatch=jobs;mismatch[1].settings.imdRatio*=2;
    if(deepShareImd({mismatch[0],mismatch[1]}))throw std::runtime_error("Mismatched ratio shared");
    auto run=[&](std::vector<DeepAnalysisTask> tasks,const std::string& label,bool benchmark){
        auto cache=deepShareImd(tasks),reverse=deepShareImd(tasks);
        if(!cache||!reverse)throw std::runtime_error("Missing candidate IMD overlap");
        std::uint64_t used=0;DeepTiming oldTime,newTime,revTime;
        TimedDeepProcessor old(p,oldTime,48000),now(p,newTime,48000),rev(p,revTime,48000);
        auto start=DeepClock::now();
        for(auto& j:tasks)if(exportDeepAnalysis(old,j,root/(label+"-old-"+j.id),used)!="complete")throw std::runtime_error("Independent IMD export");
        auto oldSeconds=deepSeconds(start);start=DeepClock::now();
        for(auto& j:tasks){
            std::size_t last=0;
            if(exportDeepAnalysis(now,j,root/(label+"-new-"+j.id),used,nullptr,[&](auto done,auto total){
                if(done!=last+1||done>total)throw std::runtime_error("Shared IMD progress");last=done;
            },nullptr,nullptr,&*cache)!="complete"||last!=deepGridCells(j))throw std::runtime_error("Shared IMD export");
            if(deepCheckpointRead(root/(label+"-old-"+j.id)/"measurement.txt")!=deepCheckpointRead(root/(label+"-new-"+j.id)/"measurement.txt"))throw std::runtime_error("Shared IMD changed measurement "+j.id);
            if(cache->used(j.id)&&!deepfs::exists(root/(label+"-new-"+j.id)/"shared-imd-observations.csv"))throw std::runtime_error("Missing IMD provenance");
        }
        auto newSeconds=deepSeconds(start);
        for(auto it=tasks.rbegin();it!=tasks.rend();++it)
            if(exportDeepAnalysis(rev,*it,root/(label+"-rev-"+it->id),used,nullptr,{},nullptr,nullptr,&*reverse)!="complete"||
                deepCheckpointRead(root/(label+"-rev-"+it->id)/"measurement.txt")!=deepCheckpointRead(root/(label+"-old-"+it->id)/"measurement.txt"))throw std::runtime_error("Reverse IMD changed measurement "+it->id);
        std::size_t reused=0;
        for(auto& [id,u]:cache->usage)reused+=u.reused;
        if(!reused||oldTime.samples-newTime.samples!=reused*65536ull||revTime.samples!=newTime.samples)throw std::runtime_error("Wrong IMD acquisition reduction");
        if(!benchmark&&!cache->used("imd-pair-map"))throw std::runtime_error("Custom pair map did not share");
        if(benchmark)std::cout<<"shared_imd_keys="<<cache->entries.size()<<" reused="<<reused<<" frames_before="<<oldTime.samples<<" after="<<newTime.samples<<" wall_before="<<oldSeconds<<" after="<<newSeconds<<"\n";
    };
    run(jobs,"standard",true);
    // Force all report types to overlap, including a pair map preceding a
    // summary-producing job; the retained spectrum must still be identical.
    auto custom=jobs;
    for(auto& j:custom)if(!j.settings.imdPairMap){j.settings.imdLow=250;j.settings.imdHigh=1000;}
    run(custom,"custom",false);
    // Known domain failure is reused with its reason, not treated as success.
    ReferenceGain silent(0);auto unavailable=deepShareImd(jobs);std::uint64_t bytes=0;
    DeepTiming first,second;TimedDeepProcessor a(silent,first,48000),b(silent,second,48000);
    if(exportDeepAnalysis(a,jobs[0],root/"silent-first",bytes,nullptr,{},nullptr,nullptr,&*unavailable)!="unavailable_imd")throw std::runtime_error("Silent IMD not unavailable");
    if(exportDeepAnalysis(b,jobs[1],root/"silent-level",bytes,nullptr,{},nullptr,nullptr,&*unavailable)!="complete"||
       !unavailable->used("imd-level")||unavailable->used("imd-level")->reused!=1||
       deepCheckpointRead(root/"silent-level"/"measurement.txt").find("imd_sweep_valid=0")==std::string::npos||
       deepCheckpointRead(root/"silent-level"/"shared-imd-observations.csv").find(",reused,2")==std::string::npos)throw std::runtime_error("Unavailable observation not preserved");
    if(first.samples!=65536||second.samples!=3*65536)throw std::runtime_error("Silent IMD repeated processing");
    // Real dataset scheduler limits reuse to a setting and selected level,
    // while repeat-fixed opts out of sharing.
    for(bool repeat:{false,true}){
        auto data=root/(repeat?"repeat":"shared");
        std::vector<std::string> args={"48000","512","16384","-20","500",deepUtf8(data),"-","-","--levels","-20,-18","--training","sine","--seconds","0.25","--tests","imd,imd-frequency,imd-map"};
        if(repeat)args.push_back("--repeat-fixed");
        auto options=parseDeepOptions(args);
        DeepDataset dataset(options,"test","fixture",0,"IMD fixture","test","fixture");
        auto point=dataset.beginPoint();dataset.capturePoint(p,point,{},"");dataset.finish();
        auto rows=deepCheckpointRead(data/"timings.csv");
        if((rows.find("shared-imd-observations")!=std::string::npos)==repeat||!deepfs::exists(data/"COMPLETE"))throw std::runtime_error("IMD scheduler scope");
    }
    deepfs::remove_all(root);
}
static void testScalarToneSharing(){
    using namespace opa;
    auto root=deepfs::current_path()/"deep-scalar-tone-fixture";
    deepfs::remove_all(root);deepfs::create_directory(root);
    SharedGridFixture p;ProbeSettings base;base.fftSize=16384;base.frequency=500;
    auto jobs=deepSelectedAnalysisPlan(base,-20,{"harmonic","aliasing","level-sweep"});
    auto plan=deepTonePlan(jobs),repeat=deepTonePlan(jobs,true);
    if(!plan||plan->tasks.size()!=3||!repeat||repeat->includes("level-sweep"))throw std::runtime_error("Expected matched scalar level");
    auto noMatch=deepTonePlan(deepSelectedAnalysisPlan(base,-18,{"harmonic","aliasing","level-sweep"}));
    if(!noMatch||noMatch->includes("level-sweep")||deepTonePlan(deepSelectedAnalysisPlan(base,-18,{"harmonic","level-sweep"})))throw std::runtime_error("Off-grid scalar shared");
    auto mismatch=jobs;mismatch[2].settings.frequency*=2;
    auto mismatchPlan=deepTonePlan(mismatch);
    if(!mismatchPlan||mismatchPlan->includes("level-sweep"))throw std::runtime_error("Mismatched sweep shared");
    for(auto id:{"harmonic","aliasing"}){
        auto subset=deepTonePlan(deepSelectedAnalysisPlan(base,-20,{id,"level-sweep"}));
        if(!subset||subset->tasks.size()!=2||!subset->includes(id)||!subset->includes("level-sweep"))throw std::runtime_error("Scalar-only pair not shared");
    }
    // Compare scalar-only engine with historical full-detail acquisition,
    // including exact formatting of the old level-sweep report.
    const auto& s=jobs.back().settings;
    std::ostringstream legacy;legacy.imbue(std::locale::classic());legacy<<std::fixed<<std::setprecision(8)<<"sweep_version=1\n";
    for(int db=-60;db<=0;db+=5){
        auto peak=std::pow(10.,db/20.);
        auto detailed=measureHarmonics(p,s.spec,s.frequency,peak,s.fftSize);
        auto scalar=measureHarmonicMetrics(p,s.spec,s.frequency,peak,s.fftSize);
        if(detailed.tone.thdRatio!=scalar.tone.thdRatio||detailed.thdnRatio!=scalar.thdnRatio||detailed.tone.gainDb!=scalar.tone.gainDb)throw std::runtime_error("Scalar metric changed");
        legacy<<"sweep="<<db<<','<<detailed.tone.thdRatio<<','<<detailed.thdnRatio<<','<<detailed.tone.gainDb<<'\n';
    }
    legacy<<"sweep_end=1\n";
    std::uint64_t used=0;DeepTiming oldTime,newTime,revTime;
    TimedDeepProcessor old(p,oldTime,48000),now(p,newTime,48000),rev(p,revTime,48000);
    DeepSharedTone oldPair;
    auto start=DeepClock::now();
    for(auto& j:jobs)if(exportDeepAnalysis(old,j,root/("old-"+j.id),used,nullptr,{},&oldPair)!="complete")throw std::runtime_error("Old scalar export");
    auto oldSeconds=deepSeconds(start);start=DeepClock::now();
    for(auto& j:jobs){
        std::size_t last=0;
        if(exportDeepAnalysis(now,j,root/("new-"+j.id),used,nullptr,[&](auto done,auto total){
            if(done!=last+1||done>total)throw std::runtime_error("Scalar progress");last=done;
        },&*plan)!="complete"||last!=deepGridCells(j)||
           deepCheckpointRead(root/("new-"+j.id)/"measurement.txt")!=deepCheckpointRead(root/("old-"+j.id)/"measurement.txt"))throw std::runtime_error("Scalar shared record changed");
    }
    auto newSeconds=deepSeconds(start);
    if(deepCheckpointRead(root/"new-level-sweep"/"measurement.txt")!=legacy.str())throw std::runtime_error("Legacy sweep mismatch");
    for(auto id:{"harmonic","aliasing"}){
        auto subset=deepSelectedAnalysisPlan(base,-20,{"level-sweep",id});
        auto subsetPlan=deepTonePlan(subset);
        DeepTiming t;TimedDeepProcessor timed(p,t,48000);
        for(auto& j:subset)if(exportDeepAnalysis(timed,j,root/(std::string(id)+"-subset-"+j.id),used,nullptr,{},&*subsetPlan)!="complete"||
            deepCheckpointRead(root/(std::string(id)+"-subset-"+j.id)/"measurement.txt")!=deepCheckpointRead(root/("old-"+j.id)/"measurement.txt"))
            throw std::runtime_error("Scalar subset shared record changed");
        if(t.prepareCalls!=13||subsetPlan->acquisitionTask!="level-sweep")throw std::runtime_error("Scalar subset acquisition count");
    }
    auto reversePlan=deepTonePlan(jobs);
    for(auto it=jobs.rbegin();it!=jobs.rend();++it)
        if(exportDeepAnalysis(rev,*it,root/("rev-"+it->id),used,nullptr,{},&*reversePlan)!="complete"||
           deepCheckpointRead(root/("rev-"+it->id)/"measurement.txt")!=deepCheckpointRead(root/("old-"+it->id)/"measurement.txt"))throw std::runtime_error("Reverse scalar sharing changed record");
    if(oldTime.prepareCalls!=14||oldTime.resetCalls!=14||newTime.prepareCalls!=13||newTime.resetCalls!=13||
       oldTime.samples-newTime.samples!=64512||revTime.samples!=newTime.samples||
       reversePlan->acquisitionTask!="level-sweep"||std::abs(newTime.setup-newTime.prepareSeconds-newTime.resetSeconds)>1e-9)throw std::runtime_error("Scalar acquisition/count mismatch");
    std::cout<<"shared_scalar_frames_before="<<oldTime.samples<<" after="<<newTime.samples<<" prepare_before="<<oldTime.prepareCalls<<" after="<<newTime.prepareCalls<<" wall_before="<<oldSeconds<<" after="<<newSeconds<<"\n";
    // Legacy full-details work vs scalar-only host computation, same DSP frames.
    DeepTiming fullTime,scalarTime;TimedDeepProcessor full(p,fullTime,48000),scalar(p,scalarTime,48000);
    auto before=DeepClock::now();
    double sum1=0,sum2=0;
    for(int i=0;i<3;++i)for(int db=-60;db<=0;db+=5)sum1+=measureHarmonics(full,s.spec,s.frequency,std::pow(10.,db/20.),s.fftSize).tone.thdRatio;
    auto fullSeconds=deepSeconds(before);before=DeepClock::now();
    for(int i=0;i<3;++i)for(int db=-60;db<=0;db+=5)sum2+=measureHarmonicMetrics(scalar,s.spec,s.frequency,std::pow(10.,db/20.),s.fftSize).tone.thdRatio;
    auto scalarSeconds=deepSeconds(before);
    if(sum1!=sum2||fullTime.samples!=scalarTime.samples)throw std::runtime_error("Scalar benchmark metric mismatch");
    std::cout<<"scalar_detail_wall_before="<<fullSeconds<<" after="<<scalarSeconds<<" frames="<<scalarTime.samples<<"\n";
    for(bool repeatFixed:{false,true}){
        auto data=root/(repeatFixed?"repeat":"shared");
        std::vector<std::string> args={"48000","512","16384","-20","500",deepUtf8(data),"-","-","--levels","-20,-18","--training","sine","--seconds","0.25","--tests","level-sweep,harmonic,aliasing"};
        if(repeatFixed)args.push_back("--repeat-fixed");
        auto options=parseDeepOptions(args);
        DeepDataset dataset(options,"test","fixture",0,"Scalar fixture","test","fixture");
        auto point=dataset.beginPoint();dataset.capturePoint(p,point,{},"");dataset.finish();
        auto rows=deepCheckpointRead(data/"timings.csv");
        if((rows.find("shared-tone-acquired,level-sweep")!=std::string::npos)==repeatFixed||
           rows.find("adapter_prepare_calls,adapter_reset_calls,adapter_prepare_seconds,adapter_reset_seconds")==std::string::npos||
           !deepfs::exists(data/"COMPLETE"))throw std::runtime_error("Scalar scheduler/timing policy");
    }
    deepfs::remove_all(root);
}
static void testResetQualification(){
    using namespace opa;
    struct Fixture final:Processor{
        double z=0;bool changing=false,silent=false;unsigned resets=0;std::size_t delay=0;
        void prepare(ProcessSpec)override{}
        void reset()override{z=changing?0.01*++resets:0;}
        void process(std::span<double> x)override{for(auto& v:x){z=.99*z+.01*v;v=silent?0:std::tanh(z+v);}}
        std::size_t latency()const override{return delay;}
        ResetBreakdown lastResetBreakdown()const override{return {.001,.002,1,0};}
    } p;
    ProcessSpec spec{48000,127};
    auto full=[&]{p.reset();};
    auto good=[&]{p.reset();return true;};
    auto bad=[&]{return true;};
    auto match=qualifyReset(p,spec,full,good);
    if(!match.accepted()||match.fullCalls!=2||match.lightCalls!=3)throw std::runtime_error("Qualified reset rejected or redundant full reset");
    unsigned lightAttempts=0;
    auto finalFailure=qualifyReset(p,spec,full,[&]{if(++lightAttempts==3)return false;return good();});
    if(finalFailure.accepted()||finalFailure.status!="light-reset-final-unavailable"||finalFailure.fullCalls!=3)throw std::runtime_error("Final light reset failure not restored");
    auto mismatch=qualifyReset(p,spec,full,bad);
    if(mismatch.status!="light-reset-mismatch"||mismatch.maxDifference<=0)throw std::runtime_error("Uncleared memory accepted");
    if(qualifyReset(p,spec,full,[]{return false;}).status!="light-reset-unavailable")throw std::runtime_error("Unavailable reset accepted");
    p.changing=true;if(qualifyReset(p,spec,full,good).status!="full-reset-not-repeatable")throw std::runtime_error("Unrepeatable baseline accepted");
    p.changing=false;p.silent=true;if(qualifyReset(p,spec,full,good).status!="no-observable-output")throw std::runtime_error("Silent qualification accepted");
    p.silent=false;p.delay=48001;if(qualifyReset(p,spec,full,good).status!="latency-too-long")throw std::runtime_error("Long latency qualification accepted");
    DeepTiming timing;TimedDeepProcessor timed(p,timing,48000);timed.reset();timed.reset();
    if(timing.resetCalls!=2||timing.resetDetail.fullCalls!=2||timing.resetDetail.lightCalls!=0||timing.resetDetail.flushSeconds!=.002||timing.resetDetail.hostSeconds!=.004)throw std::runtime_error("Reset breakdown not accumulated");
    auto args=std::vector<std::string>{"48000","127","4096","-18","1000","reset-fixture","-","-","--try-light-reset"};
    auto plan=parseDeepOptions(args);if(!plan.tryLightReset||plan.resumeRequest.back()!="--try-light-reset")throw std::runtime_error("Reset option lost");
    args.push_back("--try-light-reset");bool rejected=false;try{parseDeepOptions(args);}catch(const std::invalid_argument&){rejected=true;}if(!rejected)throw std::runtime_error("Duplicate reset flag accepted");
    std::cout<<"reset_qualification_fixture=passed\n";
}
class TransientHistoryFixture final:public opa::Processor{
    double envelope=0;
public:
    unsigned resets=0;
    void prepare(opa::ProcessSpec)override{}
    void reset()override{envelope=0;++resets;}
    std::size_t latency()const override{return 0;}
    void process(std::span<double> b)override{
        for(auto& x:b){envelope=std::max(std::abs(x),envelope*.9998);x/=1+5*envelope;}
    }
};
static void testTransientHistory(){
    using namespace opa;
    for(double rate:{44100.,48000.,96000.}){
        ProcessSpec spec{rate,127};TransientHistoryFixture p;
        auto r=makeTransientHistory(spec,false);renderTransientHistory(p,spec,r);
        if(p.resets!=1||r.output.size()%127||r.events.empty())throw std::runtime_error("Transient continuity");
        std::vector<TransientEvent> bursts;
        for(auto e:r.events)if(e.label=="history_burst")bursts.push_back(e);
        if(bursts.size()!=4)throw std::runtime_error("Transient history schedule");
        auto a=bursts.front(),b=bursts.back();
        if(a.frames!=b.frames||!std::equal(r.input.begin()+a.start,r.input.begin()+a.start+a.frames,r.input.begin()+b.start))throw std::runtime_error("History comparison inputs differ");
        if(std::abs(transientCycleGain(r,a.start,r.output)-transientCycleGain(r,b.start,r.output))<.1)throw std::runtime_error("History dependence not captured");
    }
    auto root=deepfs::current_path()/"deep-transient-history-fixture";deepfs::remove_all(root);deepfs::create_directory(root);
    TransientHistoryFixture p;std::uint64_t used=0;ProbeSettings s;s.spec={48000,512};
    auto jobs=deepSelectedAnalysisPlan(s,-18,{"transient-history"});
    unsigned cells=0;
    auto result=exportDeepAnalysis(p,jobs.front(),root/"history",used,nullptr,[&](auto done,auto total){if(total!=2)throw std::runtime_error("Transient progress");cells=done;});
    if(result!="complete"||cells!=2||p.resets!=2||!deepHasMarker(deepCheckpointRead(root/"history"/"measurement.txt"),"transient_history_end")||!deepfs::exists(root/"history"/"broadband-output.wav")||!deepfs::exists(root/"history"/"carrier-cycle-gain.csv"))throw std::runtime_error("Transient history export");
    deepfs::remove_all(root);
}
static void testRateModeMatrix(){
    using namespace opa;
    auto root=deepfs::current_path()/"deep-matrix-fixture";deepfs::remove_all(root);
    std::vector<std::string> args={"48000","127","4096","-18","1000",deepUtf8(root),"0","0,.5","--axis","1","0,1","--training","sine","--seconds",".25","--sample-rates","48000,96000","--oversampling-axis","2","0,1","--tests","linear,transient-history","--extended-bandwidth","--reference-transients","48000","0"};
    auto plan=parseDeepMatrix(args);
    if(!plan.matrix||plan.children.size()!=4||plan.points()!=16||plan.analyses()!=28||plan.children[0].selectedTests!=std::vector<std::string>{"transient-history"}||plan.children[1].selectedTests.size()!=2||plan.children[2].settings.spec.sampleRate!=96000||plan.children[3].controls(3)!=std::vector<std::pair<unsigned,double>>{{0,.5},{1,1},{2,1}})throw std::runtime_error("Matrix expansion");
    auto normal=deepSelectedAnalysisPlan(plan.children.back().settings,-18,{"frequency-sweep","aliasing"});
    auto extended=deepSelectedAnalysisPlan(plan.children.back().settings,-18,{"frequency-sweep","aliasing"},"standard",true);
    if(normal[0].settings.frequencyStop!=10000||extended[0].settings.frequencyStop!=40000||extended[1].settings.frequency!=17000||normal[1].settings.frequency==extended[1].settings.frequency)throw std::runtime_error("Extended bandwidth");
    for(auto replacement:{"48000,48000","48000,12345"}){
        auto invalid=args;
        auto pos=std::find(invalid.begin(),invalid.end(),"--sample-rates");*(pos+1)=replacement;
        bool rejected=false;try{parseDeepMatrix(invalid);}catch(const std::exception&){rejected=true;}
        if(!rejected)throw std::runtime_error("Invalid sample rates accepted");
    }
    // Execute two rates x two fixed modes with one baseline point per cell,
    // using actual rate in the raw WAV and aggregating progress without a plugin.
    args={"48000","127","4096","-18","1000",deepUtf8(root),"-","-","--training","sine","--seconds",".25","--sample-rates","44100,96000","--oversampling-axis","2","0,1","--tests","-"};
    plan=parseDeepMatrix(args);
    auto target=root.parent_path()/"deep-matrix-target-fixture.bin";deepWrite(target,"fixture");
    auto identity=[&](const DeepMatrixPlan& m){return deepMatrixIdentity(m,"test",deepUtf8(target),0,"fixture","test","default");};
    DeepMatrixRun batch(plan,identity(plan));
    for(std::size_t j=0;j<plan.children.size();++j){
        auto& o=plan.children[j];TransientHistoryFixture p;
        DeepDataset ds(o,"test",deepUtf8(target),0,"matrix fixture","test","fixture","default",batch.callback(j));
        auto dir=ds.beginPoint();ds.capturePoint(p,dir,{o.oversamplingValue},"");ds.finish();batch.childFinished(ds,j);
        if(deepfs::exists(root/"COMPLETE"))throw std::runtime_error("Premature matrix completion");
        auto wav=readDeepWav(dir/"sine-input.wav");
        if(wav.rate!=static_cast<unsigned>(o.settings.spec.sampleRate))throw std::runtime_error("Matrix rate not reflected in WAV");
        auto manifest=deepCheckpointRead(o.folder/"manifest.csv");
        if(manifest.find("oversampling_parameter_id,") == std::string::npos||manifest.find("oversampling_requested_value,"+deepDecimal(o.oversamplingValue))==std::string::npos)throw std::runtime_error("Missing mode metadata");
    }
    batch.finish();auto p=deepReadProgress(root,plan.points(),plan.units());
    if(!deepfs::exists(root/"COMPLETE")||p.points!=plan.points()||p.units!=plan.units())throw std::runtime_error("Matrix aggregate progress");
    // Simulate interrupted root after two fully committed child datasets:
    // verified child checkpoints must be copied without rendering them again.
    deepfs::remove(root/"COMPLETE");
    for(std::size_t j=2;j<plan.children.size();++j)deepfs::remove_all(plan.children[j].folder);
    auto resumed=root.parent_path()/"deep-matrix-fixture-resumed";deepfs::remove_all(resumed);
    auto resume=parseDeepMatrix(deepResumeArguments(root,resumed));
    if(resume.children.size()!=4||!resume.children[0].matrixChildResume||resume.children[3].matrixChildResume)throw std::runtime_error("Matrix resume expansion");
    DeepMatrixRun resumedBatch(resume,identity(resume));
    for(std::size_t j=0;j<resume.children.size();++j){
        auto& o=resume.children[j];TransientHistoryFixture processor;
        DeepDataset ds(o,"test",deepUtf8(target),0,"matrix fixture","test","fixture","default",resumedBatch.callback(j));
        if(ds.completedPoints()!=(j<2?1:0))throw std::runtime_error("Matrix checkpoint not restored");
        if(!ds.completedPoints()){auto dir=ds.beginPoint();ds.capturePoint(processor,dir,{o.oversamplingValue},"");}
        ds.finish();resumedBatch.childFinished(ds,j);
    }
    resumedBatch.finish();
    if(!deepfs::exists(resumed/"COMPLETE")||deepfs::exists(root/"COMPLETE")||
       deepTreeFingerprint(resume.children[0].folder/"point-1")!=deepTreeFingerprint(plan.children[0].folder/"point-1"))throw std::runtime_error("Matrix resume changed verified source");
    SharedToneFixture nonlinear;std::ostringstream record;
    emitFrequencySweep(nonlinear,{96000,512},.5,16384,17000,40000,1,0,record,-1,nullptr,false,{},nullptr,true);
    if(record.str().find("frequency_alias_candidate=")==std::string::npos)throw std::runtime_error("Extended foldback candidates missing");
    auto tables=measurementTables(record.str(),{});if(std::none_of(tables.begin(),tables.end(),[](auto& t){return t.id=="frequency_alias_candidate";}))throw std::runtime_error("Foldback CSV missing");
    deepfs::remove_all(root);deepfs::remove_all(resumed);deepfs::remove(target);
}
int main(){try{
    testTransientHistory();
    testRateModeMatrix();
    testResetQualification();
    testSharedTone();
    testSharedGrid();
    testSharedImd();
    testScalarToneSharing();
    opa::ProcessSpec s{48000,127};opa::ReferenceGain g(.5);g.prepare(s);
    auto r=opa::captureDeepPair(g,s,.25,opa::NullSignal::pink);
    if(r.input.right.empty()||r.input.samples.size()!=r.output.samples.size()||r.preroll%127||r.active!=96000||r.output.latency)return 1;
    for(std::size_t i=0;i<r.input.samples.size();++i)
        if(r.output.samples[i]!=.5*r.input.samples[i]||r.output.right[i]!=.5*r.input.right[i])return 2;
    if(!std::all_of(r.input.samples.begin(),r.input.samples.begin()+r.preroll,[](double x){return x==0;}))return 3;
    auto o=opa::parseDeepOptions({"48000","127","4096","-18","1000","dataset","0","0, 0.5, 1"});
    if(o.values.size()!=3||o.values[1]!=.5||opa::deepTimeoutMinutes(o)!=360)return 4;
    bool rejected=false;try{opa::parseDeepOptions({"48000","127","4096","-18","1000","dataset","0","0,0"});}catch(...){rejected=true;}
    if(!rejected)return 5;
    auto grid=opa::parseDeepOptions({"48000","127","4096","-18","1000","dataset","0","0.25,0.75","--axis","1","0,0.5","--levels","-24,-12","--training","sine,white","--seconds","0.25"});
    if(grid.pointCount()!=4||grid.controls(2)!=std::vector<std::pair<unsigned,double>>{{0,.75},{1,0}}||grid.levels.size()!=2||grid.seconds!=.25)return 7;
    auto shortPair=opa::captureDeepPair(g,s,.25,opa::NullSignal::sine,.25,3000.);
    if(shortPair.active!=12000)return 8;
    auto invalid=[&](std::vector<std::string> extra){
        auto args=std::vector<std::string>{"48000","127","4096","-18","1000","dataset","0","0,0.5,1"};
        args.insert(args.end(),extra.begin(),extra.end());
        try{opa::parseDeepOptions(args);return false;}catch(...){return true;}
    };
    if(!invalid({"--axis","0","0,1"})||!invalid({"--training","pink"})||!invalid({"--levels","1"})||!invalid({"--seconds","11"})||!invalid({"--axis","1","0,1,2,3,4,5,6,7,8,9,10,11"}))return 9;
    auto core=opa::deepAnalysisPlan(grid.settings,-18,"core"),full=opa::deepAnalysisPlan(grid.settings,-18,"full");
    if(core.size()!=8||full.size()!=24||!opa::deepAnalysisPlan(grid.settings,-18,"none").empty())return 10;
    for(auto& job:full)if(job.settings.fftSize!=16384||job.settings.spec.blockSize!=127||job.marker.empty())return 11;
    // Comprehensive capture retains 24 tasks but the ramp must export a
    // separate settled curve, not an unqualified transient compressor fit.
    auto rampJob=std::find_if(full.begin(),full.end(),[](const auto& j){return j.id=="dynamics-ramp";});
    auto staticRoot=opa::deepfs::current_path()/"deep-static-compression-test";
    opa::deepfs::remove_all(staticRoot);std::uint64_t used=0;
    if(rampJob==full.end()||opa::exportDeepAnalysis(g,*rampJob,staticRoot,used)!="complete")return 35;
    std::ifstream recordFile(staticRoot/"measurement.txt");std::string record((std::istreambuf_iterator<char>(recordFile)),{});
    recordFile.close(); // Windows does not allow deleting an open file.
    if(!opa::deepHasMarker(record,"static_compressor_end")||!opa::deepHasMarker(record,"static_compressor_all_settled")||
       record.find("static_compressor_fit_valid=0")==std::string::npos||record.find("compressor_fit_source=transient_ramp_not_static")==std::string::npos||
       !opa::deepfs::exists(staticRoot/"static_compressor_point.csv")||!opa::deepfs::exists(staticRoot/"effective_compression_ratio.csv")||!opa::deepfs::exists(staticRoot/"effective_compression_regression.csv")||
       !opa::deepHasMarker(record,"effective_compression_end")||record.find("effective_compression_valid_count=60")==std::string::npos||record.find("effective_compression_regression_valid_count=61")==std::string::npos||!opa::deepHasMarker(record,"dynamic_capture_end"))return 36;
    {std::ifstream f(staticRoot/"effective_compression_ratio.csv");std::string row;int count=0;
     if(!std::getline(f,row)||row.find("effective_ratio_or_zero,slope_valid,ratio_valid,status_code")==std::string::npos)return 67;
     while(std::getline(f,row)){++count;if(row.find(",1,1,0")==std::string::npos) return 68;}
     if(count!=60)return 69;}
    opa::deepfs::remove_all(staticRoot);
    // Every preset must also parse at the supported extreme sample rates.
    for(double rate:{8000.,192000.}){auto spec=grid.settings;spec.spec.sampleRate=rate;spec.frequency=rate/3;auto tasks=opa::deepAnalysisPlan(spec,-18,"full");if(tasks.size()!=24)return 12;}
    if(!invalid({"--analysis","bogus"})||!invalid({"--axis","1","0,1,2","--analysis","full"}))return 13;
    // Regression for the reported five-position stereo Focus capture and the
    // rejected 5 x 5 full grid. The UI uses this same worker parser.
    auto oneAxis=opa::parseDeepOptions({"48000","512","65536","-18","1000","dataset","1","0,0.3,0.5,0.7,1","--levels","-18","--training","sweep,multitone","--seconds","2","--analysis","full"});
    if(oneAxis.pointCount()!=5||oneAxis.levels.size()!=1||oneAxis.training.size()+1!=3||oneAxis.analysis!="full"||opa::deepTimeoutMinutes(oneAxis)!=360)return 31;
    std::vector<std::string> focusGrid={"48000","512","65536","-18","1000","dataset","1","0,0.3,0.5,0.7,1","--axis","2","0,0.3,0.5,0.7,1","--levels","-18","--analysis","full"};
    bool rejectedWithCount=false;
    try{opa::parseDeepOptions(focusGrid);}catch(const std::invalid_argument& e){
        auto what=std::string(e.what());
        rejectedWithCount=what.find("25 setting/level combinations")!=std::string::npos&&what.find("limit of 8")!=std::string::npos;
    }
    if(!rejectedWithCount)return 32;
    focusGrid.back()="core";auto coreGrid=opa::parseDeepOptions(focusGrid);
    if(coreGrid.pointCount()!=25||coreGrid.levels.size()!=1||coreGrid.analysis!="core"||opa::deepTimeoutMinutes(coreGrid)!=360)return 33;
    // Legacy CLI profiles retain their historical plan limits, but custom test lists
    // do not inherit the 8/32 analysis-profile caps.
    auto toast=opa::parseDeepOptions({"48000","512","65536","-18","1000","dataset","0","0,0.25,0.5,0.75,1","--axis","4","0,1","--analysis","core"});
    if(toast.pointCount()!=10||opa::deepTimeoutMinutes(toast)!=360)return 37;
    auto custom=opa::parseDeepOptions({"48000","512","65536","-18","1000","dataset","0","0,0.25,0.5,0.75,1","--axis","4","0,1","--tests","linear,dynamics-step"});
    if(custom.pointCount()!=10||custom.analysisPlan(-18).size()!=2||opa::deepWorkUnits(custom)!=61)return 38;
    if(!invalid({"--tests","linear,linear"})||!invalid({"--tests","invalid"})||!invalid({"--analysis","full","--tests","linear"}))return 45;
    auto all=opa::deepAnalysisIds();if(all.size()!=26||opa::deepSelectedAnalysisPlan(o.settings,-18,all).size()!=26)return 46;
    // Density policies modify only the explicitly selected grids. Fixed-range
    // tests are scheduled once per setting by default, not by raw input level.
    auto once=opa::parseDeepOptions({"48000","512","65536","-18","1000","dataset","-","-","--levels","-24,-12","--tests","linear,static-compression,frequency-sweep,distortion-map,imd-map"});
    auto repeat=opa::parseDeepOptions({"48000","512","65536","-18","1000","dataset","-","-","--levels","-24,-12","--tests","linear,static-compression,frequency-sweep,distortion-map,imd-map","--repeat-fixed"});
    if(once.testsPerPoint()!=7||repeat.testsPerPoint()!=10||once.scheduledAnalysis(0).size()!=5||once.scheduledAnalysis(1).size()!=2)return 53;
    auto compact=once;compact.density="compact";auto fine=once;fine.density="fine";auto adaptive=once;adaptive.density="adaptive";
    if(!(compact.gridCellsPerPoint()<once.gridCellsPerPoint()&&once.gridCellsPerPoint()<fine.gridCellsPerPoint())||
       !adaptive.scheduledAnalysis(0)[2].adaptiveFrequency||!once.scheduledAnalysis(0)[1].settingScoped||
       !repeat.scheduledAnalysis(0)[1].settingScoped)return 54;
    if(!invalid({"--density","fast"})||!invalid({"--density","compact"})||!invalid({"--repeat-fixed"}))return 55;
    // Observation options are carried into actual jobs and checkpoint requests.
    auto customized=opa::parseDeepOptions({"48000","127","4096","-18","1000","dataset","-","-","--tests","static-compression,dynamics-step,dynamics-ramp","--static-observation","-30","-18","3","0.3","1.2","0.01","fixed","--step-observation","-45","-5","1","2","12","0.03","--ramp-observation","-50","-10","0.5","3","4"});
    auto dynJobs=customized.scheduledAnalysis(0);
    auto dynSchedule=opa::staticObservationSchedule(dynJobs[0].settings.spec,dynJobs[0].settings.frequency,dynJobs[0].staticObservation);
    if(std::abs(customized.staticAudioSecondsPerPoint()-10*dynSchedule.maxWindows*dynSchedule.windowSeconds)>1e-9)return 74;
    if(dynJobs.size()!=3||opa::deepGridCells(dynJobs[0])!=10||dynJobs[0].staticObservation.adaptive||
       dynJobs[0].staticObservation.tolerance!=.01||dynJobs[1].settings.release!=12||dynJobs[1].dynamicsTolerance!=.03||
       dynJobs[2].settings.lowDb!=-50||dynJobs[2].settings.hold!=3||dynJobs[0].options.find("--static-observation")==std::string::npos)return 70;
    if(!invalid({"--tests","static-compression","--static-observation","-20","0","3","0.3","1","0.02","adaptive"})||
       !invalid({"--tests","static-compression","--static-observation","-20","0","2","3","1","0.02","adaptive"})||
       !invalid({"--tests","static-compression","--static-observation","-20","0","2","0.3","31","0.02","adaptive"})||
       !invalid({"--tests","linear","--static-observation","-20","0","2","0.3","1","0.02","adaptive"})||
       !invalid({"--tests","dynamics-step","--step-observation","-36","-6","30","30","60","0.1"})||
       !invalid({"--tests","dynamics-ramp","--ramp-observation","-36","-6","0.5","31","1"})||
       !invalid({"--tests","dynamics-step","--step-observation","-36","-6","0.5","1","3","0"}))return 71;
    auto customRoot=opa::deepfs::current_path()/"deep-custom-observation-fixture";opa::deepfs::remove_all(customRoot);
    std::size_t plateauProgress=0;used=0;
    if(opa::exportDeepAnalysis(g,dynJobs[0],customRoot,used,nullptr,[&](auto done,auto total){if(total!=10||done!=++plateauProgress)throw std::runtime_error("Plateau progress");})!="complete"||plateauProgress!=10||
       !opa::deepfs::exists(customRoot/"static_compressor_observation.csv"))return 72;
    auto customRecord=opa::deepCheckpointRead(customRoot/"measurement.txt");
    if(customRecord.find("static_compressor_adaptive=0")==std::string::npos||customRecord.find("effective_compression_interval_count=4")==std::string::npos||
       customRecord.find("effective_compression_regression_count=5")==std::string::npos)return 73;
    opa::deepWrite(customRoot/"resume-request.txt",opa::deepRequestText(customized.resumeRequest,false));
    auto resumedConfig=opa::parseDeepOptions(opa::deepResumeArguments(customRoot,customRoot.parent_path()/"custom-resumed"));
    if(resumedConfig.resumeRequest!=customized.resumeRequest||resumedConfig.staticObservation.adaptive||
       resumedConfig.stepObservation.release!=12||resumedConfig.rampObservation.hold!=3)return 75;
    opa::deepfs::remove_all(customRoot);
    // Progress uses actual completed work, survives partial status writes, and never marks a dataset complete.
    auto progressRoot=opa::deepfs::current_path()/"deep-progress-test-fixture";
    opa::deepfs::remove_all(progressRoot);
    auto progressPlan=opa::parseDeepOptions({"48000","127","4096","-18","1000",opa::deepUtf8(progressRoot),"0","0,1","--training","sine","--seconds","0.25"});
    if(opa::deepWorkUnits(progressPlan)!=7||opa::deepWorkUnits(toast)!=121)return 39;
    opa::DeepDataset dataset(progressPlan,"test","fixture",0,"Gain","test","fixture");
    auto snapshot=opa::deepReadProgress(progressRoot,2,7);
    if(snapshot.points||snapshot.units||snapshot.phase!="Preparing setting")return 40;
    for(int point=0;point<2;++point){
        auto dir=dataset.beginPoint();
        dataset.capturePoint(g,dir,{double(point)},"");
        snapshot=opa::deepReadProgress(progressRoot,2,7,snapshot);
        if(snapshot.points!=point+1||snapshot.units!=3*(point+1)||opa::deepfs::exists(progressRoot/"COMPLETE"))return 41;
    }
    dataset.finish();
    snapshot=opa::deepReadProgress(progressRoot,2,7,snapshot);
    if(snapshot.points!=2||snapshot.units!=7||snapshot.phase!="Complete"||!opa::deepfs::exists(progressRoot/"COMPLETE"))return 42;
    {std::ofstream out(progressRoot/"progress.csv",std::ios::app);out<<"99,99,invalid\n2,7,truncated";}
    snapshot=opa::deepReadProgress(progressRoot,2,7,snapshot);
    if(snapshot.phase!="Complete")return 43;
    // A bounded progress read must still see the newest complete event in a long journal.
    {std::ofstream out(progressRoot/"progress.csv",std::ios::binary|std::ios::trunc);for(int i=0;i<2000;++i)out<<"0,0,grid-cell "<<i<<"\r\n";out<<"2,7,Complete\r\n2,7,partial";}
    auto tail=opa::deepReadProgress(progressRoot,2,7);
    if(tail.phase!="Complete"||tail.points!=2||tail.units!=7)return 56;
    {std::ofstream out(progressRoot/"progress.csv",std::ios::trunc);out<<"0,2,distortion-map: 9/60 cells,9,60\n0,2,bad,61,60\n0,2,partial,10";}
    auto sub=opa::deepReadProgress(progressRoot,2,7);
    if(sub.cellDone!=9||sub.cellTotal!=60||sub.units!=2)return 57;
    if(opa::deepRemainingSeconds(10,0,60,0)||opa::deepRemainingSeconds(10,5,900,600)!=300||
       opa::deepRemainingSeconds(10,9,1600,1200)||opa::deepRemainingSeconds(10,10,1200,1200)!=0)return 44;
    {std::ifstream f(progressRoot/"timings.csv");std::string text((std::istreambuf_iterator<char>(f)),{});
     if(text.find("adapter_process_seconds")==std::string::npos||text.find(",generated,opa-stim-v1-")==std::string::npos||
        text.find(",memory,opa-stim-v1-")==std::string::npos||text.find("setting-total")==std::string::npos)return 52;}
    opa::deepfs::remove_all(progressRoot);
    // Resume only fully committed points from a matching target/state/plan.
    auto recoveryRoot=opa::deepfs::current_path()/"deep-recovery-test-fixture";
    opa::deepfs::remove_all(recoveryRoot);opa::deepfs::create_directory(recoveryRoot);
    auto target=recoveryRoot/"plugin.bin",base=recoveryRoot/"base.state",source=recoveryRoot/"original",dest=recoveryRoot/"resumed";
    opa::deepWrite(target,"fixture-plugin");opa::deepWrite(base,"fixture-state");
    auto savedPlan=opa::parseDeepOptions({"48000","127","4096","-18","1000",opa::deepUtf8(source),"0","0,0.5,1","--training","sine","--seconds","0.25","--tests","linear","--state",opa::deepUtf8(base)});
    {
        opa::DeepDataset original(savedPlan,"test",opa::deepUtf8(target),0,"Gain","test","fixture");
        if(original.baseState()!=source/"resume-base.state")return 58;
        original.capturePoint(g,original.beginPoint(),{0},"");
        auto interrupted=original.beginPoint();opa::deepWrite(interrupted/"partial.txt","partial");
    }
    auto savedMarker=opa::deepCheckpointRead(source/"point-1/POINT_COMPLETE");
    // Global indexes may have been interrupted; local checkpoint rows are authoritative.
    opa::deepWrite(source/"captures.csv","truncated");opa::deepWrite(source/"analyses.csv","truncated");
    opa::deepfs::remove(base);
    auto resume=opa::parseDeepOptions(opa::deepResumeArguments(source,dest));
    {
        opa::DeepDataset recovered(resume,"test",opa::deepUtf8(target),0,"Gain","test","fixture");
        if(recovered.completedPoints()!=1||opa::deepfs::exists(dest/"point-2")||
           opa::deepCheckpointRead(dest/"point-1/POINT_COMPLETE")!=savedMarker||
           opa::deepReadProgress(dest,3,13).units!=4)return 59;
        recovered.capturePoint(g,recovered.beginPoint(),{.5},"");
        recovered.capturePoint(g,recovered.beginPoint(),{1},"");recovered.finish();
    }
    if(!opa::deepfs::exists(dest/"COMPLETE")||opa::deepfs::exists(source/"COMPLETE")||
       !opa::deepfs::exists(source/"point-2/partial.txt")||opa::deepCheckpointRead(source/"captures.csv")!="truncated")return 60;
    auto restoredRows=opa::deepCheckpointRead(dest/"captures.csv");
    auto restoredAnalyses=opa::deepCheckpointRead(dest/"analyses.csv");
    if(std::count(restoredRows.begin(),restoredRows.end(),'\n')!=7||std::count(restoredAnalyses.begin(),restoredAnalyses.end(),'\n')!=4)return 61;
    auto fails=[&](const std::string& name,const std::string& version="test"){
        try{auto plan=opa::parseDeepOptions(opa::deepResumeArguments(source,recoveryRoot/name));
            opa::DeepDataset d(plan,"test",opa::deepUtf8(target),0,"Gain",version,"fixture");return false;}
        catch(...){return true;}
    };
    if(!fails("version-mismatch","other"))return 62;
    opa::deepWrite(target,"changed-plugin");if(!fails("plugin-mismatch"))return 63;opa::deepWrite(target,"fixture-plugin");
    opa::deepWrite(source/"resume-base.state","bad state");if(!fails("state-mismatch"))return 64;opa::deepWrite(source/"resume-base.state","fixture-state");
    opa::deepWrite(source/"point-1/sine-output.wav","corrupt");if(!fails("corrupt-point"))return 65;
    bool completeRejected=false;try{opa::deepResumeArguments(dest,recoveryRoot/"complete-copy");}catch(...){completeRejected=true;}
    if(!completeRejected)return 66;
    opa::deepfs::remove_all(recoveryRoot);
    // Execute the individually selected tests rather than only validating their IDs.
    auto selectedPlan=opa::parseDeepOptions({"48000","127","4096","-18","1000",opa::deepUtf8(progressRoot),"-","-","--training","sine","--seconds","0.25","--levels","-24,-12","--tests","linear,static-compression"});
    opa::DeepDataset selected(selectedPlan,"test","fixture",0,"Gain","test","fixture");
    selected.capturePoint(g,selected.beginPoint(),{},"");selected.finish();
    auto result=opa::deepReadProgress(progressRoot,1,9);
    if(result.points!=1||result.units!=9||!opa::deepfs::exists(progressRoot/"point-1/analyses/level-1/static-compression/static_compressor_point.csv")||
       !opa::deepfs::exists(progressRoot/"point-1/analyses/level-1/static-compression/effective_compression_ratio.csv")||
       opa::deepfs::exists(progressRoot/"point-1/analyses/level-1/dynamics-ramp")||
       opa::deepfs::exists(progressRoot/"point-1/analyses/level-2/static-compression")||
       !opa::deepfs::exists(progressRoot/"point-1/analyses/level-2/linear/measurement.txt"))return 47;
    opa::deepfs::remove_all(progressRoot);
    // Stimulus cache hits must preserve the exact input float32 waveform and never
    // reuse plugin output. A corrupt persistent entry regenerates, not silently loads.
    auto cacheRoot=opa::deepfs::current_path()/"deep-stimulus-cache-fixture";
    opa::deepfs::remove_all(cacheRoot);
    opa::DeepStimulusLibrary cache(cacheRoot);
    for(auto signal:{opa::NullSignal::sweep,opa::NullSignal::multitone,opa::NullSignal::white,opa::NullSignal::pink,opa::NullSignal::sine,opa::NullSignal::impulse}){
        auto uncached=opa::makeNullSignal(s,.25,1000,signal,.25,signal==opa::NullSignal::pink?0x6d2b79f5u:0xabc12345u);
        opa::makeStereoNullSignal(uncached,12000);
        for(auto& v:uncached.samples)v=static_cast<float>(v);
        for(auto& v:uncached.right)v=static_cast<float>(v);
        auto fresh=cache.get(s,.25,1000,signal,.25,true);
        auto memory=cache.get(s,.25,1000,signal,.25,true);
        opa::DeepStimulusLibrary second(cacheRoot);
        auto disk=second.get(s,.25,1000,signal,.25,true);
        if(fresh.origin!="generated"||memory.origin!="memory"||memory.audio.get()!=fresh.audio.get()||
           disk.audio->samples!=uncached.samples||disk.audio->right!=uncached.right||
           (std::endian::native==std::endian::little&&disk.origin!="disk"))return 48;
    }
    auto fresh=cache.get(s,.25,1000,opa::NullSignal::sine,.25,true);
    if(std::endian::native==std::endian::little){
        std::ofstream damaged(cacheRoot/(fresh.id+".stim"),std::ios::binary|std::ios::trunc);damaged<<"bad";damaged.close();
        opa::DeepStimulusLibrary repair(cacheRoot);auto repaired=repair.get(s,.25,1000,opa::NullSignal::sine,.25,true);
        if(repaired.origin!="generated"||repaired.audio->samples!=fresh.audio->samples)return 49;
    }
    auto other=cache.get(s,.125,1000,opa::NullSignal::sine,.25,true);if(other.id==fresh.id||other.audio->samples==fresh.audio->samples)return 50;
    opa::SineStimulusCache tones;auto referenceTone=opa::sine(65536,137,.25);
    {opa::SineCacheScope scope(tones);auto a=opa::sine(65536,137,.25),b=opa::sine(65536,137,.25);
     a[0]=1.;if(b!=referenceTone||tones.hits!=1||tones.misses!=1)return 51;}
    opa::deepfs::remove_all(cacheRoot);
    auto replay=opa::replayDeepInput(g,s,r.input);
    if(replay.samples!=r.output.samples||replay.right!=r.output.right)return 14;
    auto metrics=opa::deepError(r.output.samples,replay.samples);
    if(!metrics.perfect||metrics.silent)return 15;
    replay.samples[0]=.125;
    if(opa::deepError(r.output.samples,replay.samples).peak!=.125)return 16;
    // Two manual points, simulated interface loopback with known independent
    // channel delays and gain. No physical-device claim from this fixture.
    auto root=opa::deepfs::current_path()/"hardware-deep-test-fixture";
    opa::deepfs::remove_all(root);
    opa::HardwareDeepDataset hw(root,s,"fixture route","fixture gain","calibration fixture",7,11,true,-18,2,false,"test");
    for(int point=0;point<2;++point){
        hw.begin(point?"Gain=0.5":"Gain=0.25");
        for(int i=0;i<3;++i){
            auto x=hw.stimulus(i);auto plan=opa::makeHardwareNullPlan(x,7,11,true);
            auto n=plan.stimulus.samples.size();opa::NullAudio a{48000,0,plan.stimulus.samples,plan.right},b{48000,0,std::vector<double>(n),std::vector<double>(n)};
            for(std::size_t j=0;j<n;++j){
                if(j>=7)b.samples[j]=.5*static_cast<float>(a.samples[j-7]);
                if(j>=11)b.right[j]=.5*static_cast<float>(a.right[j-11]);
            }
            hw.append({std::move(a),std::move(b),48000,96000});
        }
        bool complete=hw.finishPoint();
        if(complete!=(point==1)||opa::deepfs::exists(root/"COMPLETE")!=complete)return 17;
    }
    auto src=root/"point-2"/"pink-input.wav",report=root/"comparison";
    auto validation=opa::parseDeepValidation({"48000","512","4096","-18","1000",opa::deepUtf8(src),opa::deepUtf8(report)});
    if(validation.spec.blockSize!=127||validation.delayL!=7||validation.delayR!=11||validation.role!="validation")return 18;
    opa::exportDeepValidation(g,validation,"fixture","test");
    if(!opa::deepfs::exists(report/"COMPLETE"))return 19;
    auto residual=opa::readDeepWav(report/"residual-aligned.wav");
    for(auto* ch:{&residual.samples,&residual.right})for(auto sample:*ch)if(sample!=0)return 20;
    opa::deepfs::remove_all(root);
    return 0;
}catch(const std::exception& e){std::cerr<<"Deep Capture regression exception: "<<e.what()<<'\n';return 6;}catch(...){return 6;}}

