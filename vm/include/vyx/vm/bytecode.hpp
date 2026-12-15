#pragma once

#include "vyx/ir/ir.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vyx::vm {

enum class Op : std::uint8_t {
    PushConst = 1,
    PushReg = 2,
    LoadLocal = 3,
    StoreLocal = 4,
    Add = 5,
    Sub = 6,
    Mul = 7,
    Div = 8,
    Mod = 9,
    Negate = 10,
    Not = 11,
    Equal = 12,
    NotEqual = 13,
    Less = 14,
    Greater = 15,
    LessEqual = 16,
    GreaterEqual = 17,
    And = 18,
    Or = 19,
    Jump = 20,
    JumpIfFalse = 21,
    JumpIfTrue = 22,
    Call = 23,
    Print = 24,
    Return = 25,
    Halt = 26
};

struct Inst {
    Op op = Op::Halt;
    std::int32_t a = 0;
    std::int32_t b = 0;
    std::int32_t c = 0;
};

struct Proto {
    std::string name;
    std::int32_t paramCount = 0;
    std::int32_t localCount = 0;
    std::int32_t regCount = 0;
    std::vector<ir::Constant> constants;
    std::vector<Inst> code;
};

struct BytecodeModule {
    std::vector<Proto> functions;
    std::int32_t mainIndex = 0;
};

}
