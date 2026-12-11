// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/probe_measurement.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
namespace opa {
namespace fs=std::filesystem;
inline void publish(const fs::path& dest,const std::string& text){
    auto tmp=dest;tmp+=".tmp";
    {std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f<<text;if(!f)throw std::runtime_error("Mailbox write failed");}
    fs::rename(tmp,dest);
}
class EditorSession {
    fs::path dir_;
public:
    explicit EditorSession(fs::path dir):dir_(std::move(dir)){
        if(!fs::is_directory(dir_))throw std::runtime_error("Missing editor session directory");
    }
    void ready(){publish(dir_/"ready","ready\n");}
    bool tick(Processor& p){
        if(fs::exists(dir_/"close"))return false;
        auto request=dir_/"request",response=dir_/"response";
        if(!fs::exists(request)||fs::exists(response))return true;
        std::string mode;
        std::vector<std::string> options;
        {
            if(fs::file_size(request)>4096)throw std::runtime_error("Oversized request");
            std::ifstream f(request);f>>mode;std::string arg;while(f>>arg)options.push_back(arg);
        }
        fs::remove(request);
        std::ostringstream out;
        try{
            if(mode!="linear"&&mode!="tone")throw std::invalid_argument("Unknown session mode");
            emitMeasurement(p,mode=="linear",parseSettings(options),out);
            publish(response,"ok\n"+out.str());
        }catch(const std::exception& e){publish(response,std::string("error\n")+e.what());}
        return true;
    }
};
}
