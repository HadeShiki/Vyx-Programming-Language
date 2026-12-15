#pragma once

#include "backend/vm/bytecode.hpp"
#include "ir/ir.hpp"

namespace vyx {

vm::BytecodeModule emitBytecode(const ir::Module& module);

}
