#include "vyx/vm/bytecode_emitter.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace vyx {
namespace {

std::uint64_t doubleBits(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

std::string constantKey(const ir::Constant& value) {
    if (std::holds_alternative<std::monostate>(value)) return "n";
    if (std::holds_alternative<bool>(value)) return std::get<bool>(value) ? "t" : "f";
    if (std::holds_alternative<std::int64_t>(value)) return "i" + std::to_string(std::get<std::int64_t>(value));
    if (std::holds_alternative<double>(value)) return "d" + std::to_string(doubleBits(std::get<double>(value)));
    if (std::holds_alternative<std::string>(value)) return "s" + std::get<std::string>(value);
    if (std::holds_alternative<ir::ArrayValue>(value)) return "a" + std::to_string(std::get<ir::ArrayValue>(value).elements.size());
    if (std::holds_alternative<ir::DictValue>(value)) return "d" + std::to_string(std::get<ir::DictValue>(value).entries.size());
    return "?";
}

int regCount(const ir::Function& fn) {
    int maxReg = 0;
    for (const ir::Inst& inst : fn.code) {
        maxReg = std::max({maxReg, inst.dst, inst.src1, inst.src2});
        for (int arg : inst.args) maxReg = std::max(maxReg, arg);
    }
    return maxReg + 1;
}

vm::Proto emitFunction(const ir::Function& fn, std::vector<std::string>* sourceFiles) {
    vm::Proto proto;
    proto.name = fn.name;
    proto.paramCount = fn.paramCount;
    proto.localCount = fn.localCount;
    proto.regCount = regCount(fn);
    proto.upvalues = fn.upvalues;

    /* Pre-populate VM constants from IR constants so CallNative's constant
       index references match. */
    std::unordered_map<std::string, int> constantIndex;
    for (std::size_t i = 0; i < fn.constants.size(); ++i) {
        proto.constants.push_back(fn.constants[i]);
        constantIndex.emplace(constantKey(fn.constants[i]), static_cast<int>(i));
    }
    auto addConstant = [&](const ir::Constant& value) {
        std::string key = constantKey(value);
        auto found = constantIndex.find(key);
        if (found != constantIndex.end()) return found->second;
        int index = static_cast<int>(proto.constants.size());
        proto.constants.push_back(value);
        constantIndex.emplace(std::move(key), index);
        return index;
    };

    int currentFile = -1;
    int currentLine = 0;
    int currentColumn = 0;
    int lastFile = -1;
    int lastLine = -1;
    int lastColumn = -1;

    auto fileIndex = [&](const std::string& name) {
        if (!sourceFiles || name.empty()) return -1;
        for (std::size_t i = 0; i < sourceFiles->size(); ++i) {
            if ((*sourceFiles)[i] == name) return static_cast<int>(i);
        }
        sourceFiles->push_back(name);
        return static_cast<int>(sourceFiles->size()) - 1;
    };

    auto setLocation = [&](const ir::Inst& inst) {
        currentFile = fileIndex(inst.sourceFile);
        currentLine = currentFile >= 0 ? inst.line : 0;
        currentColumn = currentFile >= 0 ? inst.column : 0;
    };

    auto emit = [&](vm::Op op, std::int32_t a = 0, std::int32_t b = 0, std::int32_t c = 0) {
        int at = static_cast<int>(proto.code.size());
        proto.code.push_back(vm::Inst{op, a, b, c});
        if (currentLine > 0 && currentFile >= 0 &&
            (currentFile != lastFile || currentLine != lastLine || currentColumn != lastColumn)) {
            proto.lines.push_back(vm::LineEntry{at, currentFile, currentLine, currentColumn});
            lastFile = currentFile;
            lastLine = currentLine;
            lastColumn = currentColumn;
        }
        return at;
    };

    std::vector<int> irToByte(fn.code.size() + 1, 0);
    struct Patch { int byteIndex; int irTarget; int field; };
    std::vector<Patch> patches;

    for (std::size_t i = 0; i < fn.code.size(); ++i) {
        const ir::Inst& inst = fn.code[i];
        setLocation(inst);
        irToByte[i] = static_cast<int>(proto.code.size());
        switch (inst.opcode) {
        case ir::Opcode::Constant: emit(vm::Op::PushConst, inst.dst, addConstant(inst.constant)); break;
        case ir::Opcode::Load: emit(vm::Op::LoadLocal, inst.dst, inst.src1); break;
        case ir::Opcode::Store: emit(vm::Op::StoreLocal, inst.src1, inst.src2); break;
        case ir::Opcode::Add: emit(vm::Op::Add, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Sub: emit(vm::Op::Sub, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Mul: emit(vm::Op::Mul, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Div: emit(vm::Op::Div, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Mod: emit(vm::Op::Mod, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Negate: emit(vm::Op::Negate, inst.dst, inst.src1); break;
        case ir::Opcode::Not: emit(vm::Op::Not, inst.dst, inst.src1); break;
        case ir::Opcode::Equal: emit(vm::Op::Equal, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::NotEqual: emit(vm::Op::NotEqual, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Less: emit(vm::Op::Less, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Greater: emit(vm::Op::Greater, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::LessEqual: emit(vm::Op::LessEqual, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::GreaterEqual: emit(vm::Op::GreaterEqual, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::And: emit(vm::Op::And, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Or: emit(vm::Op::Or, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::NewArray: emit(vm::Op::NewArray, inst.dst, inst.src1); break;
        case ir::Opcode::NewStruct: emit(vm::Op::NewStruct, inst.dst, inst.src1); break;
        case ir::Opcode::ArrayGet: emit(vm::Op::ArrayGet, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::ArraySet: emit(vm::Op::ArraySet, inst.src1, inst.src2, inst.dst); break;
        case ir::Opcode::ArrayLen: emit(vm::Op::ArrayLen, inst.dst, inst.src1); break;
        case ir::Opcode::ArraySlice: emit(vm::Op::ArraySlice, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::GetField: emit(vm::Op::GetField, inst.dst, inst.src1, inst.imm); break;
        case ir::Opcode::SetField: emit(vm::Op::SetField, inst.src1, inst.imm, inst.dst); break;
        case ir::Opcode::Jump: {
            int at = emit(vm::Op::Jump, inst.imm);
            patches.push_back(Patch{at, inst.imm, 0});
            break;
        }
        case ir::Opcode::JumpIfFalse: {
            int at = emit(vm::Op::JumpIfFalse, inst.src1, inst.imm);
            patches.push_back(Patch{at, inst.imm, 1});
            break;
        }
        case ir::Opcode::JumpIfTrue: {
            int at = emit(vm::Op::JumpIfTrue, inst.src1, inst.imm);
            patches.push_back(Patch{at, inst.imm, 1});
            break;
        }
        case ir::Opcode::Call:
            for (int arg : inst.args) emit(vm::Op::PushReg, arg);
            emit(vm::Op::Call, inst.dst, inst.imm, static_cast<std::int32_t>(inst.args.size()));
            break;
        case ir::Opcode::CallClosure:
            for (int arg : inst.args) emit(vm::Op::PushReg, arg);
            emit(vm::Op::CallClosure, inst.dst, inst.src1, static_cast<std::int32_t>(inst.args.size()));
            break;
        case ir::Opcode::CallNative:
            for (int arg : inst.args) emit(vm::Op::PushReg, arg);
            emit(vm::Op::CallNative, addConstant(ir::Constant(inst.name)),
                 static_cast<std::int32_t>(inst.args.size()), inst.dst);
            break;
        case ir::Opcode::Spawn:
            for (int arg : inst.args) emit(vm::Op::PushReg, arg);
            emit(vm::Op::Spawn, inst.dst, inst.imm, static_cast<std::int32_t>(inst.args.size()));
            break;
        case ir::Opcode::Yield:
            emit(vm::Op::Yield);
            break;
        case ir::Opcode::ChanNew:
            emit(vm::Op::ChanNew, inst.dst, inst.src1);
            break;
        case ir::Opcode::ChanSend:
            emit(vm::Op::ChanSend, inst.src1, inst.src2);
            break;
        case ir::Opcode::ChanRecv:
            emit(vm::Op::ChanRecv, inst.dst, inst.src1);
            break;
        case ir::Opcode::ChanClose:
            emit(vm::Op::ChanClose, inst.src1);
            break;
        case ir::Opcode::Closure:
            emit(vm::Op::Closure, inst.dst, inst.imm);
            break;
        case ir::Opcode::GetUpvalue:
            emit(vm::Op::GetUpvalue, inst.dst, inst.src1);
            break;
        case ir::Opcode::SetUpvalue:
            emit(vm::Op::SetUpvalue, inst.src1, inst.src2);
            break;
        case ir::Opcode::CloseUpvalue:
            emit(vm::Op::CloseUpvalue);
            break;
        case ir::Opcode::Print: emit(vm::Op::Print, inst.src1); break;
        case ir::Opcode::Exit: emit(vm::Op::ExitCall, inst.src1); break;
        case ir::Opcode::StrLen: emit(vm::Op::StrLen, inst.dst, inst.src1); break;
        case ir::Opcode::StrCharAt: emit(vm::Op::StrCharAt, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::StrSubstr:
            for (int arg : inst.args) emit(vm::Op::PushReg, arg);
            emit(vm::Op::StrSubstr, inst.dst, static_cast<std::int32_t>(inst.args.size()));
            break;
        case ir::Opcode::StrContains: emit(vm::Op::StrContains, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::StrIndexOf: emit(vm::Op::StrIndexOf, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::StrSplit: emit(vm::Op::StrSplit, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::DictNew: emit(vm::Op::DictNew, inst.dst); break;
        case ir::Opcode::DictGet: emit(vm::Op::DictGet, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::DictSet: emit(vm::Op::DictSet, inst.src1, inst.src2, inst.dst); break;
        case ir::Opcode::DictHas: emit(vm::Op::DictHas, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::DictLen: emit(vm::Op::DictLen, inst.dst, inst.src1); break;
        case ir::Opcode::DictKeys: emit(vm::Op::DictKeys, inst.dst, inst.src1); break;
        case ir::Opcode::Move: emit(vm::Op::Move, inst.dst, inst.src1); break;
        case ir::Opcode::PushHandler: {
            int at = emit(vm::Op::PushHandler, inst.imm);
            patches.push_back(Patch{at, inst.imm, 0});
            break;
        }
        case ir::Opcode::PopHandler: emit(vm::Op::PopHandler); break;
        case ir::Opcode::LoadError: emit(vm::Op::LoadError, inst.dst); break;
        case ir::Opcode::ReadLine: emit(vm::Op::ReadLine, inst.dst); break;
        case ir::Opcode::ReadInt: emit(vm::Op::ReadInt, inst.dst); break;
        case ir::Opcode::ReadDouble: emit(vm::Op::ReadDouble, inst.dst); break;
        case ir::Opcode::ReadFile: emit(vm::Op::ReadFile, inst.dst, inst.src1); break;
        case ir::Opcode::WriteFile: emit(vm::Op::WriteFile, inst.dst, inst.src1, inst.src2); break;
        case ir::Opcode::Return: emit(vm::Op::Return, inst.src1); break;
        }
    }
    irToByte[fn.code.size()] = static_cast<int>(proto.code.size());
    emit(vm::Op::Halt);

    for (const Patch& patch : patches) {
        int target = patch.irTarget >= 0 && patch.irTarget <= static_cast<int>(fn.code.size())
            ? irToByte[static_cast<std::size_t>(patch.irTarget)]
            : irToByte[fn.code.size()];
        vm::Inst& targetInst = proto.code[static_cast<std::size_t>(patch.byteIndex)];
        if (patch.field == 0) targetInst.a = target;
        else targetInst.b = target;
    }
    return proto;
}

}

vm::BytecodeModule emitBytecode(const ir::Module& module) {
    vm::BytecodeModule out;
    out.mainIndex = module.mainIndex;
    for (const ir::Function& fn : module.functions) {
        out.functions.push_back(emitFunction(fn, &out.sourceFiles));
    }
    for (const ir::ExternLib& lib : module.externLibs) {
        vm::BytecodeModule::ExternLib outLib;
        outLib.path = lib.path;
        for (const ir::ExternLib::Fn& fn : lib.functions) {
            outLib.functions.push_back({fn.name, fn.paramTypes, fn.returnType});
        }
        out.externLibs.push_back(std::move(outLib));
    }
    return out;
}

}
