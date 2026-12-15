#pragma once

#include "backend/vm/bytecode.hpp"

#include <string>

namespace vyx::vm {

bool saveBundle(const BytecodeModule& module, const std::string& path, std::string& error);
bool loadBundle(const std::string& path, BytecodeModule& module, std::string& error);

}
