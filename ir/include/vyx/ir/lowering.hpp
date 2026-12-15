#pragma once

#include "vyx/frontend/ast.hpp"
#include "vyx/ir/ir.hpp"

namespace vyx {

ir::Module lowerToIr(const ast::Module& module);

}
