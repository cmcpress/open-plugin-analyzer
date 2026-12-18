// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/null_test.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <atomic>
namespace opa {
// Cache only deterministic input signals, never plugin output or captured state.
// Float32 payload matches the quantisation already applied by Deep Capture.
class DeepStimulusLibrary {
    using Path=std::filesystem::path;
    Path folder_;
    std::map<std::string,std::shared_ptr<const NullAudio>> memory_;
    std::size_t memoryBytes_=0;
    static constexpr std::size_t memoryCap=64ull*1024*1024,diskCap=256ull*1024*1024;
    static std::uint64_t checksum(const std::vector<float>& data){
        std::uint64_t h=14695981039346656037ull;
        for(float v:data){auto u=std::bit_cast<std::uint32_t>(v);for(int i=0;i<4;++i){h^=(u>>(8*i))&255;h*=1099511628211ull;}}
        return h;
    }
    static std::string key(ProcessSpec s,double peak,double hz,NullSignal kind,double seconds,bool stereo){
        std::ostringstream out;out.imbue(std::locale::classic());
        out<<"opa-stim-v1-"<<static_cast<unsigned>(s.sampleRate)<<'-'<<s.blockSize<<'-'<<static_cast<int>(kind)<<'-'<<stereo<<'-'
           <<std::hex<<std::bit_cast<std::uint64_t>(peak)<<'-'<<std::bit_cast<std::uint64_t>(hz)<<'-'<<std::bit_cast<std::uint64_t>(seconds);
        return out.str();
    }
    std::shared_ptr<const NullAudio> load(const std::string& id,unsigned rate,std::size_t frames,bool stereo)const{
        if(folder_.empty()||std::endian::native!=std::endian::little)return {};
        try{
            auto path=folder_/(id+".stim");
            const auto count=frames*(stereo?2:1);
            if(std::filesystem::file_size(path)!=id.size()+1+8+count*sizeof(float))return {};
            std::ifstream in(path,std::ios::binary);std::string header(id.size()+1,'\0');
            in.read(header.data(),static_cast<std::streamsize>(header.size()));
            if(header!=id+"\n")return {};
            std::uint64_t expected=0;in.read(reinterpret_cast<char*>(&expected),sizeof(expected));
            std::vector<float> payload(count);in.read(reinterpret_cast<char*>(payload.data()),static_cast<std::streamsize>(count*sizeof(float)));
            if(!in||checksum(payload)!=expected)return {};
            auto result=std::make_shared<NullAudio>();result->rate=rate;
            result->samples.assign(payload.begin(),payload.begin()+frames);
            if(stereo)result->right.assign(payload.begin()+frames,payload.end());
            for(float v:payload)if(!std::isfinite(v)||std::abs(v)>1)return {};
            return result;
        }catch(...){return {};}
    }
    void save(const std::string& id,const NullAudio& audio)const noexcept{
        if(folder_.empty()||std::endian::native!=std::endian::little)return;
        Path temp;
        try{
            std::filesystem::create_directories(folder_);
            const auto bytes=id.size()+1+8+sizeof(float)*(audio.samples.size()+audio.right.size());
            std::uint64_t total=0;
            for(auto& entry:std::filesystem::directory_iterator(folder_)){
                if(entry.is_regular_file()&&entry.path().extension()==".stim")total+=entry.file_size();
                if(total>diskCap)return;
            }
            if(bytes>diskCap-total)return;
            auto path=folder_/(id+".stim");
            static std::atomic<unsigned> serial{0};
            temp=folder_/(id+"-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial)+".tmp");
            std::vector<float> payload;payload.reserve(audio.samples.size()+audio.right.size());
            for(auto v:audio.samples)payload.push_back(static_cast<float>(v));
            for(auto v:audio.right)payload.push_back(static_cast<float>(v));
            auto hash=checksum(payload);
            std::ofstream out(temp,std::ios::binary|std::ios::trunc);out<<id<<'\n';
            out.write(reinterpret_cast<const char*>(&hash),sizeof(hash));
            out.write(reinterpret_cast<const char*>(payload.data()),static_cast<std::streamsize>(payload.size()*sizeof(float)));
            out.close();if(!out)throw std::runtime_error("Stimulus cache write");
            // Atomically publish a completed entry. A competing writer on Windows
            // may already have published it; simply retain that entry.
            std::filesystem::rename(temp,path);
        }catch(...){std::error_code ec;if(!temp.empty())std::filesystem::remove(temp,ec);}
    }
public:
    struct Result{std::shared_ptr<const NullAudio> audio;std::string origin,id;};
    explicit DeepStimulusLibrary(Path folder={}):folder_(std::move(folder)){}
    Result get(ProcessSpec s,double peak,double hz,NullSignal kind,double seconds,bool stereo){
        // Validate before calculating dimensions, matching makeNullSignal.
        if(!std::isfinite(s.sampleRate)||s.sampleRate<8000||s.sampleRate>192000||s.sampleRate!=std::floor(s.sampleRate)||
           !s.blockSize||s.blockSize>65536||!std::isfinite(peak)||peak<=0||peak>1||
           !std::isfinite(hz)||hz<=0||hz>=s.sampleRate/2||!std::isfinite(seconds)||seconds<.25||seconds>10)
            throw std::invalid_argument("Invalid stimulus cache settings");
        auto id=key(s,peak,hz,kind,seconds,stereo);
        if(auto it=memory_.find(id);it!=memory_.end())return {it->second,"memory",id};
        auto active=static_cast<std::size_t>(std::llround(s.sampleRate*seconds));
        auto frames=active+static_cast<std::size_t>(s.sampleRate*.25);
        auto audio=load(id,static_cast<unsigned>(s.sampleRate),frames,stereo);
        std::string origin="disk";
        if(!audio){
            auto fresh=std::make_shared<NullAudio>(makeNullSignal(s,peak,hz,kind,seconds,kind==NullSignal::pink?0x6d2b79f5u:0xabc12345u));
            if(stereo)makeStereoNullSignal(*fresh,active);
            for(auto& v:fresh->samples)v=static_cast<float>(v);
            for(auto& v:fresh->right)v=static_cast<float>(v);
            audio=fresh;origin="generated";save(id,*audio);
        }
        const auto bytes=(audio->samples.size()+audio->right.size())*sizeof(double);
        if(bytes<=memoryCap){
            if(memoryBytes_+bytes>memoryCap){memory_.clear();memoryBytes_=0;}
            memory_.emplace(id,audio);memoryBytes_+=bytes;
        }
        return {audio,origin,id};
    }
};
}
