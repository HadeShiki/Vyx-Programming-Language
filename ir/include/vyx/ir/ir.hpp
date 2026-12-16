#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vyx::ir {

struct Constant;

/* Opaque handle into the VM's GC object table. 0 = null handle.
   Array elements are stored as GC handles instead of shared_ptr,
   enabling a mark-and-sweep collector that handles reference cycles
   without atomic refcount overhead on every access. */
using GCHandle = uint32_t;
static constexpr GCHandle kNullHandle = 0;

struct ArrayValue {
    std::vector<GCHandle> elements;  /* GC handles to element Constants */
    bool operator==(const ArrayValue&) const = default;
};

struct DictValue {
    std::vector<std::pair<GCHandle, GCHandle>> entries;  /* (key, value) GC handles */
    bool operator==(const DictValue&) const = default;
};

struct Constant : std::variant<std::monostate, bool, std::int64_t, double, std::string, ArrayValue, DictValue> {
    using Base = std::variant<std::monostate, bool, std::int64_t, double, std::string, ArrayValue, DictValue>;
    using Base::Base;
    using Base::operator=;
    Constant(const Constant&) = default;
    Constant(Constant&&) = default;
    Constant& operator=(const Constant&) = default;
    Constant& operator=(Constant&&) = default;

    /* std::variant's operator== is a free template that cannot deduce a
       derived type, so provide the comparison on the base subobject. */
    friend bool operator==(const Constant& lhs, const Constant& rhs) {
        return static_cast<const Base&>(lhs) == static_cast<const Base&>(rhs);
    }
    friend bool operator!=(const Constant& lhs, const Constant& rhs) { return !(lhs == rhs); }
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
    ArraySlice,
    GetField,
    SetField,
    Jump,
    JumpIfFalse,
    JumpIfTrue,
    Call,
    Print,
    ReadLine,
    ReadInt,
    ReadDouble,
    StrLen,
    StrCharAt,
    StrSubstr,
    StrContains,
    StrIndexOf,
    StrSplit,
    DictNew,
    DictGet,
    DictSet,
    DictHas,
    DictLen,
    DictKeys,
    PushHandler,
    PopHandler,
    LoadError,
    Exit,
    ReadFile,
    WriteFile,
    Move,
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
    std::string elemType;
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
