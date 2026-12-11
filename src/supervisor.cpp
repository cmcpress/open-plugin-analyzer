// SPDX-License-Identifier: AGPL-3.0-only
// One-shot direct child supervision. No shell and no untrusted command parsing.
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
using Arg=std::wstring;
static Arg quote(const Arg& s) {
    Arg out=L"\""; std::size_t slash=0;
    for(auto c:s) {
        if(c==L'\\'){++slash;continue;}
        if(c==L'"') {out.append(slash*2+1,L'\\');out+=c;}
        else {out.append(slash,L'\\');out+=c;}
        slash=0;
    }
    out.append(slash*2,L'\\');out+=L'"';return out;
}
static int run(const std::vector<Arg>& args,unsigned ms) {
    Arg line;
    for(auto& a:args){if(!line.empty())line+=L' ';line+=quote(a);}
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    // Preserve redirected standard streams when launched by the desktop UI.
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    auto stream=[&](DWORD id,DWORD access) {
        HANDLE source=GetStdHandle(id),copy=nullptr;
        if(source&&source!=INVALID_HANDLE_VALUE&&DuplicateHandle(GetCurrentProcess(),source,
            GetCurrentProcess(),&copy,0,TRUE,DUPLICATE_SAME_ACCESS))return copy;
        return CreateFileW(L"NUL",access,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
    };
    si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdInput=stream(STD_INPUT_HANDLE,GENERIC_READ);
    si.hStdOutput=stream(STD_OUTPUT_HANDLE,GENERIC_WRITE);
    si.hStdError=stream(STD_ERROR_HANDLE,GENERIC_WRITE);
    bool valid=si.hStdInput!=INVALID_HANDLE_VALUE&&si.hStdOutput!=INVALID_HANDLE_VALUE&&si.hStdError!=INVALID_HANDLE_VALUE;
    bool launched=valid&&CreateProcessW(args[0].c_str(),line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);
    for(auto h:{si.hStdInput,si.hStdOutput,si.hStdError})if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);
    if(!launched)return 125;
    CloseHandle(pi.hThread);
    auto status=WaitForSingleObject(pi.hProcess,ms);
    DWORD code=125;
    if(status==WAIT_OBJECT_0) {
        if(!GetExitCodeProcess(pi.hProcess,&code)) code=125;
    } else {
        TerminateProcess(pi.hProcess,124);
        WaitForSingleObject(pi.hProcess,5000);
        code=status==WAIT_TIMEOUT?124:125;
    }
    CloseHandle(pi.hProcess);
    return code<=255?static_cast<int>(code):126;
}
int wmain(int argc,wchar_t** argv)
#else
#include <cerrno>
#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
using Arg=std::string;
static int run(const std::vector<Arg>& args,unsigned ms) {
    std::vector<char*> raw;
    for(auto& a:args) raw.push_back(const_cast<char*>(a.c_str()));
    raw.push_back(nullptr);
    pid_t pid{};
    if(posix_spawn(&pid,args[0].c_str(),nullptr,nullptr,raw.data(),environ)!=0) return 125;
    auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms);
    for(;;) {
        int status=0;
        auto r=waitpid(pid,&status,WNOHANG);
        if(r==pid) return WIFEXITED(status)?WEXITSTATUS(status):126;
        if(r<0&&errno!=EINTR) return 125;
        if(std::chrono::steady_clock::now()>=deadline) {
            kill(pid,SIGKILL);
            while(waitpid(pid,&status,0)<0&&errno==EINTR){}
            return 124;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
int main(int argc,char** argv)
#endif
{
    if(argc<3){std::cerr<<"Usage: opa_supervise TIMEOUT_MS EXECUTABLE [ARGS...]\n";return 2;}
    try {
        Arg timeout=argv[1];std::size_t used=0;
        auto ms=std::stoul(timeout,&used);
        if(used!=timeout.size()||ms==0||ms>600000) throw std::invalid_argument("timeout");
        std::vector<Arg> args;
        for(int i=2;i<argc;++i) args.emplace_back(argv[i]);
        auto code=run(args,static_cast<unsigned>(ms));
        if(code!=0) std::cerr<<"Worker ended with status "<<code<<" (124 timeout, 125 launch/wait error, 126 abnormal exit)\n";
        return code;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
