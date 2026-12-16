#include "vyx/ir/ir.hpp"
#include "vyx/ir/ir_printer.hpp"

#include <sstream>

namespace vyx::ir {

UpvalueCell::~UpvalueCell() {
    delete closedValue;
}

const char* opcodeName(Opcode opcode) {
    switch (opcode) {
    case Opcode::Constant: return "const";
    case Opcode::Load: return "load";
    case Opcode::Store: return "store";
    case Opcode::Add: return "add";
    case Opcode::Sub: return "sub";
    case Opcode::Mul: return "mul";
    case Opcode::Div: return "div";
    case Opcode::Mod: return "mod";
    case Opcode::Negate: return "neg";
    case Opcode::Not: return "not";
    case Opcode::Equal: return "eq";
    case Opcode::NotEqual: return "ne";
    case Opcode::Less: return "lt";
    case Opcode::Greater: return "gt";
    case Opcode::LessEqual: return "le";
    case Opcode::GreaterEqual: return "ge";
    case Opcode::And: return "and";
    case Opcode::Or: return "or";
    case Opcode::NewArray: return "newarray";
    case Opcode::ArrayGet: return "arrayget";
    case Opcode::ArraySet: return "arrayset";
    case Opcode::ArrayLen: return "arraylen";
    case Opcode::ArraySlice: return "arrayslice";
    case Opcode::GetField: return "getfield";
    case Opcode::SetField: return "setfield";
    case Opcode::Jump: return "jmp";
    case Opcode::JumpIfFalse: return "jfalse";
    case Opcode::JumpIfTrue: return "jtrue";
    case Opcode::Call: return "call";
    case Opcode::Print: return "print";
    case Opcode::ReadLine: return "readline";
    case Opcode::ReadInt: return "readint";
    case Opcode::ReadDouble: return "readdouble";
    case Opcode::StrLen: return "strlen";
    case Opcode::StrCharAt: return "strcharat";
    case Opcode::StrSubstr: return "strsubstr";
    case Opcode::StrContains: return "strcontains";
    case Opcode::StrIndexOf: return "strindexof";
    case Opcode::StrSplit: return "strsplit";
    case Opcode::DictNew: return "dictnew";
    case Opcode::DictGet: return "dictget";
    case Opcode::DictSet: return "dictset";
    case Opcode::DictHas: return "dicthas";
    case Opcode::DictLen: return "dictlen";
    case Opcode::DictKeys: return "dictkeys";
    case Opcode::PushHandler: return "pushhandler";
    case Opcode::PopHandler: return "pophandler";
    case Opcode::LoadError: return "loaderror";
    case Opcode::Exit: return "exit";
    case Opcode::ReadFile: return "readfile";
    case Opcode::WriteFile: return "writefile";
    case Opcode::Move: return "move";
    case Opcode::Return: return "ret";
    case Opcode::Closure: return "closure";
    case Opcode::GetUpvalue: return "getupvalue";
    case Opcode::SetUpvalue: return "setupvalue";
    case Opcode::CloseUpvalue: return "closeupvalue";
    case Opcode::CallClosure: return "callclosure";
    }
    return "?";
}

}

namespace vyx {
namespace {

std::string constantText(const ir::Constant& value) {
    std::ostringstream out;
    if (std::holds_alternative<std::monostate>(value)) out << "nil";
    else if (std::holds_alternative<bool>(value)) out << (std::get<bool>(value) ? "true" : "false");
    else if (std::holds_alternative<std::int64_t>(value)) out << std::get<std::int64_t>(value);
    else if (std::holds_alternative<double>(value)) out << std::get<double>(value);
    else if (std::holds_alternative<ir::ArrayValue>(value)) out << "<array>";
    else if (std::holds_alternative<ir::DictValue>(value)) out << "<dict>";
    else out << '"' << std::get<std::string>(value) << '"';
    return out.str();
}

}

std::string printIr(const ir::Module& module) {
    std::ostringstream out;
    for (const ir::Function& fn : module.functions) {
        out << "fn " << fn.name << " locals=" << fn.localCount << '\n';
        for (std::size_t i = 0; i < fn.code.size(); ++i) {
            const ir::Inst& inst = fn.code[i];
            out << "  " << i << ": " << ir::opcodeName(inst.opcode);
            if (inst.dst >= 0) out << " r" << inst.dst;
            if (std::holds_alternative<std::monostate>(inst.constant)) {
                if (inst.src1 >= 0) out << " r" << inst.src1;
                if (inst.src2 >= 0) out << " r" << inst.src2;
            } else {
                out << " " << constantText(inst.constant);
            }
            if (inst.imm != 0) out << " #" << inst.imm;
            if (!inst.name.empty()) out << " " << inst.name;
            out << '\n';
        }
    }
    return out.str();
}

}
