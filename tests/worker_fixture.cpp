// SPDX-License-Identifier: AGPL-3.0-only
#include <chrono>
#include <cstdlib>
#include <string_view>
#include <thread>
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    std::string_view mode=argv[1];
    if(mode=="hang"){std::this_thread::sleep_for(std::chrono::seconds(30));return 0;}
    if(mode=="crash"){std::_Exit(37);}
    if(mode=="argument with spaces")return 0;
    return 2;
}
