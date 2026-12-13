// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
namespace opa {
namespace fs=std::filesystem;
// The destination must not exist. Publish only after closing the complete
// staging file, using a same-directory rename (never a copy to the final name).
inline void publish(const fs::path& dest,const std::string& text){
    auto tmp=dest;tmp+=".tmp";
    {
        std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
        if(!f)throw std::runtime_error("Mailbox staging open failed");
        f.write(text.data(),static_cast<std::streamsize>(text.size()));
        f.close();
        if(!f)throw std::runtime_error("Mailbox staging write failed");
    }
    std::error_code ec;fs::rename(tmp,dest,ec);
    if(ec){std::error_code ignored;fs::remove(tmp,ignored);throw std::runtime_error("Mailbox publish failed: "+ec.message());}
}
// A transient sharing violation or unsuccessful removal is not a request.
// Retry on the next timer tick instead of parsing an empty/partial string.
inline std::optional<std::string> consumeMailbox(const fs::path& path,std::size_t limit){
    std::error_code ec;
    auto size=fs::file_size(path,ec);
    if(ec)return std::nullopt;
    if(size>limit)throw std::runtime_error("Oversized mailbox message");
    std::string data(static_cast<std::size_t>(size),'\0');
    {
        std::ifstream f(path,std::ios::binary);
        if(!f)return std::nullopt;
        if(size&&!f.read(data.data(),static_cast<std::streamsize>(size)))return std::nullopt;
        if(f.peek()!=std::char_traits<char>::eof()||f.bad())return std::nullopt;
    }
    if(!fs::remove(path,ec)||ec)return std::nullopt;
    return data;
}
}
