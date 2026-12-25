#pragma once

#include "vyx/frontend/ast.hpp"
#include "vyx/ir/ir.hpp"

#include <unordered_set>
#include <string>

namespace vyx {

ir::Module lowerToIr(const ast::Module& module,
                     const std::unordered_set<std::string>& nativeFunctions = {},
                     int* lastExprReg = nullptr,
                     const std::string& sourceFile = "");

}
