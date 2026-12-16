#include "vyx/vm/disasm.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace vyx::vm {
namespace {

/* ---- bytecode ------------------------------------------------------------ */

const char* opName(Op op) {
    switch (op) {
    case Op::PushConst: return "const";
    case Op::PushReg: return "push";
    case Op::LoadLocal: return "load";
    case Op::StoreLocal: return "store";
    case Op::Add: return "add";
    case Op::Sub: return "sub";
    case Op::Mul: return "mul";
    case Op::Div: return "div";
    case Op::Mod: return "mod";
    case Op::Negate: return "neg";
    case Op::Not: return "not";
    case Op::Equal: return "eq";
    case Op::NotEqual: return "ne";
    case Op::Less: return "lt";
    case Op::Greater: return "gt";
    case Op::LessEqual: return "le";
    case Op::GreaterEqual: return "ge";
    case Op::And: return "and";
    case Op::Or: return "or";
    case Op::NewArray: return "newarr";
    case Op::ArrayGet: return "aget";
    case Op::ArraySet: return "aset";
    case Op::ArrayLen: return "alen";
    case Op::GetField: return "getf";
    case Op::SetField: return "setf";
    case Op::Jump: return "jmp";
    case Op::JumpIfFalse: return "jf";
    case Op::JumpIfTrue: return "jt";
    case Op::Call: return "call";
    case Op::Print: return "print";
    case Op::Return: return "ret";
    case Op::Halt: return "halt";
    case Op::ReadLine: return "readline";
    case Op::ReadInt: return "readint";
    case Op::ReadDouble: return "readdouble";
    case Op::StrLen: return "strlen";
    case Op::StrCharAt: return "strcharat";
    case Op::StrSubstr: return "strsubstr";
    case Op::StrContains: return "strcontains";
    case Op::StrIndexOf: return "strindexof";
    case Op::StrSplit: return "strsplit";
    case Op::ArraySlice: return "aslice";
    case Op::Move: return "move";
    case Op::DictNew: return "dictnew";
    case Op::DictGet: return "dictget";
    case Op::DictSet: return "dictset";
    case Op::DictHas: return "dicthas";
    case Op::DictLen: return "dictlen";
    case Op::DictKeys: return "dictkeys";
    case Op::PushHandler: return "pushhandler";
    case Op::PopHandler: return "pophandler";
    case Op::LoadError: return "loaderror";
    case Op::ExitCall: return "exit";
    case Op::ReadFile: return "readfile";
    case Op::WriteFile: return "writefile";
    case Op::Closure: return "closure";
    case Op::GetUpvalue: return "getupvalue";
    case Op::SetUpvalue: return "setupvalue";
    case Op::CloseUpvalue: return "closeupvalue";
    case Op::CallClosure: return "callclosure";
    }
    return "?";
}

std::string quote(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(ch); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string formatConstant(const ir::Constant& value) {
    if (std::holds_alternative<std::monostate>(value)) return "nil";
    if (std::holds_alternative<bool>(value)) return std::get<bool>(value) ? "true" : "false";
    if (std::holds_alternative<std::int64_t>(value)) return std::to_string(std::get<std::int64_t>(value));
    if (std::holds_alternative<double>(value)) return std::to_string(std::get<double>(value));
    if (std::holds_alternative<std::string>(value)) return quote(std::get<std::string>(value));
    return "[" + std::to_string(std::get<ir::ArrayValue>(value).elements.size()) + " elems]";
}

/* Render one bytecode instruction. `codeSize` is used to flag jumps that fall
   outside the function so a corrupt bundle is obvious in the listing. */
void renderInst(const Proto& proto, std::size_t ip, std::string& out) {
    const Inst& inst = proto.code[ip];
    const std::string a = std::to_string(inst.a);
    const std::string b = std::to_string(inst.b);
    const std::string c = std::to_string(inst.c);

    char offset[16];
    std::snprintf(offset, sizeof(offset), "%4zu", ip);
    out += offset;
    out += "  ";

    const auto arity = [&](const std::string& rest) {
        out += opName(inst.op);
        out += std::string(8 - std::min<std::size_t>(8, std::string(opName(inst.op)).size()), ' ');
        out += rest;
    };

    switch (inst.op) {
    case Op::PushConst:
        arity("r" + a + ", " +
              (inst.b >= 0 && inst.b < static_cast<int>(proto.constants.size())
                   ? formatConstant(proto.constants[static_cast<std::size_t>(inst.b)])
                   : "<bad const " + b + ">"));
        break;
    case Op::PushReg: arity("r" + a); break;
    case Op::LoadLocal: arity("r" + a + ", s" + b); break;
    case Op::StoreLocal: arity("r" + a + ", s" + b); break;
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
        arity("r" + a + ", r" + b + ", r" + c);
        break;
    case Op::Negate:
    case Op::Not:
    case Op::ArrayLen:
        arity("r" + a + ", r" + b);
        break;
    case Op::NewArray: arity("r" + a + ", r" + b); break;
    case Op::ArrayGet: arity("r" + a + ", r" + b + "[" + c + "]"); break;
    case Op::ArraySet: arity("r" + a + "[" + b + "], r" + c); break;
    case Op::GetField: arity("r" + a + ", r" + b + "." + c); break;
    case Op::SetField: arity("r" + a + "." + b + ", r" + c); break;
    case Op::Closure: arity("r" + a + ", fn" + b); break;
    case Op::GetUpvalue: arity("r" + a + ", uv" + b); break;
    case Op::SetUpvalue: arity("uv" + a + ", r" + b); break;
    case Op::CloseUpvalue: arity(""); break;
    case Op::CallClosure: arity("r" + a + ", closure" + b + " (" + c + " args)"); break;
    case Op::Jump: arity("-> " + a); break;
    case Op::JumpIfFalse:
    case Op::JumpIfTrue:
        arity("r" + a + ", -> " + b);
        break;
    case Op::Call: arity("r" + a + ", fn" + b + " (" + c + " args)"); break;
    case Op::Print: arity("r" + a); break;
    case Op::Return: arity(inst.a >= 0 ? "r" + a : std::string("nil")); break;
    case Op::Halt: arity(""); break;
    }
    out += '\n';
}

/* ---- IR ------------------------------------------------------------------ */

void renderIrInst(const ir::Inst& inst, std::size_t ip, std::string& out) {
    char offset[16];
    std::snprintf(offset, sizeof(offset), "%4zu", ip);
    out += offset;
    out += "  ";

    const std::string name = ir::opcodeName(inst.opcode);
    out += name;
    out += std::string(8 - std::min<std::size_t>(8, name.size()), ' ');

    const auto dst = [&] { return inst.dst >= 0 ? "r" + std::to_string(inst.dst) : std::string("-"); };
    const auto src1 = [&] { return inst.src1 >= 0 ? "r" + std::to_string(inst.src1) : std::string("-"); };
    const auto src2 = [&] { return inst.src2 >= 0 ? "r" + std::to_string(inst.src2) : std::string("-"); };

    switch (inst.opcode) {
    case ir::Opcode::Constant:
        out += dst() + " = " + formatConstant(inst.constant);
        break;
    case ir::Opcode::Load: out += dst() + ", s" + std::to_string(inst.src1); break;
    case ir::Opcode::Store: out += "r" + std::to_string(inst.src1) + ", s" + std::to_string(inst.src2); break;
    case ir::Opcode::Add:
    case ir::Opcode::Sub:
    case ir::Opcode::Mul:
    case ir::Opcode::Div:
    case ir::Opcode::Mod:
    case ir::Opcode::Equal:
    case ir::Opcode::NotEqual:
    case ir::Opcode::Less:
    case ir::Opcode::Greater:
    case ir::Opcode::LessEqual:
    case ir::Opcode::GreaterEqual:
    case ir::Opcode::And:
    case ir::Opcode::Or:
        out += dst() + ", " + src1() + ", " + src2();
        break;
    case ir::Opcode::Negate:
    case ir::Opcode::Not:
    case ir::Opcode::ArrayLen:
    case ir::Opcode::NewArray:
    case ir::Opcode::GetField:
        out += dst() + ", " + src1();
        break;
    case ir::Opcode::ArrayGet: out += dst() + ", " + src1() + "[" + src2() + "]"; break;
    case ir::Opcode::ArraySet: out += src1() + "[" + src2() + "], " + dst(); break;
    case ir::Opcode::SetField:
        out += src1() + "." + std::to_string(inst.imm) + ", " + dst();
        break;
    case ir::Opcode::Jump: out += "-> " + std::to_string(inst.imm); break;
    case ir::Opcode::JumpIfFalse:
    case ir::Opcode::JumpIfTrue:
        out += src1() + ", -> " + std::to_string(inst.imm);
        break;
    case ir::Opcode::Call:
        out += dst() + ", " + inst.name + "(";
        for (std::size_t i = 0; i < inst.args.size(); ++i) {
            if (i) out += ", ";
            out += "r" + std::to_string(inst.args[i]);
        }
        out += ")";
        break;
    case ir::Opcode::Print: out += src1(); break;
    case ir::Opcode::Return: out += inst.src1 >= 0 ? src1() : std::string("nil"); break;
    }
    out += '\n';
}

/* ---- shared statistics --------------------------------------------------- */

struct Tally {
    std::size_t instructions = 0;
    std::size_t registers = 0;
    std::size_t slots = 0;
    std::size_t constants = 0;
    std::size_t jumps = 0;
    std::size_t calls = 0;
};

void appendHistogram(const std::vector<std::pair<std::string, std::size_t>>& counts,
                     std::string& out) {
    std::vector<std::pair<std::string, std::size_t>> sorted = counts;
    std::sort(sorted.begin(), sorted.end(), [](const auto& lhs, const auto& rhs) {
        if (lhs.second != rhs.second) return lhs.second > rhs.second;
        return lhs.first < rhs.first;
    });

    std::size_t widest = 0;
    for (const auto& entry : sorted) widest = std::max(widest, entry.first.size());

    for (const auto& entry : sorted) {
        if (entry.second == 0) continue;
        out += "    ";
        out += entry.first;
        out += std::string(widest - entry.first.size() + 2, ' ');
        out += std::to_string(entry.second);
        out += '\n';
    }
}

}  // namespace

std::string disassemble(const BytecodeModule& module) {
    std::string out;
    out.reserve(4096);

    for (std::size_t f = 0; f < module.functions.size(); ++f) {
        const Proto& proto = module.functions[f];
        out += "fn ";
        out += proto.name;
        out += " (regs ";
        out += std::to_string(proto.regCount);
        out += ", slots ";
        out += std::to_string(proto.localCount);
        out += ", consts ";
        out += std::to_string(proto.constants.size());
        out += ')';
        if (static_cast<int>(f) == module.mainIndex) out += "  [entry]";
        out += '\n';

        for (std::size_t ip = 0; ip < proto.code.size(); ++ip) {
            renderInst(proto, ip, out);
        }
        out += '\n';
    }
    return out;
}

std::string statistics(const BytecodeModule& module) {
    Tally total;
    std::vector<std::pair<std::string, std::size_t>> histogram;
    histogram.reserve(32);
    for (int op = 1; op <= 55; ++op) histogram.emplace_back(opName(static_cast<Op>(op)), 0);

    for (const Proto& proto : module.functions) {
        total.instructions += proto.code.size();
        total.registers += static_cast<std::size_t>(std::max(0, proto.regCount));
        total.slots += static_cast<std::size_t>(std::max(0, proto.localCount));
        total.constants += proto.constants.size();
        for (const Inst& inst : proto.code) {
            const int index = static_cast<int>(inst.op) - 1;
            if (index >= 0 && index < static_cast<int>(histogram.size())) ++histogram[static_cast<std::size_t>(index)].second;
            if (inst.op == Op::Jump || inst.op == Op::JumpIfFalse || inst.op == Op::JumpIfTrue) ++total.jumps;
            if (inst.op == Op::Call) ++total.calls;
        }
    }

    std::string out;
    out.reserve(1024);
    out += "bytecode statistics\n";
    out += "  functions    " + std::to_string(module.functions.size()) + '\n';
    out += "  instructions " + std::to_string(total.instructions) + '\n';
    out += "  registers    " + std::to_string(total.registers) + '\n';
    out += "  slots        " + std::to_string(total.slots) + '\n';
    out += "  constants    " + std::to_string(total.constants) + '\n';
    out += "  jumps        " + std::to_string(total.jumps) + '\n';
    out += "  calls        " + std::to_string(total.calls) + '\n';
    if (!module.functions.empty()) {
        out += "  avg/function ";
        out += std::to_string(total.instructions / module.functions.size());
        out += '\n';
    }
    out += "opcodes\n";
    appendHistogram(histogram, out);
    return out;
}

std::string disassemble(const ir::Module& module) {
    std::string out;
    out.reserve(4096);

    for (std::size_t f = 0; f < module.functions.size(); ++f) {
        const ir::Function& fn = module.functions[f];
        out += "fn ";
        out += fn.name;
        out += " (params ";
        out += std::to_string(fn.paramCount);
        out += ", slots ";
        out += std::to_string(fn.localCount);
        out += ", ir ";
        out += std::to_string(fn.code.size());
        out += ')';
        if (static_cast<int>(f) == module.mainIndex) out += "  [entry]";
        out += '\n';
        for (std::size_t ip = 0; ip < fn.code.size(); ++ip) renderIrInst(fn.code[ip], ip, out);
        out += '\n';
    }
    return out;
}

std::string statistics(const ir::Module& module) {
    std::size_t instructions = 0;
    std::size_t registers = 0;
    std::size_t slots = 0;
    std::vector<std::pair<std::string, std::size_t>> histogram;
    histogram.reserve(32);
    for (int op = 0; op < 30; ++op) histogram.emplace_back(ir::opcodeName(static_cast<ir::Opcode>(op)), 0);

    for (const ir::Function& fn : module.functions) {
        instructions += fn.code.size();
        slots += static_cast<std::size_t>(std::max(0, fn.localCount));
        int maxRegister = 0;
        for (const ir::Inst& inst : fn.code) {
            maxRegister = std::max({maxRegister, inst.dst, inst.src1, inst.src2});
            for (const int arg : inst.args) maxRegister = std::max(maxRegister, arg);
            const int index = static_cast<int>(inst.opcode);
            if (index >= 0 && index < static_cast<int>(histogram.size())) ++histogram[static_cast<std::size_t>(index)].second;
        }
        registers += static_cast<std::size_t>(maxRegister + 1);
    }

    std::string out;
    out.reserve(1024);
    out += "ir statistics\n";
    out += "  functions    " + std::to_string(module.functions.size()) + '\n';
    out += "  instructions " + std::to_string(instructions) + '\n';
    out += "  registers    " + std::to_string(registers) + '\n';
    out += "  slots        " + std::to_string(slots) + '\n';
    out += "opcodes\n";
    appendHistogram(histogram, out);
    return out;
}

}  // namespace vyx::vm
