// SPDX-License-Identifier: AGPL-3.0-only
#include "opa/null_test.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
struct Asymmetric final:opa::Processor{
    void prepare(opa::ProcessSpec)override{}void reset()override{}void process(std::span<double>)override{}
    bool supportsStereo()const override{return true;}std::size_t latency()const override{return 0;}
    void processStereo(std::span<double> l,std::span<double> r)override{for(auto& v:l)v*=.5;for(auto& v:r)v*=.25;}
};
int main(){try{
    auto in=opa::makeNullSignal({48000,127},.5,1000,opa::NullSignal::multitone,.25);opa::makeStereoNullSignal(in,12000);
    if(in.samples==in.right)return 1;
    Asymmetric a;opa::ReferenceGain b(.5);auto x=opa::captureNull(a,{48000,127},in),y=opa::captureNull(b,{48000,127},in);
    auto raw=opa::compareStereoNull(in,x,y,true,false);if(!raw.selected[0].perfect||std::abs(raw.selected[1].relativeDb)>1e-10)return 2;
    auto linked=opa::compareStereoNull(in,x,y,true,true);if(std::abs(linked.gain-.75)>1e-10||linked.selected[0].perfect||linked.selected[1].perfect)return 3;
    auto same=opa::compareStereoNull(in,x,x,true,false);for(auto m:same.selected)if(!m.perfect)return 4;
    auto path=std::filesystem::temp_directory_path()/"opa-stereo-null-test.bin";opa::writeNullAudio(path,x);auto round=opa::readNullAudio(path);std::filesystem::remove(path);if(round.samples!=x.samples||round.right!=x.right)return 5;
    auto wav=std::filesystem::temp_directory_path()/"opa-stereo-null-test.wav";opa::writeFloatWav(wav,in.rate,in.samples,in.right);std::ifstream f(wav,std::ios::binary);f.seekg(22);int ch=f.get();f.close();auto size=std::filesystem::file_size(wav);std::filesystem::remove(wav);if(ch!=2||size!=56+8*in.samples.size())return 6;
    return 0;
}catch(...){return 7;}}
