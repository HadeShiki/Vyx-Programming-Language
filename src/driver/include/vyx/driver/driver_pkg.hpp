#pragma once

#include <string>

namespace vyx {

int commandPkgInit(const std::string& path);
int commandPkgAdd(const std::string& name, const std::string& version);
int commandPkgRemove(const std::string& name);
int commandPkgList();
int commandPkgInstall();
int commandPkg();

}  // namespace vyx