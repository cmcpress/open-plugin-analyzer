// SPDX-License-Identifier: AGPL-3.0-only
#include <chrono>
#include <cstdlib>
#include <string_view>
#include <thread>
#include <fstream>
#include <iostream>
int main(int argc,char** argv) {
    if(argc==3&&std::string_view(argv[1])=="cancel"){std::this_thread::sleep_for(std::chrono::milliseconds(100));std::ofstream f(argv[2]);f<<"cancel";f.close();std::this_thread::sleep_for(std::chrono::seconds(30));return 0;}
    if(argc!=2)return 2;
    std::string_view mode=argv[1];
    if(mode=="hang"){std::this_thread::sleep_for(std::chrono::seconds(30));return 0;}
    if(mode=="crash"){std::_Exit(37);}
    if(mode=="argument with spaces"){std::cout<<"fixture output\n";return 0;}
    return 2;
}
