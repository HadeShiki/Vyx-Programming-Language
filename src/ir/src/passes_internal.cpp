#include "vyx/ir/passes_internal.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace vyx::ir {
namespace {

constexpr generated::IrOpcodeMeta kUnknownMeta{};

}  // namespace

const generated::IrOpcodeMeta& metaOf(Opcode op) {
    const auto index = static_cast<std::size_t>(op);
    return index < generated::kIrOpcodeMetaCount ? generated::kIrOpcodeMeta[index]
                                                 : kUnknownMeta;
}

bool writesDst(Opcode op) { return metaOf(op).writesDst; }

int maxRegisterIndex(const Function& fn) {
    int maxIndex = 0;
    for (const Inst& inst : fn.code) {
        maxIndex = std::max({maxIndex, inst.dst, inst.src1, inst.src2});
        for (const int arg : inst.args) {
            if (arg > maxIndex) maxIndex = arg;
        }
    }
    return maxIndex + 1;
}

bool truthiness(const Constant& value) {
    if (std::holds_alternative<bool>(value)) return std::get<bool>(value);
    if (std::holds_alternative<std::monostate>(value)) return false;
    if (std::holds_alternative<std::int64_t>(value)) return std::get<std::int64_t>(value) != 0;
    if (std::holds_alternative<double>(value)) return std::get<double>(value) != 0.0;
    if (std::holds_alternative<ArrayValue>(value)) return true;
    if (std::holds_alternative<DictValue>(value)) return true;
    return !std::get<std::string>(value).empty();
}

}  // namespace vyx::ir