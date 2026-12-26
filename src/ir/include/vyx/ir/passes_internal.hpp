#pragma once

#include "vyx/ir/ir.hpp"
#include "vyx/ir/opcode_meta.generated.hpp"
#include "vyx/ir/passes.hpp"

namespace vyx::ir {

struct Known {
    bool valid = false;
    Constant value;
    int defIndex = -1;
};

const generated::IrOpcodeMeta& metaOf(Opcode op);
bool writesDst(Opcode op);
int maxRegisterIndex(const Function& fn);
bool truthiness(const Constant& value);
bool foldConstants(Function& fn, PassStats& stats);

}  // namespace vyx::ir