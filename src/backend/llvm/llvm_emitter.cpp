#include "backend/llvm/llvm_emitter.hpp"

#include <sstream>
#include <unordered_map>

namespace vyx {
namespace {

std::string escapeLlvmString(const std::string& text) {
    std::ostringstream out;
    for (char ch : text) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c == '\n') out << "\\0A";
        else if (c == '\t') out << "\\09";
        else if (c == '"') out << "\\22";
        else if (c == '\\') out << "\\5C";
        else if (c < 0x20 || c > 0x7e) {
            const char* hex = "0123456789ABCDEF";
            out << '\\' << hex[(c >> 4) & 0xf] << hex[c & 0xf];
        } else {
            out << ch;
        }
    }
    return out.str();
}

std::string regName(int reg) {
    return "%r" + std::to_string(reg);
}

bool isStringConstant(const ir::Inst& inst) {
    return inst.opcode == ir::Opcode::Constant && std::holds_alternative<std::string>(inst.constant);
}

}

std::string emitLlvmIr(const ir::Module& module) {
    std::ostringstream out;
    out << "; Vyx LLVM IR (subset emitter: main + integer/string paths)\n";
    out << "declare i32 @printf(i8*, ...)\n\n";

    std::unordered_map<std::string, int> strings;
    auto stringId = [&](const std::string& text) {
        auto found = strings.find(text);
        if (found != strings.end()) return found->second;
        int id = static_cast<int>(strings.size());
        strings.emplace(text, id);
        return id;
    };

    const ir::Function* mainFn = nullptr;
    for (const ir::Function& fn : module.functions) {
        if (fn.name != "main") {
            std::string params;
            for (int i = 0; i < fn.paramCount; ++i) {
                if (i) params += ", ";
                params += "i64 %arg" + std::to_string(i);
            }
            out << "define i64 @" << fn.name << "(" << params << ") {\n";
            out << "entry:\n  ret i64 0\n}\n\n";
        } else {
            mainFn = &fn;
        }
    }
    if (!mainFn) mainFn = &module.functions.back();

    for (const ir::Inst& inst : mainFn->code) {
        if (isStringConstant(inst)) (void)stringId(std::get<std::string>(inst.constant));
    }
    for (const auto& entry : strings) {
        out << "@.str." << entry.second << " = private unnamed_addr constant ["
            << entry.first.size() + 1 << " x i8] c\""
            << escapeLlvmString(entry.first) << "\\00\"\n";
    }
    if (!strings.empty()) out << '\n';
    out << "@.fmt.s = private unnamed_addr constant [4 x i8] c\"%s\\0A\\00\"\n";
    out << "@.fmt.i = private unnamed_addr constant [6 x i8] c\"%lld\\0A\\00\"\n\n";

    out << "define i32 @main() {\nentry:\n";
    for (int slot = 0; slot < mainFn->localCount; ++slot) {
        out << "  %slot" << slot << " = alloca i64\n  store i64 0, i64* %slot" << slot << "\n";
    }

    std::unordered_map<int, char> regType;
    for (const ir::Inst& inst : mainFn->code) {
        switch (inst.opcode) {
        case ir::Opcode::Constant: {
            if (std::holds_alternative<std::string>(inst.constant)) {
                int id = stringId(std::get<std::string>(inst.constant));
                out << "  " << regName(inst.dst) << " = getelementptr inbounds (["
                    << std::get<std::string>(inst.constant).size() + 1 << " x i8], ptr @.str." << id << ", i64 0, i64 0)\n";
                regType[inst.dst] = 's';
            } else if (std::holds_alternative<bool>(inst.constant)) {
                out << "  " << regName(inst.dst) << " = add i64 " << (std::get<bool>(inst.constant) ? 1 : 0) << ", 0\n";
                regType[inst.dst] = 'i';
            } else if (std::holds_alternative<double>(inst.constant)) {
                out << "  " << regName(inst.dst) << " = add i64 0, 0\n";
                regType[inst.dst] = 'i';
            } else if (std::holds_alternative<std::int64_t>(inst.constant)) {
                out << "  " << regName(inst.dst) << " = add i64 " << std::get<std::int64_t>(inst.constant) << ", 0\n";
                regType[inst.dst] = 'i';
            } else {
                out << "  " << regName(inst.dst) << " = add i64 0, 0\n";
                regType[inst.dst] = 'i';
            }
            break;
        }
        case ir::Opcode::Load:
            out << "  " << regName(inst.dst) << " = load i64, i64* %slot" << inst.src1 << "\n";
            regType[inst.dst] = 'i';
            break;
        case ir::Opcode::Store:
            out << "  store i64 " << regName(inst.src1) << ", i64* %slot" << inst.src2 << "\n";
            break;
        case ir::Opcode::Add: case ir::Opcode::Sub: case ir::Opcode::Mul: case ir::Opcode::Div: case ir::Opcode::Mod: {
            const char* op = inst.opcode == ir::Opcode::Add ? "add" : inst.opcode == ir::Opcode::Sub ? "sub"
                : inst.opcode == ir::Opcode::Mul ? "mul" : inst.opcode == ir::Opcode::Div ? "sdiv" : "srem";
            out << "  " << regName(inst.dst) << " = " << op << " i64 " << regName(inst.src1) << ", " << regName(inst.src2) << "\n";
            regType[inst.dst] = 'i';
            break;
        }
        case ir::Opcode::Print: {
            auto type = regType.find(inst.src1);
            if (type != regType.end() && type->second == 's') {
                out << "  %print = call i32 (ptr, ...) @printf(ptr @.fmt.s, ptr " << regName(inst.src1) << ")\n";
            } else {
                out << "  %print = call i32 (ptr, ...) @printf(ptr @.fmt.i, i64 " << regName(inst.src1) << ")\n";
            }
            break;
        }
        case ir::Opcode::Return:
            out << "  ret i32 0\n";
            break;
        default:
            out << "  ; unsupported in LLVM subset emitter: " << inst.name << "\n";
            if (inst.dst >= 0) {
                out << "  " << regName(inst.dst) << " = add i64 0, 0\n";
                regType[inst.dst] = 'i';
            }
            break;
        }
    }
    out << "  ret i32 0\n}\n";
    return out.str();
}

}
