#pragma once

#include "frontend/ast.hpp"
#include "ir/ir.hpp"

namespace vyx {

ir::Module lowerToIr(const ast::Module& module);

}
