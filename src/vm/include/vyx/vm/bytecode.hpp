#pragma once

#include "vyx/gc.h"
#include "vyx/ir/ir.hpp"

#include <algorithm>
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
    NewArray = 20,
    ArrayGet = 21,
    ArraySet = 22,
    ArrayLen = 23,
    GetField = 24,
    SetField = 25,
    Jump = 26,
    JumpIfFalse = 27,
    JumpIfTrue = 28,
    Call = 29,
    Print = 30,
    Return = 31,
    Halt = 32,
    ReadLine = 33,
    ReadInt = 34,
    ReadDouble = 35,
    StrLen = 36,
    StrCharAt = 37,
    StrSubstr = 38,
    StrContains = 39,
    StrIndexOf = 40,
    StrSplit = 41,
    ArraySlice = 42,
    Move = 43,
    DictNew = 44,
    DictGet = 45,
    DictSet = 46,
    DictHas = 47,
    DictLen = 48,
    DictKeys = 49,
    PushHandler = 50,
    PopHandler = 51,
    LoadError = 52,
    ExitCall = 53,
    ReadFile = 54,
    WriteFile = 55,
    Closure = 60,
    GetUpvalue = 61,
    SetUpvalue = 62,
    CloseUpvalue = 63,
    CallClosure = 64,
    CallNative = 65,
    Breakpoint = 74,
    NewStruct = 75,
    /* --- Concurrency --- */
    Spawn = 76,      /* spawn a new fiber: a=dst(fiber id), b=fnIndex, c=argc */
    Yield = 77,      /* cooperative yield to scheduler */
    ChanNew = 78,    /* create channel: a=dst, b=capacity */
    ChanSend = 79,   /* send value on channel: a=chan reg, b=value reg */
    ChanRecv = 80,   /* receive from channel: a=dst reg, b=chan reg */
    ChanClose = 81   /* close channel: a=chan reg */
};

struct Inst {
    Op op = Op::Halt;
    std::int32_t a = 0;
    std::int32_t b = 0;
    std::int32_t c = 0;
};

struct LineEntry {
    std::int32_t ip = 0;
    std::int32_t file = 0;
    std::int32_t line = 1;
    std::int32_t column = 1;
};

struct Proto {
    std::string name;
    std::int32_t paramCount = 0;
    std::int32_t localCount = 0;
    std::int32_t regCount = 0;
    std::vector<ir::Upvalue> upvalues;   /* upvalues this proto captures from its enclosing closure */
    std::vector<ir::Constant> constants;
    std::vector<Inst> code;
    std::vector<LineEntry> lines;
};

struct BytecodeModule {
    std::vector<Proto> functions;
    std::int32_t mainIndex = 0;
    VyxGCMode gcMode = VYX_GC_MODE_TRACING;  /* from ![gc(...)] attribute, default tracing */
    std::vector<std::string> sourceFiles;
    /* External C libraries declared with `extern lib`, with per-function C
       signatures so the VM can build marshalling thunks at run time. */
    struct ExternLib {
        std::string path;
        struct Fn {
            std::string name;
            std::vector<std::string> paramTypes;
            std::string returnType;
        };
        std::vector<Fn> functions;
    };
    std::vector<ExternLib> externLibs;
};

inline const LineEntry* findLineEntry(const Proto& proto, std::int32_t ip) {
    if (proto.lines.empty()) return nullptr;
    auto it = std::upper_bound(
        proto.lines.begin(), proto.lines.end(), ip,
        [](std::int32_t value, const LineEntry& entry) { return value < entry.ip; });
    if (it == proto.lines.begin()) return nullptr;
    --it;
    return &*it;
}

}
