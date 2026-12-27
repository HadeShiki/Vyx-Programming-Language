#pragma once

#include "vyx/vm/bytecode.hpp"

#include <string>

namespace vyx::vm {

bool saveBundle(const BytecodeModule& module, const std::string& path, std::string& error);
bool loadBundle(const std::string& path, BytecodeModule& module, std::string& error);
bool loadBundleFromMemory(const std::string& bytes, BytecodeModule& module, std::string& error);

}
