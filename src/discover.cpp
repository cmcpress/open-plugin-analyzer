// SPDX-License-Identifier: AGPL-3.0-only
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <vector>
#ifdef _WIN32
#include <cwchar>
#endif
namespace fs=std::filesystem;
static std::vector<fs::path> defaults() {
    std::vector<fs::path> p;
#ifdef _WIN32
    if(auto* x=_wgetenv(L"CommonProgramFiles")) {p.emplace_back(fs::path(x)/L"VST3");p.emplace_back(fs::path(x)/L"CLAP");}
    if(auto* x=_wgetenv(L"LOCALAPPDATA")) {p.emplace_back(fs::path(x)/L"Programs"/L"Common"/L"VST3");p.emplace_back(fs::path(x)/L"Programs"/L"Common"/L"CLAP");}
#else
    if(auto* x=std::getenv("HOME")) {p.emplace_back(fs::path(x)/".vst3");p.emplace_back(fs::path(x)/".clap");}
    p.emplace_back("/usr/lib/vst3");p.emplace_back("/usr/local/lib/vst3");
    p.emplace_back("/usr/lib/clap");p.emplace_back("/usr/local/lib/clap");
#endif
    return p;
}
static bool isPlugin(const fs::path& p) {
    auto ext=p.extension().string();
    for(auto& c:ext) if(c>='A'&&c<='Z') c=static_cast<char>(c-'A'+'a');
    return ext==".vst3"||ext==".clap";
}
static void scan(const fs::path& root,std::set<fs::path>& results) {
    std::error_code ec;
    if(!fs::exists(root,ec))return;
    if(isPlugin(root)){results.insert(root);return;}
    fs::recursive_directory_iterator it(root,fs::directory_options::skip_permission_denied,ec),end;
    while(it!=end&&!ec) {
        auto p=it->path();
        if(isPlugin(p)) {
            results.insert(p);
            it.disable_recursion_pending();
        } else if(it.depth()>=16) it.disable_recursion_pending();
        it.increment(ec);
    }
    if(ec) std::cerr<<"Directory traversal stopped: "<<ec.message()<<'\n';
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv)
#else
int main(int argc,char** argv)
#endif
{
    try {
        auto roots=argc==1?defaults():std::vector<fs::path>{};
        for(int i=1;i<argc;++i) roots.emplace_back(argv[i]);
        std::set<fs::path> results;
        for(auto& p:roots)scan(p,results);
        for(auto& p:results) {
            auto s=p.u8string();
            std::cout.write(reinterpret_cast<const char*>(s.data()),static_cast<std::streamsize>(s.size()));
            std::cout<<'\n';
        }
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
