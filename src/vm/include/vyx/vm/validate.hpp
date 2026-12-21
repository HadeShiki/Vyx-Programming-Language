#pragma once

#include "vyx/vm/bytecode.hpp"

#include <string>

namespace vyx::vm {

/* Structural validation for a bytecode module. Rejects out-of-range opcodes,
   register/slot/constant indices, jump targets and call targets. Intended to
   run before execution so the interpreter can stay branch-light.

   Returns true when the module is safe to execute. On failure `error`
   describes the first problem found. */
bool validateBytecode(const BytecodeModule& module, std::string& error);

}  // namespace vyx::vm
