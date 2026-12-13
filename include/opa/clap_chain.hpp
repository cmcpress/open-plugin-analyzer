// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/processor.hpp"
#include <filesystem>
#include <map>
namespace opa {
using ClapModuleCache=std::map<std::filesystem::path,std::shared_ptr<void>>;
std::unique_ptr<Processor> makeClapChainStage(ClapModuleCache&,const std::filesystem::path&,unsigned,const std::filesystem::path&);
}
