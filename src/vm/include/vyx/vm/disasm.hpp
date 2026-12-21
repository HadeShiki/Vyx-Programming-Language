#pragma once

#include "vyx/ir/ir.hpp"
#include "vyx/vm/bytecode.hpp"

#include <string>

namespace vyx::vm {

/* Human-readable bytecode listing. One line per instruction, prefixed with the
   instruction offset, with jump targets rendered as `-> offset` and the entry
   point marked so a listing can be read without the source program. */
std::string disassemble(const BytecodeModule& module);

/* Statistics over a bytecode module: function/instruction counts, register and
   slot pressure, and a per-opcode histogram ordered by frequency. Useful for
   tracking the effect of middle-end passes. */
std::string statistics(const BytecodeModule& module);

/* Same listings for IR, before bytecode emission. */
std::string disassemble(const ir::Module& module);
std::string statistics(const ir::Module& module);

}  // namespace vyx::vm
