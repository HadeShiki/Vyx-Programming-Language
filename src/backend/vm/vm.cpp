#include "backend/vm/vm.hpp"

#include "os.h"

#include <cmath>
#include <cstdint>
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
    else out << std::get<std::string>(value);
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
                    if (b == 0) { error = "runtime error: division by zero"; return false; }
                    result = a % b;
                }
            } else {
                double a = 0, b = 0;
                if (!numeric(left, a) || !numeric(right, b)) { error = "runtime error: numeric operand expected"; return false; }
                if (inst.op == Op::Add) result = a + b;
                else if (inst.op == Op::Sub) result = a - b;
                else if (inst.op == Op::Mul) result = a * b;
                else if (inst.op == Op::Div) {
                    if (b == 0.0) { error = "runtime error: division by zero"; return false; }
                    result = a / b;
                } else {
                    if (b == 0.0) { error = "runtime error: division by zero"; return false; }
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
            Value operand = regAt(frame, inst.b);
            if (std::holds_alternative<std::int64_t>(operand)) regAt(frame, inst.a) = -std::get<std::int64_t>(operand);
            else if (std::holds_alternative<double>(operand)) regAt(frame, inst.a) = -std::get<double>(operand);
            else { error = "runtime error: cannot negate value"; return false; }
            break;
        }
        case Op::Not:
            regAt(frame, inst.a) = !isTruthy(regAt(frame, inst.b));
            break;
        case Op::Equal: regAt(frame, inst.a) = valuesEqual(regAt(frame, inst.b), regAt(frame, inst.c)); break;
        case Op::NotEqual: regAt(frame, inst.a) = !valuesEqual(regAt(frame, inst.b), regAt(frame, inst.c)); break;
        case Op::Less: case Op::Greater: case Op::LessEqual: case Op::GreaterEqual: {
            double a = 0, b = 0;
            if (!numeric(regAt(frame, inst.b), a) || !numeric(regAt(frame, inst.c), b)) { error = "runtime error: comparison needs numeric operands"; return false; }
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
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) { error = "runtime error: invalid function call"; return false; }
            std::vector<Value> args;
            for (int i = 0; i < argc; ++i) {
                if (frame.stack.size() < static_cast<std::size_t>(argc - i)) { error = "runtime error: stack underflow in call"; return false; }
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
