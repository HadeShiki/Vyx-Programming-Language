#include "vyx/ir/ir.hpp"
#include "vyx/ir/ir_printer.hpp"
#include "vyx/vm/opcode_names.generated.hpp"

#include <cstddef>
#include <sstream>

namespace vyx::ir {

UpvalueCell::~UpvalueCell() {
    delete closedValue;
}

const char* opcodeName(Opcode opcode) {
    const auto index = static_cast<std::size_t>(opcode);
    constexpr std::size_t count = sizeof(vyx::generated::kIrOpcodeNames) /
                                  sizeof(vyx::generated::kIrOpcodeNames[0]);
    return index < count ? vyx::generated::kIrOpcodeNames[index] : "?";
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
