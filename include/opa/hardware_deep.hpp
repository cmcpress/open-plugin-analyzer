// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/deep_capture.hpp"
#include "opa/hardware_capture.hpp"
namespace opa {
struct HardwareDeepRaw {NullAudio input,output;std::size_t preroll=0,active=0;};
class HardwareDeepDataset{
    deepfs::path folder_,pointFolder_;
    ProcessSpec spec_;
    std::string route_,name_,calibration_;
    std::size_t delayL_,delayR_,expected_,done_=0,signals_=0,analyses_=0;
    bool stereo_,core_;
    double db_;
    std::uint64_t audioBytes_=0,analysisBytes_=0;
    std::ostringstream rows_,analysisRows_;
public:
    HardwareDeepDataset(deepfs::path folder,ProcessSpec s,std::string route,std::string name,std::string calibration,std::size_t dl,std::size_t dr,bool stereo,double db,std::size_t expected,bool core,const std::string& version)
      :folder_(std::move(folder)),spec_(s),route_(std::move(route)),name_(std::move(name)),calibration_(std::move(calibration)),delayL_(dl),delayR_(dr),expected_(expected),stereo_(stereo),core_(core),db_(db){
        if(expected<1||expected>16||(core&&expected>4)||db< -100||db> -12||!std::isfinite(db)||s.sampleRate<8000||s.sampleRate>192000||s.sampleRate!=std::floor(s.sampleRate)||!s.blockSize||s.blockSize>65536||dl>s.sampleRate/2||dr>s.sampleRate/2||name_.empty())throw std::invalid_argument("Invalid hardware dataset plan");
        if(!deepfs::create_directory(folder_))throw std::runtime_error("Cannot create hardware dataset");
        std::ostringstream m;m.imbue(std::locale::classic());m<<std::setprecision(17)<<"field,value\nschema_version,4\napplication_version,"<<csvCell(version)
            <<"\ntarget_format,hardware\nplugin_name,"<<csvCell(name_)<<"\nhardware_route,"<<csvCell(route_)<<"\nsample_rate,"<<s.sampleRate<<"\nblock_size,"<<s.blockSize
            <<"\nexpected_points,"<<expected_<<"\nexpected_audio_pairs,"<<expected_*3<<"\nparameter_units,manual_operator_notes\ninput_dbfs,"<<db_
            <<"\nactive_seconds,2\nanalysis_profile,"<<(core_?"hardware_core":"none")<<"\noutput_alignment,raw_interface_path_no_converter_subtraction\n";
        deepWrite(folder_/"manifest.csv",m.str());deepWrite(folder_/"calibration.txt",calibration_);
        rows_.imbue(std::locale::classic());rows_<<std::setprecision(17)<<"point,parameter_value,role,stimulus,input_wav,output_wav,channels,frames,preroll_frames,active_frames,latency_frames,state_file,parameter_file,second_parameter_value,input_dbfs,level_index,right_latency_frames\n";
        analysisRows_<<"point,level_index,input_dbfs,analysis_id,status,relative_directory,arguments\n";
        deepWrite(folder_/"captures.csv",rows_.str());deepWrite(folder_/"analyses.csv",analysisRows_.str());
        deepWrite(folder_/"excitation-plan.csv","level_index,input_dbfs,role,stimulus,seconds\n1,"+deepDecimal(db_)+",training,sweep,2\n1,"+deepDecimal(db_)+",training,multitone,2\n1,"+deepDecimal(db_)+",validation,pink,2\n");
    }
    const deepfs::path& folder()const{return folder_;}
    std::size_t completed()const{return done_;}
    std::size_t total()const{return expected_;}
    bool core()const{return core_;}
    bool matches(ProcessSpec s,const std::string& route,const std::string& calibration,bool stereo)const{return s.sampleRate==spec_.sampleRate&&s.blockSize==spec_.blockSize&&route==route_&&calibration==calibration_&&stereo==stereo_;}
    void begin(const std::string& controls){
        if(done_>=expected_||!pointFolder_.empty()||controls.empty())throw std::runtime_error("Enter manual control settings");
        pointFolder_=folder_/("point-"+std::to_string(done_+1));
        if(!deepfs::create_directory(pointFolder_))throw std::runtime_error("Cannot create manual point");
        deepWrite(pointFolder_/"parameters.csv","id,name,value\nmanual,operator_notes,"+csvCell(controls)+"\n");
        signals_=analyses_=0;
    }
    NullAudio stimulus(std::size_t i)const{
        static const NullSignal kinds[]={NullSignal::sweep,NullSignal::multitone,NullSignal::pink};
        if(i>=3)throw std::out_of_range("Invalid hardware stimulus");
        auto x=makeNullSignal(spec_,std::pow(10.,db_/20),1000.,kinds[i],2.,i==2?0x6d2b79f5u:0xabc12345u);
        if(stereo_)makeStereoNullSignal(x,static_cast<std::size_t>(spec_.sampleRate)*2);return x;
    }
    void append(HardwareDeepRaw r){
        static const char* names[]={"sweep","multitone","pink"};
        if(pointFolder_.empty()||signals_>=3||r.input.rate!=spec_.sampleRate||r.output.rate!=r.input.rate||r.input.samples.size()!=r.output.samples.size()||r.input.samples.empty()||
           (stereo_?(r.input.right.size()!=r.input.samples.size()||r.output.right.size()!=r.output.samples.size()):(!r.input.right.empty()||!r.output.right.empty()))||
           r.preroll+r.active>r.input.samples.size())throw std::runtime_error("Invalid hardware raw pair");
        auto n=r.input.samples.size();auto bytes=112+8ull*(stereo_?2:1)*n;
        if(bytes>deepAudioBudget-audioBytes_||deepfs::space(pointFolder_).available<bytes+1024*1024)throw std::runtime_error("Hardware dataset exceeds audio budget or disk space");
        std::string name=names[signals_],prefix=pointFolder_.filename().string()+"/";
        auto in=name+"-input.wav",out=name+"-output.wav";
        writeFloatWav(pointFolder_/in,r.input.rate,r.input.samples,r.input.right);
        writeFloatWav(pointFolder_/out,r.output.rate,r.output.samples,r.output.right);
        audioBytes_+=bytes;
        rows_<<done_+1<<",,"<<(signals_==2?"validation":"training")<<','<<name<<','<<prefix<<in<<','<<prefix<<out<<','<<(stereo_?2:1)<<','<<n<<','<<r.preroll<<','<<r.active<<','<<delayL_<<",,"<<prefix<<"parameters.csv,,"<<db_<<",1,"<<(stereo_?delayR_:delayL_)<<'\n';
        ++signals_;deepWrite(folder_/"captures.csv",rows_.str());
    }
    std::vector<DeepAnalysisTask> analysisPlan()const{
        if(!core_)return {};
        ProbeSettings s;s.spec=spec_;s.fftSize=16384;s.frequency=1000;
        auto plan=deepAnalysisPlan(s,db_,"core");
        for(auto& j:plan){
            if(j.settings.extendedDynamics){j.settings.highDb=-12;j.options+=" hardware_override_high_db=-12";}
            if(j.linear)j.options+=" hardware_loopback_relative";
            if(j.settings.hammerstein)j.options+=" hardware_broadband_identification";
        }
        return plan;
    }
    void appendAnalysis(const DeepAnalysisTask& task,const std::string& raw,bool applicable){
        auto root=pointFolder_/"analyses";deepfs::create_directory(root);auto dir=root/task.id;
        std::string status="not_applicable_mono",relative;
        if(applicable){
            if(!deepHasMarker(raw,task.marker)||!deepfs::create_directory(dir))throw std::runtime_error("Incomplete hardware analysis");
            deepAnalysisWrite(dir/"measurement.txt",raw,analysisBytes_);
            for(auto& table:measurementTables(raw,{{"analysis_id",task.id},{"arguments",task.options},{"hardware_route",route_}}))
                deepAnalysisWrite(dir/(table.id+".csv"),table.csv,analysisBytes_);
            relative=pointFolder_.filename().string()+"/analyses/"+task.id;status="complete";
        }
        analysisRows_<<done_+1<<",1,"<<db_<<','<<task.id<<','<<status<<','<<relative<<','<<csvCell(task.options)<<'\n';
        ++analyses_;deepWrite(folder_/"analyses.csv",analysisRows_.str());
    }
    bool finishPoint(){
        if(signals_!=3||analyses_!=analysisPlan().size())throw std::runtime_error("Incomplete manual point");
        ++done_;pointFolder_.clear();
        if(done_==expected_){deepWrite(folder_/"COMPLETE","OPA behavioural dataset schema 4\n");return true;}return false;
    }
};
}
