#include "vyx/vm/vm.hpp"

#include "os.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <sstream>
#include <vector>

namespace vyx::vm {
namespace {

using Value = ir::Constant;

bool isTruthy(const Value& value) {
    if (std::holds_alternative<bool>(value)) return std::get<bool>(value);
    if (std::holds_alternative<std::monostate>(value)) return false;
    if (std::holds_alternative<std::int64_t>(value)) return std::get<std::int64_t>(value) != 0;
    if (std::holds_alternative<double>(value)) return std::get<double>(value) != 0.0;
    return !std::get<std::string>(value).empty();
}

bool valuesEqual(const Value& a, const Value& b) {
    if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<double>(b)) {
        return static_cast<double>(std::get<std::int64_t>(a)) == std::get<double>(b);
    }
    if (std::holds_alternative<double>(a) && std::holds_alternative<std::int64_t>(b)) {
        return std::get<double>(a) == static_cast<double>(std::get<std::int64_t>(b));
    }
    if (std::holds_alternative<ir::ArrayValue>(a) && std::holds_alternative<ir::ArrayValue>(b)) {
        const auto& va = std::get<ir::ArrayValue>(a);
        const auto& vb = std::get<ir::ArrayValue>(b);
        if (va.elements.size() != vb.elements.size()) return false;
        for (std::size_t i = 0; i < va.elements.size(); ++i) {
            if (!valuesEqual(*va.elements[i], *vb.elements[i])) return false;
        }
        return true;
    }
    return a == b;
}

bool numeric(const Value& value, double& out) {
    if (std::holds_alternative<std::int64_t>(value)) { out = static_cast<double>(std::get<std::int64_t>(value)); return true; }
    if (std::holds_alternative<double>(value)) { out = std::get<double>(value); return true; }
    return false;
}

bool bothInt(const Value& a, const Value& b) {
    return std::holds_alternative<std::int64_t>(a) && std::holds_alternative<std::int64_t>(b);
}

struct Frame {
    const Proto* proto = nullptr;
    std::size_t ip = 0;
    std::vector<Value> locals;
    std::vector<Value> regs;
    std::vector<Value> stack;
    int returnReg = -1;
};

Value& regAt(Frame& frame, int index) {
    if (index < 0) index = 0;
    if (index >= static_cast<int>(frame.regs.size())) frame.regs.resize(static_cast<std::size_t>(index + 1));
    return frame.regs[static_cast<std::size_t>(index)];
}

}

std::string Vm::format(const ir::Constant& value) {
    std::ostringstream out;
    if (std::holds_alternative<std::monostate>(value)) out << "nil";
    else if (std::holds_alternative<bool>(value)) out << (std::get<bool>(value) ? "true" : "false");
    else if (std::holds_alternative<std::int64_t>(value)) out << std::get<std::int64_t>(value);
    else if (std::holds_alternative<double>(value)) out << std::get<double>(value);
    else if (std::holds_alternative<std::string>(value)) out << std::get<std::string>(value);
    else if (std::holds_alternative<ir::ArrayValue>(value)) {
        const auto& arr = std::get<ir::ArrayValue>(value);
        out << "[";
        for (std::size_t i = 0; i < arr.elements.size(); ++i) {
            if (i) out << ", ";
            out << format(*arr.elements[i]);
        }
        out << "]";
    }
    return out.str();
}

bool Vm::run(const BytecodeModule& module, std::string& error) {
    if (module.mainIndex < 0 || module.mainIndex >= static_cast<int>(module.functions.size())) {
        error = "invalid main function index in bundle";
        return false;
    }

    std::vector<Frame> frames;
    auto pushFrame = [&](int fnIndex, std::vector<Value> args, int returnReg) {
        const Proto& proto = module.functions[static_cast<std::size_t>(fnIndex)];
        Frame frame;
        frame.proto = &proto;
        frame.locals.assign(static_cast<std::size_t>(std::max(0, proto.localCount)), Value{std::monostate{}});
        frame.regs.assign(static_cast<std::size_t>(std::max(0, proto.regCount)), Value{std::monostate{}});
        for (std::size_t i = 0; i < args.size() && i < frame.locals.size(); ++i) frame.locals[i] = args[i];
        frame.returnReg = returnReg;
        frames.push_back(std::move(frame));
    };

    pushFrame(module.mainIndex, {}, -1);

    while (!frames.empty()) {
        Frame& frame = frames.back();
        const Proto& proto = *frame.proto;
        if (frame.ip >= proto.code.size()) {
            frames.pop_back();
            continue;
        }

        auto runtimeError = [&](const std::string& msg) {
            error = "runtime error in '" + proto.name + "' at ip=" +
                std::to_string(static_cast<int>(frame.ip - 1)) + ": " + msg;
            return false;
        };

        const Inst& inst = proto.code[frame.ip++];
        switch (inst.op) {
        case Op::PushConst:
            regAt(frame, inst.a) = proto.constants[static_cast<std::size_t>(inst.b)];
            break;
        case Op::PushReg:
            frame.stack.push_back(regAt(frame, inst.a));
            break;
        case Op::LoadLocal: {
            Value value = std::monostate{};
            if (inst.b >= 0 && inst.b < static_cast<int>(frame.locals.size())) value = frame.locals[static_cast<std::size_t>(inst.b)];
            regAt(frame, inst.a) = value;
            break;
        }
        case Op::StoreLocal:
            if (inst.b >= 0) {
                if (inst.b >= static_cast<int>(frame.locals.size())) frame.locals.resize(static_cast<std::size_t>(inst.b + 1), Value{std::monostate{}});
                frame.locals[static_cast<std::size_t>(inst.b)] = regAt(frame, inst.a);
            }
            break;
        case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: case Op::Mod: {
            Value left = regAt(frame, inst.b);
            Value right = regAt(frame, inst.c);
            Value result;
            if (inst.op == Op::Add && std::holds_alternative<std::string>(left) && std::holds_alternative<std::string>(right)) {
                result = std::get<std::string>(left) + std::get<std::string>(right);
            } else if (bothInt(left, right) && inst.op != Op::Div) {
                std::int64_t a = std::get<std::int64_t>(left);
                std::int64_t b = std::get<std::int64_t>(right);
                if (inst.op == Op::Add) result = a + b;
                else if (inst.op == Op::Sub) result = a - b;
                else if (inst.op == Op::Mul) result = a * b;
                else if (inst.op == Op::Mod) {
                    if (b == 0) return runtimeError("division by zero");
                    result = a % b;
                }
            } else {
                double a = 0, b = 0;
                if (!numeric(left, a) || !numeric(right, b)) return runtimeError("numeric operand expected");
                if (inst.op == Op::Add) result = a + b;
                else if (inst.op == Op::Sub) result = a - b;
                else if (inst.op == Op::Mul) result = a * b;
                else if (inst.op == Op::Div) {
                    if (b == 0.0) return runtimeError("division by zero");
                    result = a / b;
                } else {
                    if (b == 0.0) return runtimeError("division by zero");
                    result = std::fmod(a, b);
                }
                if (std::holds_alternative<double>(result) && (inst.op == Op::Div) && bothInt(left, right)) {
                    double v = std::get<double>(result);
                    if (std::floor(v) == v && !std::isnan(v)) {
                        // keep integer division result as double only when not exact? print as int when divisible
                        if (std::get<std::int64_t>(right) != 0 && std::get<std::int64_t>(left) % std::get<std::int64_t>(right) == 0) result = std::get<std::int64_t>(left) / std::get<std::int64_t>(right);
                    }
                }
            }
            regAt(frame, inst.a) = result;
            break;
        }
        case Op::Negate: {
            const auto& v = static_cast<const std::variant<std::monostate, bool, std::int64_t, double, std::string, ir::ArrayValue>&>(regAt(frame, inst.b));
            if (std::holds_alternative<std::int64_t>(v)) {
                regAt(frame, inst.a) = -std::get<std::int64_t>(v);
                break;
            }
            if (std::holds_alternative<double>(v)) {
                regAt(frame, inst.a) = -std::get<double>(v);
                break;
            }
            return runtimeError("cannot negate value");
        }
        case Op::Not:
            regAt(frame, inst.a) = !isTruthy(regAt(frame, inst.b));
            break;
        case Op::Equal: regAt(frame, inst.a) = valuesEqual(regAt(frame, inst.b), regAt(frame, inst.c)); break;
        case Op::NotEqual: regAt(frame, inst.a) = !valuesEqual(regAt(frame, inst.b), regAt(frame, inst.c)); break;
        case Op::Less: case Op::Greater: case Op::LessEqual: case Op::GreaterEqual: {
            double a = 0, b = 0;
            if (!numeric(regAt(frame, inst.b), a) || !numeric(regAt(frame, inst.c), b)) return runtimeError("comparison needs numeric operands");
            bool out = false;
            if (inst.op == Op::Less) out = a < b;
            else if (inst.op == Op::Greater) out = a > b;
            else if (inst.op == Op::LessEqual) out = a <= b;
            else out = a >= b;
            regAt(frame, inst.a) = out;
            break;
        }
        case Op::And: regAt(frame, inst.a) = isTruthy(regAt(frame, inst.b)) && isTruthy(regAt(frame, inst.c)); break;
        case Op::Or: regAt(frame, inst.a) = isTruthy(regAt(frame, inst.b)) || isTruthy(regAt(frame, inst.c)); break;
        case Op::NewArray: {
            double dsize = 0;
            if (!numeric(regAt(frame, inst.b), dsize) || dsize < 0) return runtimeError("invalid array size");
            ir::ArrayValue arr;
            arr.elements.reserve(static_cast<std::size_t>(dsize));
            for (int i = 0; i < static_cast<int>(dsize); ++i) {
                arr.elements.push_back(std::make_shared<ir::Constant>(std::monostate{}));
            }
            regAt(frame, inst.a) = std::move(arr);
            break;
        }
        case Op::ArrayGet: {
            const auto& v = regAt(frame, inst.b);
            if (!std::holds_alternative<ir::ArrayValue>(v)) return runtimeError("index a non-array value");
            const auto& arr = std::get<ir::ArrayValue>(v);
            double d = 0;
            if (!numeric(regAt(frame, inst.c), d)) return runtimeError("array index must be numeric");
            std::int64_t idx = static_cast<std::int64_t>(d);
            if (idx < 0 || idx >= static_cast<std::int64_t>(arr.elements.size())) return runtimeError("array index out of bounds");
            regAt(frame, inst.a) = *arr.elements[static_cast<std::size_t>(idx)];
            break;
        }
        case Op::ArraySet: {
            auto& v = regAt(frame, inst.a);
            if (!std::holds_alternative<ir::ArrayValue>(v)) return runtimeError("set element of a non-array value");
            auto& arr = std::get<ir::ArrayValue>(v);
            double d = 0;
            if (!numeric(regAt(frame, inst.b), d)) return runtimeError("array index must be numeric");
            std::int64_t idx = static_cast<std::int64_t>(d);
            if (idx < 0 || idx >= static_cast<std::int64_t>(arr.elements.size())) return runtimeError("array index out of bounds");
            *arr.elements[static_cast<std::size_t>(idx)] = regAt(frame, inst.c);
            break;
        }
        case Op::ArrayLen: {
            const auto& v = regAt(frame, inst.b);
            if (!std::holds_alternative<ir::ArrayValue>(v)) return runtimeError("length of a non-array value");
            const auto& arr = std::get<ir::ArrayValue>(v);
            regAt(frame, inst.a) = static_cast<std::int64_t>(arr.elements.size());
            break;
        }
        case Op::GetField: {
            const auto& v = regAt(frame, inst.b);
            if (!std::holds_alternative<ir::ArrayValue>(v)) return runtimeError("field access on non-struct value");
            const auto& arr = std::get<ir::ArrayValue>(v);
            std::int64_t idx = inst.c;
            if (idx < 0 || idx >= static_cast<std::int64_t>(arr.elements.size())) return runtimeError("struct field index out of bounds");
            regAt(frame, inst.a) = *arr.elements[static_cast<std::size_t>(idx)];
            break;
        }
        case Op::SetField: {
            auto& v = regAt(frame, inst.a);
            if (!std::holds_alternative<ir::ArrayValue>(v)) return runtimeError("field assignment on non-struct value");
            auto& arr = std::get<ir::ArrayValue>(v);
            std::int64_t idx = inst.b;
            if (idx < 0 || idx >= static_cast<std::int64_t>(arr.elements.size())) return runtimeError("struct field index out of bounds");
            *arr.elements[static_cast<std::size_t>(idx)] = regAt(frame, inst.c);
            break;
        }
        case Op::Jump:
            frame.ip = static_cast<std::size_t>(std::max(0, inst.a));
            break;
        case Op::JumpIfFalse:
            if (!isTruthy(regAt(frame, inst.a))) frame.ip = static_cast<std::size_t>(std::max(0, inst.b));
            break;
        case Op::JumpIfTrue:
            if (isTruthy(regAt(frame, inst.a))) frame.ip = static_cast<std::size_t>(std::max(0, inst.b));
            break;
        case Op::Call: {
            int fnIndex = inst.b;
            int argc = inst.c;
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) return runtimeError("invalid function call");
            std::vector<Value> args;
            for (int i = 0; i < argc; ++i) {
                if (frame.stack.size() < static_cast<std::size_t>(argc - i)) return runtimeError("stack underflow in call");
            }
            for (int i = 0; i < argc; ++i) {
                std::size_t at = frame.stack.size() - static_cast<std::size_t>(argc) + static_cast<std::size_t>(i);
                args.push_back(frame.stack[at]);
            }
            frame.stack.resize(frame.stack.size() - static_cast<std::size_t>(std::max(0, argc)));
            int dst = inst.a;
            pushFrame(fnIndex, std::move(args), dst);
            break;
        }
        case Op::Print: {
            Value value = regAt(frame, inst.a);
            if (std::holds_alternative<std::string>(value)) {
                vyxrt_print_str(std::get<std::string>(value).c_str());
            } else if (std::holds_alternative<std::int64_t>(value)) {
                vyxrt_print_int(std::get<std::int64_t>(value));
            } else if (std::holds_alternative<double>(value)) {
                vyxrt_print_int(static_cast<long long>(std::get<double>(value)));
            } else if (std::holds_alternative<bool>(value)) {
                vyxrt_print_int(std::get<bool>(value) ? 1 : 0);
            } else {
                vyxrt_print_str("nil");
            }
            break;
        }
        case Op::Return: {
            Value result = inst.a >= 0 ? regAt(frame, inst.a) : Value{std::monostate{}};
            int dst = frame.returnReg;
            frames.pop_back();
            if (!frames.empty() && dst >= 0) regAt(frames.back(), dst) = result;
            break;
        }
        case Op::Halt:
            return true;
        }
    }
    return true;
}

}
