#pragma once

#include "vyx/frontend/ast.hpp"

#include <string>

namespace vyx {

std::string printModule(const ast::Module& module);
std::string formatModule(const ast::Module& module);

}
