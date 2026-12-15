#pragma once

#include "ir/ir.hpp"

#include <string>

namespace vyx {

std::string emitLlvmIr(const ir::Module& module);

}
