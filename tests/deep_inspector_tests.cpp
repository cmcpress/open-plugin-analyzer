// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/deep_inspector.hpp"
#include "opa/hardware_deep.hpp"
#include <iostream>
int main(){try{
    using namespace opa;
    auto root=deepfs::current_path()/"deep-inspector-test-fixture";
    deepfs::remove_all(root);deepfs::create_directory(root);
    auto plugin=root/"fixture.bin";deepWrite(plugin,"gain");
    // Two complete captures, same target and readback, different known output.
    auto make=[&](const char* name,double gain,bool complete=true){
        auto folder=root/name;
        auto o=parseDeepOptions({"48000","127","4096","-18","1000",deepUtf8(folder),"-","-","--training","sine","--seconds","0.25","--tests","linear,static-compression","--static-observation","-30","-18","3","0.3","0.5","0.02","adaptive"});
        ReferenceGain p(gain);p.prepare(o.settings.spec);
        DeepDataset ds(o,"VST3",deepUtf8(plugin),0,"Reference gain","test","gain-id");
        auto dir=ds.beginPoint();deepWrite(dir/"parameters.csv","id,name,value\n0,Gain,0.5\n");
        ds.capturePoint(p,dir,{},"");
        if(complete)ds.finish();
        return folder;
    };
    auto pa=make("a",1.),pb=make("b",.5),pc=make("incomplete",1.,false);
    auto a=inspectDataset(pa),b=inspectDataset(pb),c=inspectDataset(pc);
    if(!a.structurallyComplete()||!b.structurallyComplete()||c.structurallyComplete()||!a.checkpointed||a.points.size()!=1||a.captures.rows.size()!=2||a.jobs.size()!=2)return 1;
    if(inspectorVerifyPoint(a,1).find("verified")==std::string::npos)return 2;
    auto files=inspectorFiles(a,1);
    std::string selected="point-1/analyses/level-1/linear/point.csv";
    if(std::find(files.begin(),files.end(),selected)==files.end())return 3;
    auto result=inspectorCompare(a,b,selected);
    if(result.table.rows.empty())return 4;
    for(auto& row:result.table.rows)if(std::abs(deepNumber(row[3])-20*std::log10(.5))>1e-5||row[4]!="1")return 5;
    auto ratio=inspectorCompare(a,b,"point-1/analyses/level-1/static-compression/effective_compression_ratio.csv");
    if(ratio.table.rows.size()!=4)return 6;
    for(auto& row:ratio.table.rows)if(std::abs(deepNumber(row[4]))>1e-7)return 7;
    auto reject=[&](auto fn){try{fn();return false;}catch(...){return true;}};
    if(!reject([&]{inspectorCompare(a,c,selected);})||!reject([&]{inspectorPath(pa,"../fixture.bin");})||
       !reject([&]{inspectorPath(pa,"point-1/../../fixture.bin");})||!reject([&]{inspectorPath(pa,"point-1\\parameters.csv");}))return 8;
    std::istringstream quoted("a,b\r\n1,\"x, y\nline\"\"two\"\r\n2,ok\r\n");auto qt=inspectorTable(quoted,1,1024,true);
    if(!qt.truncated||qt.rows.size()!=1||qt.rows[0][1]!="x, y\nline\"two")return 9;
    std::istringstream malformed("a,b\n1,2,3\n");
    if(!reject([&]{inspectorTable(malformed);}))return 10;
    // Alter a completed point without changing manifests; structural check
    // alone is intentionally not equivalent to fingerprint verification.
    auto target=pb/"point-1/analyses/level-1/linear/point.csv";
    auto contents=deepCheckpointRead(target);deepWrite(target,contents+"\n");
    if(!reject([&]{inspectorVerifyPoint(b,1);})||!reject([&]{inspectorCompare(a,b,selected);}))return 11;
    deepWrite(target,contents);
    auto raw=deepCheckpointRead(pb/"captures.csv");
    auto changed=raw;auto p=changed.find("training,sine");if(p==std::string::npos)return 12;changed.replace(p,13,"training,xxxx");
    deepWrite(pb/"captures.csv",changed);
    if(!reject([&]{inspectorVerifyPoint(b,1);}))return 13;
    deepWrite(pb/"captures.csv",raw);
    auto plan=deepCheckpointRead(pb/"excitation-plan.csv");auto badPlan=plan;auto planPos=badPlan.find("training,sine");badPlan.replace(planPos,13,"training,xxxx");deepWrite(pb/"excitation-plan.csv",badPlan);
    if(inspectDataset(pb).structurallyComplete())return 15;deepWrite(pb/"excitation-plan.csv",plan);
    deepWrite(pb/"point-1/sine-output.wav","bad");
    auto bad=inspectDataset(pb);if(bad.structurallyComplete()||bad.issues.empty())return 14;
    // Legacy data can be inspected without falsely claiming a fingerprint.
    auto original=deepCheckpointRead(pa/"manifest.csv");auto pos=original.find("setting_checkpoints,");auto end=original.find('\n',pos);
    original.replace(pos,end-pos,"setting_checkpoints,unavailable");deepWrite(pa/"manifest.csv",original);
    auto older=inspectDataset(pa);if(!older.structurallyComplete()||older.checkpointed||inspectorVerifyPoint(older,1).find("structural")==std::string::npos)return 16;
    // Hardware schema 4 is view-only; no plugin identity or checkpoint is asserted.
    auto hardware=root/"hardware";
    HardwareDeepDataset hw(hardware,{48000,127},"test route","reference hardware","calibration",0,0,false,-18,1,false,"test");
    hw.begin("knob = 2");
    for(int i=0;i<3;++i){NullAudio input{48000,0,std::vector<double>(32,.1)},output{48000,0,std::vector<double>(32,.05)};hw.append({input,output,4,20});}
    if(!hw.finishPoint())return 17;
    auto hd=inspectDataset(hardware);
    if(!hd.structurallyComplete()||hd.schema!=4||hd.checkpointed||!reject([&]{inspectorCompare(a,hd,selected);}))return 18;
    deepfs::remove_all(root);std::cout<<"Inspector: structure, checkpoints, strict CSV paths, matched ratio and gain comparisons passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 99;}}
