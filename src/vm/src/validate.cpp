#include "vyx/vm/validate.hpp"

#include <cstddef>

namespace vyx::vm {
namespace {

bool isRegisterOp(Op op) {
    switch (op) {
    case Op::PushConst:
    case Op::PushReg:
    case Op::LoadLocal:
    case Op::StoreLocal:
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::Div:
    case Op::Mod:
    case Op::Negate:
    case Op::Not:
    case Op::Equal:
    case Op::NotEqual:
    case Op::Less:
    case Op::Greater:
    case Op::LessEqual:
    case Op::GreaterEqual:
    case Op::And:
    case Op::Or:
    case Op::NewArray:
    case Op::NewStruct:
    case Op::ArrayGet:
    case Op::ArraySet:
    case Op::ArrayLen:
    case Op::GetField:
    case Op::SetField:
    case Op::Jump:
    case Op::JumpIfFalse:
    case Op::JumpIfTrue:
    case Op::Call:
    case Op::Print:
    case Op::Return:
    case Op::Halt:
    case Op::ReadLine:
    case Op::ReadInt:
    case Op::ReadDouble:
    case Op::StrLen:
    case Op::StrCharAt:
    case Op::StrSubstr:
    case Op::StrContains:
    case Op::StrIndexOf:
    case Op::StrSplit:
    case Op::ArraySlice:
    case Op::Move:
    case Op::DictNew:
    case Op::DictGet:
    case Op::DictSet:
    case Op::DictHas:
    case Op::DictLen:
    case Op::DictKeys:
    case Op::PushHandler:
    case Op::PopHandler:
    case Op::LoadError:
    case Op::ExitCall:
    case Op::ReadFile:
    case Op::WriteFile:
    case Op::Closure:
    case Op::GetUpvalue:
    case Op::SetUpvalue:
    case Op::CloseUpvalue:
    case Op::CallClosure:
    case Op::CallNative:
    case Op::Spawn:
    case Op::Yield:
    case Op::ChanNew:
    case Op::ChanSend:
    case Op::ChanRecv:
    case Op::ChanClose:
        return true;
    }
    return false;
}

struct Checker {
    const BytecodeModule& module;
    std::string& error;

    bool fail(const Proto& proto, std::size_t ip, const char* message) {
        error = "invalid bytecode in '";
        error += proto.name;
        error += "' at ip=";
        error += std::to_string(ip);
        error += ": ";
        error += message;
        return false;
    }

    bool reg(const Proto& proto, std::size_t ip, std::int32_t value, const char* what) {
        if (value < 0 || value >= proto.regCount) {
            error = "invalid bytecode in '";
            error += proto.name;
            error += "' at ip=";
            error += std::to_string(ip);
            error += ": ";
            error += what;
            error += " register out of range";
            return false;
        }
        return true;
    }

    bool slot(const Proto& proto, std::size_t ip, std::int32_t value) {
        if (value < 0 || value >= proto.localCount) {
            error = "invalid bytecode in '";
            error += proto.name;
            error += "' at ip=";
            error += std::to_string(ip);
            error += ": local slot out of range";
            return false;
        }
        return true;
    }

    bool target(const Proto& proto, std::size_t ip, std::int32_t value) {
        if (value < 0 || value > static_cast<std::int32_t>(proto.code.size())) {
            error = "invalid bytecode in '";
            error += proto.name;
            error += "' at ip=";
            error += std::to_string(ip);
            error += ": jump target out of range";
            return false;
        }
        return true;
    }

    bool run() {
        if (module.mainIndex < 0 ||
            module.mainIndex >= static_cast<std::int32_t>(module.functions.size())) {
            error = "invalid main function index";
            return false;
        }

        for (const Proto& proto : module.functions) {
            if (proto.paramCount < 0 || proto.localCount < 0 || proto.regCount < 0) {
                error = "invalid bytecode in '" + proto.name + "': negative frame size";
                return false;
            }
            std::int32_t previousLineIp = -1;
            for (const LineEntry& entry : proto.lines) {
                if (entry.ip < 0 || entry.ip >= static_cast<std::int32_t>(proto.code.size())) {
                    return fail(proto, 0, "line table ip out of range");
                }
                if (entry.file < 0 || entry.file >= static_cast<std::int32_t>(module.sourceFiles.size())) {
                    return fail(proto, 0, "line table file index out of range");
                }
                if (entry.line <= 0 || entry.column <= 0) {
                    return fail(proto, 0, "invalid line table position");
                }
                if (entry.ip <= previousLineIp) {
                    return fail(proto, 0, "line table not sorted");
                }
                previousLineIp = entry.ip;
            }
            for (std::size_t ip = 0; ip < proto.code.size(); ++ip) {
                const Inst& inst = proto.code[ip];
                if (!isRegisterOp(inst.op)) return fail(proto, ip, "unknown opcode");

                switch (inst.op) {
                case Op::PushConst:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (inst.b < 0 || inst.b >= static_cast<std::int32_t>(proto.constants.size())) {
                        return fail(proto, ip, "constant index out of range");
                    }
                    break;

                case Op::PushReg:
                    if (!reg(proto, ip, inst.a, "source")) return false;
                    break;

                case Op::LoadLocal:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!slot(proto, ip, inst.b)) return false;
                    break;

                case Op::StoreLocal:
                    if (!reg(proto, ip, inst.a, "source")) return false;
                    if (!slot(proto, ip, inst.b)) return false;
                    break;

                case Op::Add:
                case Op::Sub:
                case Op::Mul:
                case Op::Div:
                case Op::Mod:
                case Op::Equal:
                case Op::NotEqual:
                case Op::Less:
                case Op::Greater:
                case Op::LessEqual:
                case Op::GreaterEqual:
                case Op::And:
                case Op::Or:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "left operand")) return false;
                    if (!reg(proto, ip, inst.c, "right operand")) return false;
                    break;

                case Op::Negate:
                case Op::Not:
                case Op::ArrayLen:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "operand")) return false;
                    break;

                case Op::NewArray:
                case Op::NewStruct:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "size")) return false;
                    break;

                case Op::ArrayGet:
                case Op::ArraySet:
                    if (!reg(proto, ip, inst.a, "array")) return false;
                    if (!reg(proto, ip, inst.b, "index")) return false;
                    if (!reg(proto, ip, inst.c, "element")) return false;
                    break;

                case Op::GetField:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "object")) return false;
                    if (inst.c < 0) return fail(proto, ip, "negative field index");
                    break;

                case Op::SetField:
                    if (!reg(proto, ip, inst.a, "object")) return false;
                    if (inst.b < 0) return fail(proto, ip, "negative field index");
                    if (!reg(proto, ip, inst.c, "value")) return false;
                    break;

                case Op::ReadLine:
                case Op::ReadInt:
                case Op::ReadDouble:
                case Op::ReadFile:
                case Op::DictNew:
                case Op::LoadError:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    break;

                case Op::StrLen:
                case Op::DictLen:
                case Op::DictKeys:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "operand")) return false;
                    break;

                case Op::StrCharAt:
                case Op::StrContains:
                case Op::StrIndexOf:
                case Op::StrSplit:
                case Op::WriteFile:
                case Op::DictGet:
                case Op::DictHas:
                case Op::ArraySlice:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "left operand")) return false;
                    if (!reg(proto, ip, inst.c, "right operand")) return false;
                    break;

                case Op::StrSubstr:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (inst.b < 0 || inst.b > 1024) return fail(proto, ip, "invalid argument count");
                    break;

                case Op::DictSet:
                    if (!reg(proto, ip, inst.a, "dict")) return false;
                    if (!reg(proto, ip, inst.b, "key")) return false;
                    if (!reg(proto, ip, inst.c, "value")) return false;
                    break;

                case Op::Move:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "source")) return false;
                    break;

                case Op::Closure:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (inst.b < 0 || inst.b >= static_cast<std::int32_t>(module.functions.size()))
                        return fail(proto, ip, "closure target out of range");
                    break;

                case Op::GetUpvalue:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (inst.b < 0) return fail(proto, ip, "upvalue index out of range");
                    break;

                case Op::SetUpvalue:
                    if (inst.a < 0) return fail(proto, ip, "upvalue index out of range");
                    if (!reg(proto, ip, inst.b, "source")) return false;
                    break;

                case Op::CloseUpvalue:
                    break;

                case Op::CallClosure:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "closure")) return false;
                    if (inst.c < 0) return fail(proto, ip, "argument count out of range");
                    break;

                case Op::CallNative:
                    if (!reg(proto, ip, inst.c, "destination")) return false;
                    if (inst.a < 0 || inst.a >= static_cast<std::int32_t>(proto.constants.size()))
                        return fail(proto, ip, "native name constant index out of range");
                    if (inst.b < 0) return fail(proto, ip, "negative argument count");
                    break;

                case Op::Spawn:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (inst.b < 0 || inst.b >= static_cast<std::int32_t>(module.functions.size()))
                        return fail(proto, ip, "spawn target out of range");
                    if (inst.c < 0) return fail(proto, ip, "negative argument count");
                    break;

                case Op::Yield:
                    break;

                case Op::ChanNew:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "capacity")) return false;
                    break;

                case Op::ChanSend:
                    if (!reg(proto, ip, inst.a, "channel")) return false;
                    if (!reg(proto, ip, inst.b, "value")) return false;
                    break;

                case Op::ChanRecv:
                    if (!reg(proto, ip, inst.a, "destination")) return false;
                    if (!reg(proto, ip, inst.b, "channel")) return false;
                    break;

                case Op::ChanClose:
                    if (!reg(proto, ip, inst.a, "channel")) return false;
                    break;

                case Op::ExitCall:
                    if (!reg(proto, ip, inst.a, "exit code")) return false;
                    break;

                case Op::PushHandler:
                    if (!target(proto, ip, inst.a)) return false;
                    break;

                case Op::PopHandler:
                    break;

                case Op::Jump:
                    if (!target(proto, ip, inst.a)) return false;
                    break;

                case Op::JumpIfFalse:
                case Op::JumpIfTrue:
                    if (!reg(proto, ip, inst.a, "condition")) return false;
                    if (!target(proto, ip, inst.b)) return false;
                    break;

                case Op::Call:
                    if (inst.a < -1 || (inst.a >= 0 && !reg(proto, ip, inst.a, "destination"))) return false;
                    if (inst.b < 0 || inst.b >= static_cast<std::int32_t>(module.functions.size())) {
                        return fail(proto, ip, "call target out of range");
                    }
                    if (inst.c < 0) return fail(proto, ip, "negative argument count");
                    break;

                case Op::Print:
                    if (!reg(proto, ip, inst.a, "value")) return false;
                    break;

                case Op::Return:
                    if (inst.a < -1) return fail(proto, ip, "invalid return register");
                    if (inst.a >= 0 && !reg(proto, ip, inst.a, "return value")) return false;
                    break;

                case Op::Halt:
                    break;
                }
            }
        }
        return true;
    }
};

}  // namespace

bool validateBytecode(const BytecodeModule& module, std::string& error) {
    Checker checker{module, error};
    return checker.run();
}

}  // namespace vyx::vm
