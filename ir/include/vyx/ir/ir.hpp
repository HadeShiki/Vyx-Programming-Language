#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace vyx::ir {

struct Constant;

struct ArrayValue {
    std::vector<std::shared_ptr<Constant>> elements;
    bool operator==(const ArrayValue&) const = default;
};

struct Constant : std::variant<std::monostate, bool, std::int64_t, double, std::string, ArrayValue> {
    using Base = std::variant<std::monostate, bool, std::int64_t, double, std::string, ArrayValue>;
    using Base::Base;
    using Base::operator=;
    Constant(const Constant&) = default;
    Constant(Constant&&) = default;
    Constant& operator=(const Constant&) = default;
    Constant& operator=(Constant&&) = default;
};

enum class Opcode {
    Constant,
    Load,
    Store,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Negate,
    Not,
    Equal,
    NotEqual,
    Less,
    Greater,
    LessEqual,
    GreaterEqual,
    And,
    Or,
    NewArray,
    ArrayGet,
    ArraySet,
    ArrayLen,
    GetField,
    SetField,
    Jump,
    JumpIfFalse,
    JumpIfTrue,
    Call,
    Print,
    Return
};

struct Inst {
    Opcode opcode = Opcode::Constant;
    int dst = -1;
    int src1 = -1;
    int src2 = -1;
    int imm = 0;
    Constant constant;
    std::string name;
    std::vector<int> args;
};

struct Function {
    std::string name;
    int paramCount = 0;
    int localCount = 0;
    std::vector<Inst> code;
};

struct Module {
    std::vector<Function> functions;
    int mainIndex = 0;
};

const char* opcodeName(Opcode opcode);

}
