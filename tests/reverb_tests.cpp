// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/reverb.hpp"
#include "opa/probe_measurement.hpp"
#include "opa/measurement_csv.hpp"
#include <iostream>
struct Tail final:opa::Processor{
    double state=0,a=0;
    void prepare(opa::ProcessSpec s)override{a=std::pow(10.,-3./s.sampleRate);}
    void reset()override{state=0;}
    void process(std::span<double> x)override{for(auto& v:x){state=a*state+v;v=state;}}
    std::size_t latency()const override{return 0;}
};
struct Gain final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}void reset()override{}void process(std::span<double> x)override{for(auto& v:x)v*=.5;}
    std::size_t latency()const override{return 0;}
};
int main(){try{
    Tail tail;auto s=opa::captureReverb(tail,{48000,127},.5,3,.1,0);
    if(s.impulse.size()!=144000||s.bands.size()!=10||std::abs(s.impulse[0]-.5)>1e-7)return 1;
    for(auto q:s.bands[0].fit)if(std::abs(q.seconds-1.)>.005||q.r2<.999)return 2;
    Gain g;auto dry=opa::captureReverb(g,{48000,127},.5,1,.1,0);
    if(dry.bands[0].fit[0].seconds>=0||dry.bands[0].fit[1].seconds>=0||dry.bands[0].fit[2].seconds>=0)return 3;
    std::vector<double> constant(48000,.01);auto flat=opa::analyzeDecay(constant,48000,24,0);if(flat.fit[1].seconds>=0||flat.fit[2].seconds>=0)return 4;
    std::ostringstream wire;opa::emitReverb(s,wire);if(opa::decodeReverbRaw(wire.str(),s.impulse.size())!=s.impulse)return 5;
    bool rejected=false;try{opa::decodeReverbRaw(wire.str(),s.impulse.size()+1);}catch(...){rejected=true;}if(!rejected)return 6;
    std::ostringstream out;opa::emitMeasurement(g,false,opa::parseSettings({"48000","127","4096","-18","1000","reverb","1","0","0.1"}),out);
    auto tables=opa::measurementTables(out.str(),{});if(tables.size()<2||tables[0].id!="reverb_fit"||out.str().find("reverb_end=1")==std::string::npos)return 7;
    struct Matrix final:opa::Processor{
        void prepare(opa::ProcessSpec)override{}void reset()override{}void process(std::span<double>)override{}std::size_t latency()const override{return 0;}bool supportsStereo()const override{return true;}
        void processStereo(std::span<double> l,std::span<double> r)override{for(std::size_t i=0;i<l.size();++i){auto x=l[i],y=r[i];l[i]=.1*x+.3*y;r[i]=.2*x+.4*y;}}
    } matrix;
    auto multi=opa::captureReverb(matrix,{48000,127},.5,1,.1,6);
    if(multi.channels()!=4)return 9;for(int i=0;i<4;++i)if(std::abs(multi.path(i)[0]-.05*(i+1))>1e-7)return 10;
    std::ostringstream m;opa::emitReverb(multi,m);for(int i=0;i<4;++i)if(opa::decodeReverbRaw(m.str(),48000,i)!=multi.path(i))return 11;
    auto stereo=opa::captureReverb(matrix,{48000,127},.5,1,.1,5);if(stereo.channels()!=2||std::abs(stereo.path(0)[0]-.2)>1e-7||std::abs(stereo.path(1)[0]-.3)>1e-7)return 12;
    auto sweep=opa::reverbSweep(8000,.5,2);std::vector<double> y(sweep.size()+7999);for(std::size_t i=0;i<sweep.size();++i)y[i+37]=.5*sweep[i];
    auto ir=opa::deconvolveReverb(sweep,y,8000,.5);auto max=std::max_element(ir.begin(),ir.end());if(max-ir.begin()!=37||*max<.18||*max>.26)return 13;
    auto swept=opa::captureReverb(g,{8000,127},.5,1,.1,0,2);if(swept.sweepSeconds!=2||swept.impulse[0]<.18||swept.impulse[0]>.26)return 14;
    auto file=std::filesystem::temp_directory_path()/"opa-ir-four-test.wav";opa::writeIrWav(file,multi);std::ifstream wav(file,std::ios::binary);wav.seekg(20);auto format=wav.get()|(wav.get()<<8);auto ch=wav.get()|(wav.get()<<8);wav.seekg(80);std::array<unsigned char,4> bytes{};wav.read(reinterpret_cast<char*>(bytes.data()),4);auto bits=std::uint32_t(bytes[0])|(std::uint32_t(bytes[1])<<8)|(std::uint32_t(bytes[2])<<16)|(std::uint32_t(bytes[3])<<24);wav.close();auto size=std::filesystem::file_size(file);std::filesystem::remove(file);if(format!=0xfffe||ch!=4||size!=80+48000*16||std::abs(std::bit_cast<float>(bits)-.1)>1e-7)return 15;
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 8;}}
