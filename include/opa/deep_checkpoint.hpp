// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
namespace opa {
namespace checkpointfs=std::filesystem;
// FNV-1a content fingerprint: accidental damage detection, not authentication.
struct DeepFingerprint{
    std::uint64_t hash=14695981039346656037ull;
    void add(const char* p,std::size_t n){for(std::size_t i=0;i<n;++i){hash^=static_cast<unsigned char>(p[i]);hash*=1099511628211ull;}}
    void field(const std::string& s){auto n=std::to_string(s.size())+":";add(n.data(),n.size());add(s.data(),s.size());}
    std::string hex()const{std::ostringstream s;s<<std::hex<<std::setfill('0')<<std::setw(16)<<hash;return s.str();}
    void file(const checkpointfs::path& p){
        if(!checkpointfs::is_regular_file(p))throw std::runtime_error("Checkpoint is not a regular file");
        auto size=checkpointfs::file_size(p);field(std::to_string(size));
        std::ifstream in(p,std::ios::binary);if(!in)throw std::runtime_error("Cannot read checkpoint file");
        std::array<char,65536> b{};std::uint64_t read=0;
        while(in){in.read(b.data(),b.size());auto n=in.gcount();add(b.data(),static_cast<std::size_t>(n));read+=n;}
        if(!in.eof()||read!=size)throw std::runtime_error("Checkpoint file changed or unreadable");
    }
};
inline std::string checkpointPath(const checkpointfs::path& p){auto s=p.generic_u8string();return {s.begin(),s.end()};}
inline std::string deepTreeFingerprint(const checkpointfs::path& root,bool point=false){
    DeepFingerprint h;
    if(checkpointfs::is_symlink(checkpointfs::symlink_status(root)))throw std::runtime_error("Checkpoint symlinks are unsupported");
    if(checkpointfs::is_regular_file(root)){h.field("file");h.file(root);return h.hex();}
    if(!checkpointfs::is_directory(root))throw std::runtime_error("Checkpoint directory missing");
    std::vector<checkpointfs::path> files;
    for(auto& e:checkpointfs::recursive_directory_iterator(root)){
        auto status=e.symlink_status();
        if(checkpointfs::is_symlink(status))throw std::runtime_error("Checkpoint symlinks are unsupported");
        if(checkpointfs::is_directory(status))continue;
        if(!checkpointfs::is_regular_file(status))throw std::runtime_error("Unsupported checkpoint file type");
        if(point&&e.path()==root/"POINT_COMPLETE")continue;
        files.push_back(e.path().lexically_relative(root));
    }
    std::sort(files.begin(),files.end());h.field("tree");
    for(auto& f:files){h.field(checkpointPath(f));h.file(root/f);}
    return h.hex();
}
inline std::string deepCheckpointRead(const checkpointfs::path& path,std::uint64_t max=1024*1024){
    if(checkpointfs::is_symlink(checkpointfs::symlink_status(path))||!checkpointfs::is_regular_file(path)||checkpointfs::file_size(path)>max)throw std::runtime_error("Missing or invalid recovery metadata");
    std::ifstream in(path,std::ios::binary);std::string s((std::istreambuf_iterator<char>(in)),{});
    if(in.bad()||s.size()>max)throw std::runtime_error("Unreadable recovery metadata");return s;
}
inline std::string deepRequestText(const std::vector<std::string>& args,bool state){
    std::ostringstream out;out<<"OPA-resume-v1\n"<<state<<'\n';
    for(auto& a:args){if(a.find_first_of("\r\n")!=std::string::npos)throw std::runtime_error("Invalid recovery argument");out<<std::quoted(a)<<'\n';}
    return out.str();
}
inline std::vector<std::string> deepResumeArguments(const checkpointfs::path& source,const checkpointfs::path& dest){
    if(checkpointfs::exists(source/"COMPLETE"))throw std::runtime_error("Dataset is already complete");
    auto raw=deepCheckpointRead(source/"resume-request.txt",65536);
    std::istringstream in(raw);std::string line;
    if(!std::getline(in,line)||line!="OPA-resume-v1"||!std::getline(in,line)||(line!="0"&&line!="1"))throw std::runtime_error("Unsupported recovery format");
    bool state=line=="1";std::vector<std::string> args;
    while(std::getline(in,line)){std::istringstream row(line);std::string value;if(!(row>>std::quoted(value))||(row>>std::ws&&!row.eof())||args.size()>=512)throw std::runtime_error("Invalid recovery plan");args.push_back(value);}
    if(args.size()<8||args[5]!="OPA-resume-destination")throw std::runtime_error("Invalid recovery plan");
    for(std::size_t i=8;i<args.size();++i)if(args[i]=="--state"||args[i]=="--resume"||args[i]=="--stimulus-cache")throw std::runtime_error("Unexpected path in recovery plan");
    args[5]=checkpointPath(dest);
    if(state){args.push_back("--state");args.push_back(checkpointPath(source/"resume-base.state"));}
    args.push_back("--resume");args.push_back(checkpointPath(source));return args;
}
}
