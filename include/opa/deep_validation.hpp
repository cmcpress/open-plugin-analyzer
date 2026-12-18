// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/deep_capture.hpp"
#include <bit>
#include <array>
#include <limits>
namespace opa {
// Read exactly the uncompressed float32 WAV format written by writeFloatWav.
// No resampling, normalization, or external codec dependencies.
inline NullAudio readDeepWav(const deepfs::path& path){
    std::ifstream f(path,std::ios::binary);
    auto get=[&](unsigned n){std::uint32_t v=0;for(unsigned i=0;i<n;++i){auto c=f.get();if(c==EOF)throw std::runtime_error("Truncated WAV");v|=static_cast<std::uint32_t>(c)<<(8*i);}return v;};
    auto tag=[&](const char* expected){char b[4];f.read(b,4);if(!f||std::string(b,4)!=expected)throw std::runtime_error("Expected OPA float32 WAV");};
    tag("RIFF");auto riff=get(4);tag("WAVE");tag("fmt ");if(get(4)!=16||get(2)!=3)throw std::runtime_error("Expected OPA float32 WAV");
    auto ch=get(2),rate=get(4),byteRate=get(4),align=get(2),bits=get(2);
    if((ch!=1&&ch!=2)||rate<8000||rate>192000||byteRate!=rate*4*ch||align!=4*ch||bits!=32)throw std::runtime_error("Invalid WAV format");
    tag("fact");if(get(4)!=4)throw std::runtime_error("Invalid WAV fact");auto frames=get(4);
    tag("data");auto bytes=get(4);
    if(!frames||frames>maxNullSamples||bytes!=4ull*ch*frames||riff!=48ull+bytes||deepfs::file_size(path)!=56ull+bytes)throw std::runtime_error("Invalid WAV length");
    NullAudio a{rate,0,std::vector<double>(frames)};if(ch==2)a.right.resize(frames);
    auto sample=[&]{auto v=std::bit_cast<float>(get(4));if(!std::isfinite(v))throw std::runtime_error("Non-finite WAV sample");return v;};
    for(std::size_t i=0;i<frames;++i){a.samples[i]=sample();if(ch==2)a.right[i]=sample();}
    return a;
}
inline std::vector<std::string> deepCsvRow(const std::string& line){
    std::vector<std::string> out;std::string cell;bool quoted=false;
    for(std::size_t i=0;i<line.size();++i){char c=line[i];if(c=='"'){if(quoted&&i+1<line.size()&&line[i+1]=='"'){cell+='"';++i;}else quoted=!quoted;}else if(c==','&&!quoted){out.push_back(cell);cell.clear();}else if(c!='\r'||quoted)cell+=c;}
    if(quoted)throw std::runtime_error("Malformed dataset CSV");out.push_back(cell);return out;
}
inline std::size_t deepCount(const std::string& s,std::size_t max){
    auto n=deepNumber(s);if(n<0||n>max||n!=std::floor(n))throw std::runtime_error("Invalid dataset integer");return static_cast<std::size_t>(n);
}
struct DeepValidationInput{
    NullAudio stimulus,original;
    ProcessSpec spec;
    std::size_t delayL=0,delayR=0,preroll=0,active=0;
    std::string role,stimulusName;
    deepfs::path source,folder;
    DeepOptions options;
};
inline DeepValidationInput parseDeepValidation(const std::vector<std::string>& args){
    // Same first five settings as Deep Capture, followed by chosen input WAV
    // and new report directory; the saved dataset rate/block take precedence.
    if(args.size()<7)throw std::invalid_argument("Expected settings, dataset input WAV and new report directory");
    DeepValidationInput v;v.source=deepfs::u8path(args[5]);v.folder=deepfs::u8path(args[6]);
    auto point=v.source.parent_path(),root=point.parent_path();
    if(!deepfs::is_regular_file(root/"COMPLETE"))throw std::runtime_error("Select an input WAV in a completed Deep Capture dataset");
    auto name=deepUtf8(v.source.filename());
    if(!name.ends_with("-input.wav"))throw std::runtime_error("Choose a captured -input.wav");
    auto relative=deepUtf8(point.filename())+"/"+name;
    std::ifstream manifest(root/"manifest.csv");std::string line;
    std::size_t rate=0,block=0,schema=0;
    while(std::getline(manifest,line)){auto row=deepCsvRow(line);if(row.size()!=2)continue;if(row[0]=="sample_rate")rate=deepCount(row[1],192000);else if(row[0]=="block_size")block=deepCount(row[1],65536);else if(row[0]=="schema_version")schema=deepCount(row[1],4);}
    if(rate<8000||!block||schema<1||schema>4)throw std::runtime_error("Unsupported dataset manifest");
    std::ifstream index(root/"captures.csv");if(!std::getline(index,line))throw std::runtime_error("Missing capture index");auto header=deepCsvRow(line);
    auto col=[&](const char* name){auto i=std::find(header.begin(),header.end(),name);if(i==header.end())throw std::runtime_error("Missing capture column");return static_cast<std::size_t>(i-header.begin());};
    bool found=false;std::size_t frames=0,channels=0;std::string outputName;
    while(std::getline(index,line)){
        auto row=deepCsvRow(line);if(row.size()!=header.size())throw std::runtime_error("Invalid capture row");
        if(row[col("input_wav")]!=relative)continue;
        if(found)throw std::runtime_error("Duplicate capture row");found=true;
        outputName=name.substr(0,name.size()-10)+"-output.wav";
        if(row[col("output_wav")]!=deepUtf8(point.filename())+"/"+outputName)throw std::runtime_error("Unexpected capture path");
        frames=deepCount(row[col("frames")],maxNullSamples);channels=deepCount(row[col("channels")],2);
        v.preroll=deepCount(row[col("preroll_frames")],frames);v.active=deepCount(row[col("active_frames")],frames);
        v.delayL=deepCount(row[col("latency_frames")],rate*10);
        auto right=std::find(header.begin(),header.end(),"right_latency_frames");
        v.delayR=right==header.end()?v.delayL:deepCount(row[static_cast<std::size_t>(right-header.begin())],rate*10);
        v.role=row[col("role")];v.stimulusName=row[col("stimulus")];
    }
    if(!found)throw std::runtime_error("Selected WAV is not indexed");
    v.stimulus=readDeepWav(v.source);v.original=readDeepWav(point/deepfs::u8path(outputName));
    if(v.stimulus.rate!=rate||v.original.rate!=rate||v.stimulus.samples.size()!=frames||v.original.samples.size()!=frames||
        (v.stimulus.right.empty()?1u:2u)!=channels||(v.original.right.empty()?1u:2u)!=channels||v.preroll+v.active>frames||
        std::max(v.delayL,v.delayR)>=frames||!v.active)throw std::runtime_error("Capture metadata/audio mismatch");
    // Reuse the strict state/override parser; don't inherit analysis options.
    std::vector<std::string> opts{std::to_string(rate),std::to_string(block),args[2],args[3],std::to_string(std::min(1000.,rate/4.)),args[6],"-","-"};
    opts.insert(opts.end(),args.begin()+7,args.end());v.options=parseDeepOptions(opts);v.spec=v.options.settings.spec;
    return v;
}
inline NullAudio replayDeepInput(Processor& p,ProcessSpec s,const NullAudio& x){
    if(x.rate!=s.sampleRate||!s.blockSize||s.blockSize>65536||x.samples.empty()||(!x.right.empty()&&x.right.size()!=x.samples.size()))throw std::runtime_error("Invalid replay settings");
    p.reset();auto latency=p.latency();bool stereo=!x.right.empty();
    if(stereo&&!p.supportsStereo())throw std::runtime_error("Stereo original requires stereo replica");
    if(latency>x.rate*10ull||x.samples.size()+latency>maxNullSamples)throw std::runtime_error("Replica latency exceeds capture limit");
    NullAudio y{x.rate,latency,std::vector<double>(x.samples.size()+latency)};if(stereo)y.right.resize(y.samples.size());
    std::vector<double> l(s.blockSize),r(s.blockSize);
    for(std::size_t off=0;off<y.samples.size();){
        auto count=std::min(s.blockSize,y.samples.size()-off);
        for(std::size_t i=0;i<count;++i){l[i]=off+i<x.samples.size()?x.samples[off+i]:0.;if(stereo)r[i]=off+i<x.right.size()?x.right[off+i]:0.;}
        if(stereo)p.processStereo({l.data(),count},{r.data(),count});else p.process({l.data(),count});
        for(std::size_t i=0;i<count;++i){if(!std::isfinite(l[i])||(stereo&&!std::isfinite(r[i])))throw std::runtime_error("Non-finite replica response");y.samples[off+i]=l[i];if(stereo)y.right[off+i]=r[i];}
        off+=count;
    }
    if(p.latency()!=latency)throw std::runtime_error("Replica latency changed");
    return y;
}
struct DeepError{double referenceRms=0,residualRms=0,peak=0,relativeDb=0;bool silent=false,perfect=false;};
inline DeepError deepError(std::span<const double> a,std::span<const double> b){
    if(a.empty()||a.size()!=b.size())throw std::runtime_error("Invalid comparison window");
    long double power=0,error=0;DeepError m;
    for(std::size_t i=0;i<a.size();++i){double d=a[i]-b[i];power+=static_cast<long double>(a[i])*a[i];error+=static_cast<long double>(d)*d;m.peak=std::max(m.peak,std::abs(d));}
    m.referenceRms=std::sqrt(static_cast<double>(power/a.size()));m.residualRms=std::sqrt(static_cast<double>(error/a.size()));
    m.silent=m.referenceRms==0;m.perfect=m.peak==0;
    if(!m.silent&&!m.perfect)m.relativeDb=20*std::log10(m.residualRms/m.referenceRms);return m;
}
inline void exportDeepValidation(Processor& p,const DeepValidationInput& v,const std::string& replica,const std::string& version,const std::function<void()>& saveState={}){
    if(!deepfs::create_directory(v.folder))throw std::runtime_error("Validation directory already exists");
    if(saveState)saveState();
    auto y=replayDeepInput(p,v.spec,v.stimulus);
    writeFloatWav(v.folder/"replica-raw.wav",y.rate,y.samples,y.right);
    auto channels=v.stimulus.right.empty()?1:2;
    auto frames=v.stimulus.samples.size();
    auto aligned=std::min(frames-std::max(v.delayL,v.delayR),y.samples.size()-y.latency);
    // All available common frames; no auto delay fit, gain fit or normalization.
    std::vector<double> residual[2];
    std::ostringstream rows;rows.imbue(std::locale::classic());rows<<std::setprecision(17)
      <<"channel,mode,frames,reference_rms,residual_rms,residual_peak,relative_error_db_or_blank,reference_silent,perfect\n";
    double worst=0;
    for(int c=0;c<channels;++c){
        auto& a=c?v.original.right:v.original.samples;auto& b=c?y.right:y.samples;
        auto delay=c?v.delayR:v.delayL;
        auto row=[&](const char* mode,std::span<const double> x,std::span<const double> z){
            auto m=deepError(x,z);rows<<(c?"R":"L")<<','<<mode<<','<<x.size()<<','<<m.referenceRms<<','<<m.residualRms<<','<<m.peak<<',';
            if(!m.silent&&!m.perfect)rows<<m.relativeDb;
            rows<<','<<m.silent<<','<<m.perfect<<'\n';return m;
        };
        row("raw",std::span<const double>(a).first(frames),std::span<const double>(b).first(frames));
        auto x=std::span<const double>(a).subspan(delay,aligned),z=std::span<const double>(b).subspan(y.latency,aligned);
        worst=std::max(worst,row("reported_delay_aligned",x,z).residualRms);
        residual[c].resize(aligned);for(std::size_t i=0;i<aligned;++i)residual[c][i]=x[i]-z[i];
    }
    writeFloatWav(v.folder/"residual-aligned.wav",y.rate,residual[0],residual[1]);
    deepWrite(v.folder/"metrics.csv",rows.str());
    std::ostringstream meta;meta.imbue(std::locale::classic());meta<<"field,value\nschema_version,1\napplication_version,"<<csvCell(version)<<"\nreplica,"<<csvCell(replica)
      <<"\noriginal_input,"<<csvCell(deepUtf8(v.source))<<"\nrole,"<<csvCell(v.role)<<"\nstimulus,"<<csvCell(v.stimulusName)
      <<"\nsample_rate,"<<v.spec.sampleRate<<"\nblock_size,"<<v.spec.blockSize<<"\noriginal_delay_left,"<<v.delayL<<"\noriginal_delay_right,"<<v.delayR
      <<"\nreplica_reported_latency,"<<y.latency<<"\ncomparison_window,all_common_frames_including_silence\nalignment,reported_delays_only_no_gain_fit\n";
    deepWrite(v.folder/"manifest.csv",meta.str());
    deepWrite(v.folder/"COMPLETE","OPA replica comparison schema 1\n");
    std::cout<<std::setprecision(12)<<"replica_aligned_worst_rms="<<worst<<"\nreplica_end=1\n";
}
}
