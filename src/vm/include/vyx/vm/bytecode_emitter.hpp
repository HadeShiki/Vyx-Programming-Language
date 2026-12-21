#pragma once

#include "vyx/vm/bytecode.hpp"
#include "vyx/ir/ir.hpp"

namespace vyx {

vm::BytecodeModule emitBytecode(const ir::Module& module);

}
