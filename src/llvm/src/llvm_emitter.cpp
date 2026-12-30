#include "vyx/llvm/llvm_emitter.hpp"
#include "os.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vyx {
namespace {


enum class Ty : std::uint8_t { Unknown, Int, Double, Bool, Str, Arr, Dict, Closure, Void };

bool isPointer(Ty type) { return type == Ty::Str || type == Ty::Arr || type == Ty::Dict || type == Ty::Closure; }

Ty tyFromTypeName(const std::string& name) {
    if (name == "bool") return Ty::Bool;
    if (name == "string" || name == "str") return Ty::Str;
    if (name == "dict") return Ty::Dict;
    if (name == "f32" || name == "f64" || name == "float" || name == "double") return Ty::Double;
    if (name == "i8" || name == "i16" || name == "i32" || name == "i64" || name == "u8" ||
        name == "u16" || name == "u32" || name == "u64" || name == "int" || name == "isize" ||
        name == "usize")
        return Ty::Int;
    if (!name.empty() && name != "array" && name != "auto") return Ty::Arr;
    return Ty::Unknown;
}

/* Convert sema TypeKind to LLVM Ty. */
Ty tyFromTypeKind(int kind) {
    switch (kind) {
        case 2: return Ty::Bool;   /* Bool */
        case 3: return Ty::Int;    /* Int */
        case 4: return Ty::Double; /* Float */
        case 5: return Ty::Str;    /* String */
        case 7: return Ty::Closure;/* Function */
        case 9: return Ty::Arr;    /* Array */
        case 11: return Ty::Dict;  /* Dict */
        default: return Ty::Int;   /* Unknown, Nil, Void, Struct, Enum → Int */
    }
}

Ty normalize(Ty type) { return type == Ty::Unknown ? Ty::Int : type; }

const char* llvmType(Ty type) {
    switch (normalize(type)) {
    case Ty::Double: return "double";
    case Ty::Bool: return "i1";
    case Ty::Str:
    case Ty::Arr:
    case Ty::Dict:
    case Ty::Closure: return "ptr";
    case Ty::Void: return "void";
    default: return "i64";
    }
}

Ty joinTypes(Ty a, Ty b) {
    if (a == Ty::Unknown) return b;
    if (b == Ty::Unknown) return a;
    if (a == b) return a;
    if ((a == Ty::Int || a == Ty::Bool) && (b == Ty::Int || b == Ty::Bool)) return Ty::Int;
    if (a == Ty::Double || b == Ty::Double) return Ty::Double;
    if (isPointer(a)) return a;
    if (isPointer(b)) return b;
    return Ty::Int;
}

Ty constantType(const ir::Constant& value) {
    if (std::holds_alternative<bool>(value)) return Ty::Bool;
    if (std::holds_alternative<std::int64_t>(value)) return Ty::Int;
    if (std::holds_alternative<double>(value)) return Ty::Double;
    if (std::holds_alternative<std::string>(value)) return Ty::Str;
    if (std::holds_alternative<ir::ClosureValue>(value)) return Ty::Closure;
    if (std::holds_alternative<ir::ArrayValue>(value)) return Ty::Arr;
    return Ty::Unknown; /* monostate: nil, adopts whatever the reader wants */
}

enum class CType : std::uint8_t { Int32, Int64, Double, Ptr, Void };

struct NativeSig {
    const char* fn;
    std::vector<CType> params;
    CType result;
    Ty resultTy;
};

const NativeSig* nativeSignature(const std::string& name) {
    static const std::unordered_map<std::string, NativeSig> table = [] {
        std::unordered_map<std::string, NativeSig> m;
        auto add = [&m](const char* n, const char* fn, std::vector<CType> params, CType result,
                        Ty resultTy) { m.emplace(n, NativeSig{fn, std::move(params), result, resultTy}); };
        add("math_sqrt", "vyxrt_math_sqrt", {CType::Double}, CType::Double, Ty::Double);
        add("math_sin", "vyxrt_math_sin", {CType::Double}, CType::Double, Ty::Double);
        add("math_cos", "vyxrt_math_cos", {CType::Double}, CType::Double, Ty::Double);
        add("math_pow", "vyxrt_math_pow", {CType::Double, CType::Double}, CType::Double, Ty::Double);
        add("math_floor", "vyxrt_math_floor", {CType::Double}, CType::Double, Ty::Double);
        add("math_ceil", "vyxrt_math_ceil", {CType::Double}, CType::Double, Ty::Double);
        add("math_abs", "vyxrt_math_abs", {CType::Double}, CType::Double, Ty::Double);
        add("time_now", "vyxrt_time_now", {}, CType::Double, Ty::Double);
        add("time_sleep_ms", "vyxrt_time_sleep_ms", {CType::Int32}, CType::Void, Ty::Void);
        add("random_seed", "vyxrt_random_seed", {CType::Int64}, CType::Void, Ty::Void);
        add("random_int", "vyxrt_random_int", {CType::Int64, CType::Int64}, CType::Int64, Ty::Int);
        add("random_double", "vyxrt_random_double", {}, CType::Double, Ty::Double);
        add("fs_exists", "vyxrt_fs_exists", {CType::Ptr}, CType::Int32, Ty::Int);
        add("fs_list_dir", "vyxrt_fs_list_dir", {CType::Ptr}, CType::Ptr, Ty::Str);
        add("gc_unlock", "vyx_gc_unlock_default", {}, CType::Int32, Ty::Int);
        add("gc_lock", "vyx_gc_lock_default", {}, CType::Int32, Ty::Int);
        add("gc_is_unlocked", "vyx_gc_is_unlocked_default", {}, CType::Int32, Ty::Int);
        add("gc_collect", "vyx_gc_collect_default", {}, CType::Void, Ty::Void);
        add("gc_collect_force", "vyx_gc_collect_force_default", {}, CType::Void, Ty::Void);
        add("gc_verify", "vyx_gc_verify_default", {}, CType::Int32, Ty::Int);
        add("gc_alloc_raw", "vyx_gc_alloc_raw_default", {CType::Int64}, CType::Ptr, Ty::Str);
        add("gc_free_raw", "vyx_gc_free_raw_default", {CType::Ptr}, CType::Void, Ty::Void);
        return m;
    }();
    auto it = table.find(name);
    return it == table.end() ? nullptr : &it->second;
}

std::string nativeNameOf(const ir::Function& fn, const ir::Inst& inst) {
    if (inst.src1 >= 0 && inst.src1 < static_cast<int>(fn.constants.size()) &&
        std::holds_alternative<std::string>(fn.constants[inst.src1])) {
        return std::get<std::string>(fn.constants[inst.src1]);
    }
    return inst.name;
}

const char* llvmCType(CType type) {
    switch (type) {
    case CType::Int32: return "i32";
    case CType::Int64: return "i64";
    case CType::Double: return "double";
    case CType::Ptr: return "ptr";
    case CType::Void: return "void";
    }
    return "i64";
}

Ty ctypeToTy(CType type) {
    switch (type) {
    case CType::Int32:
    case CType::Int64: return Ty::Int;
    case CType::Double: return Ty::Double;
    case CType::Ptr: return Ty::Str;
    case CType::Void: return Ty::Void;
    }
    return Ty::Int;
}

int registerCount(const ir::Function& fn) {
    int maxIndex = 0;
    for (const ir::Inst& inst : fn.code) {
        maxIndex = std::max({maxIndex, inst.dst, inst.src1, inst.src2});
        for (const int arg : inst.args) maxIndex = std::max(maxIndex, arg);
    }
    return maxIndex + 1;
}

int slotCount(const ir::Function& fn) {
    int maxIndex = std::max(0, fn.localCount - 1);
    for (const ir::Inst& inst : fn.code) {
        if (inst.opcode == ir::Opcode::Load) maxIndex = std::max(maxIndex, inst.src1);
        if (inst.opcode == ir::Opcode::Store) maxIndex = std::max(maxIndex, inst.src2);
    }
    return maxIndex + 1;
}

struct FunctionTypes {
    std::vector<Ty> params;
    std::vector<Ty> slots;
    std::vector<Ty> regs;
    Ty result = Ty::Unknown;
};

struct ModuleTypes {
    std::vector<FunctionTypes> functions;
};

/* Infer operand/destination types by fixed-point iteration. Call sites feed
   parameter types and callee return types feed call results, so mutually
   recursive functions converge in a handful of rounds. */
ModuleTypes inferTypes(const ir::Module& module) {
    ModuleTypes types;
    types.functions.resize(module.functions.size());

    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        const ir::Function& fn = module.functions[i];
        FunctionTypes& entry = types.functions[i];
        entry.params.assign(static_cast<std::size_t>(std::max(0, fn.paramCount)), Ty::Unknown);
        entry.slots.assign(static_cast<std::size_t>(slotCount(fn)), Ty::Unknown);
        entry.regs.assign(static_cast<std::size_t>(registerCount(fn)), Ty::Unknown);
    }

    auto regType = [](const FunctionTypes& entry, int index) {
        if (index < 0 || index >= static_cast<int>(entry.regs.size())) return Ty::Unknown;
        return entry.regs[static_cast<std::size_t>(index)];
    };

    constexpr int kMaxRounds = 8;
    for (int round = 0; round < kMaxRounds; ++round) {
        bool changed = false;

        for (std::size_t fi = 0; fi < module.functions.size(); ++fi) {
            const ir::Function& fn = module.functions[fi];
            FunctionTypes& entry = types.functions[fi];

            /* Slots: parameters plus every stored value. */
            std::vector<Ty> slots(entry.slots.size(), Ty::Unknown);
            for (std::size_t p = 0; p < entry.params.size() && p < slots.size(); ++p) {
                slots[p] = entry.params[p];
            }
            for (const ir::Inst& inst : fn.code) {
                if (inst.opcode != ir::Opcode::Store) continue;
                if (inst.src2 < 0 || inst.src2 >= static_cast<int>(slots.size())) continue;
                slots[static_cast<std::size_t>(inst.src2)] =
                    joinTypes(slots[static_cast<std::size_t>(inst.src2)], regType(entry, inst.src1));
            }
            if (slots != entry.slots) {
                entry.slots = std::move(slots);
                changed = true;
            }

            /* Registers: one forward pass; repeated rounds settle cycles. */
            for (const ir::Inst& inst : fn.code) {
                Ty inferred = Ty::Unknown;
                switch (inst.opcode) {
                case ir::Opcode::Constant:
                    inferred = constantType(inst.constant);
                    break;
                case ir::Opcode::Load:
                    if (inst.src1 >= 0 && inst.src1 < static_cast<int>(entry.slots.size())) {
                        inferred = entry.slots[static_cast<std::size_t>(inst.src1)];
                    }
                    break;
        case ir::Opcode::Move:
                    if (inst.src1 >= 0 && inst.src1 < static_cast<int>(entry.regs.size())) {
                        inferred = entry.regs[static_cast<std::size_t>(inst.src1)];
                    }
                    break;
                case ir::Opcode::Add:
                case ir::Opcode::Sub:
                case ir::Opcode::Mul:
                case ir::Opcode::Div:
                case ir::Opcode::Mod:
                    inferred = joinTypes(regType(entry, inst.src1), regType(entry, inst.src2));
                    break;
                case ir::Opcode::Negate:
                    inferred = regType(entry, inst.src1);
                    break;
                case ir::Opcode::Not:
                case ir::Opcode::Equal:
                case ir::Opcode::NotEqual:
                case ir::Opcode::Less:
                case ir::Opcode::Greater:
                case ir::Opcode::LessEqual:
                case ir::Opcode::GreaterEqual:
                case ir::Opcode::And:
                case ir::Opcode::Or:
                    inferred = Ty::Bool;
                    break;
                case ir::Opcode::NewArray:
                case ir::Opcode::NewStruct:
                    inferred = Ty::Arr;
                    break;
                case ir::Opcode::ArrayGet:
                case ir::Opcode::GetField:
                    inferred = inst.elemType.empty() ? Ty::Unknown
                                                     : tyFromTypeName(inst.elemType);
                    break;
                case ir::Opcode::ArrayLen:
                    inferred = Ty::Int;
                    break;
                case ir::Opcode::ArraySlice:
                    inferred = Ty::Arr;
                    break;
                case ir::Opcode::DictNew:
                    inferred = Ty::Dict;
                    break;
                case ir::Opcode::DictSet:
                    break;
                case ir::Opcode::DictKeys:
                    inferred = Ty::Arr;
                    break;
                case ir::Opcode::DictGet:
                    inferred = inst.elemType.empty() ? Ty::Unknown
                                                     : tyFromTypeName(inst.elemType);
                    break;
                case ir::Opcode::DictHas:
                    inferred = Ty::Bool;
                    break;
                case ir::Opcode::DictLen:
                    inferred = Ty::Int;
                    break;
                case ir::Opcode::ReadLine:
                    inferred = Ty::Str;
                    break;
                case ir::Opcode::ReadInt:
                    inferred = Ty::Int;
                    break;
                case ir::Opcode::ReadDouble:
                    inferred = Ty::Double;
                    break;
                case ir::Opcode::StrLen:
                case ir::Opcode::StrIndexOf:
                    inferred = Ty::Int;
                    break;
                case ir::Opcode::ReadFile:
                    inferred = Ty::Str;
                    break;
                case ir::Opcode::WriteFile:
                    inferred = Ty::Bool;
                    break;
                case ir::Opcode::LoadError:
                    inferred = Ty::Str;
                    break;
                case ir::Opcode::StrCharAt:
                case ir::Opcode::StrSubstr:
                    inferred = Ty::Str;
                    break;
                case ir::Opcode::StrContains:
                    inferred = Ty::Bool;
                    break;
                case ir::Opcode::StrSplit:
                    inferred = Ty::Arr;
                    break;
                case ir::Opcode::Call:
                    if (inst.imm >= 0 && inst.imm < static_cast<int>(types.functions.size())) {
                        inferred = types.functions[static_cast<std::size_t>(inst.imm)].result;
                    }
                    break;
                case ir::Opcode::CallNative: {
                    const NativeSig* sig = nativeSignature(nativeNameOf(fn, inst));
                    inferred = sig ? sig->resultTy : Ty::Unknown;
                    break;
                }
                case ir::Opcode::Spawn:
                    inferred = Ty::Int;
                    break;
                case ir::Opcode::ChanNew:
                    /* Channels are opaque pointers. */
                    inferred = Ty::Str;
                    break;
                default:
                    break;
                }

                if (inst.dst < 0 || inst.dst >= static_cast<int>(entry.regs.size())) continue;
                if (inferred == Ty::Void) continue;
                const Ty merged = joinTypes(entry.regs[static_cast<std::size_t>(inst.dst)], inferred);
                if (merged != entry.regs[static_cast<std::size_t>(inst.dst)]) {
                    entry.regs[static_cast<std::size_t>(inst.dst)] = merged;
                    changed = true;
                }
            }

            /* Return type. */
            Ty result = entry.result;
            for (const ir::Inst& inst : fn.code) {
                if (inst.opcode != ir::Opcode::Return) continue;
                result = joinTypes(result, regType(entry, inst.src1));
            }
            if (result != entry.result) {
                entry.result = result;
                changed = true;
            }
        }

        /* Call arguments refine callee parameter types. */
        for (std::size_t fi = 0; fi < module.functions.size(); ++fi) {
            const ir::Function& fn = module.functions[fi];
            const FunctionTypes& caller = types.functions[fi];
            for (const ir::Inst& inst : fn.code) {
                if (inst.opcode != ir::Opcode::Call) continue;
                if (inst.imm < 0 || inst.imm >= static_cast<int>(types.functions.size())) continue;
                FunctionTypes& callee = types.functions[static_cast<std::size_t>(inst.imm)];
                for (std::size_t a = 0; a < inst.args.size() && a < callee.params.size(); ++a) {
                    const Ty argument = regType(caller, inst.args[a]);
                    if (argument == Ty::Unknown) continue;
                    const Ty merged = joinTypes(callee.params[a], argument);
                    if (merged != callee.params[a]) {
                        callee.params[a] = merged;
                        changed = true;
                    }
                }
            }
        }

        if (!changed) break;
    }

    return types;
}

std::string escapeLlvmString(const std::string& text) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() + 8);
    for (const char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == '\n') out += "\\0A";
        else if (c == '\t') out += "\\09";
        else if (c == '"') out += "\\22";
        else if (c == '\\') out += "\\5C";
        else if (c < 0x20 || c > 0x7e) {
            out += '\\';
            out += kHex[(c >> 4) & 0xf];
            out += kHex[c & 0xf];
        } else {
            out += ch;
        }
    }
    return out;
}

std::string formatDouble(double value) {
    /* LLVM IR spells floating point constants as the raw IEEE-754 bit
       pattern: 0x followed by 16 hex digits for double. */
    std::uint64_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "double must be 64-bit");
    std::memcpy(&bits, &value, sizeof(bits));

    std::ostringstream out;
    out << "0x" << std::hex << std::uppercase << std::setfill('0') << std::setw(16) << bits;
    return out.str();
}

double nilDoubleValue() {
    std::uint64_t bits = VYX_NIL_DOUBLE_BITS;
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

class FunctionEmitter {
public:
    FunctionEmitter(const ir::Module& module, const ModuleTypes& types, std::size_t index,
                    const std::unordered_map<std::string, int>& stringIds, std::ostringstream& out)
        : module_(module), types_(types), index_(index), stringIds_(stringIds), out_(out) {}

    void emit() {
        const ir::Function& fn = module_.functions[index_];
        const FunctionTypes& fnTypes = types_.functions[index_];
        const Ty resultType = normalize(fnTypes.result);

        const bool isMain = fn.name == "main";
        const bool hasUpvalues = !fn.upvalues.empty();

        out_ << "define " << llvmType(resultType) << " @" << fn.name << '(';
        if (!isMain) {
            out_ << "ptr %upvalues";
        }
        for (std::size_t i = 0; i < fnTypes.params.size(); ++i) {
            if (!isMain || i) out_ << ", ";
            out_ << llvmType(fnTypes.params[i]) << " %arg" << i;
        }
        out_ << ") uwtable {\nentry:\n";

        if (!isMain) {
            currentUpvalues_ = "%upvalues";
        }

        const int slots = slotCount(fn);
        for (int s = 0; s < slots; ++s) out_ << "  %s" << s << " = alloca i64, align 8\n";
        for (int s = 0; s < slots; ++s) {
            out_ << "  store i64 " << nilCellFor(slotType(s)) << ", ptr %s" << s
                 << ", align 8\n";
        }

        /* Copy incoming arguments into their slots as raw i64 cells. */
        for (std::size_t p = 0; p < fnTypes.params.size() && static_cast<int>(p) < slots; ++p) {
            const std::string cell = box("%arg" + std::to_string(p), fnTypes.params[p]);
            out_ << "  store i64 " << cell << ", ptr %s" << p << ", align 8\n";
        }

        {
            std::unordered_map<int, int> defCounts;
            for (const ir::Inst& inst : fn.code) {
                if (inst.dst < 0) continue;
                if (inst.opcode == ir::Opcode::ArraySet ||
                    inst.opcode == ir::Opcode::SetField ||
                    inst.opcode == ir::Opcode::DictSet)
                    continue;
                ++defCounts[inst.dst];
            }
            for (const auto& [regIndex, defs] : defCounts) {
                if (defs > 1) {
                    multiDefRegs_.insert(regIndex);
                    out_ << "  %r" << regIndex << ".slot = alloca i64, align 8\n";
                    out_ << "  store i64 " << nilCellFor(typeOf(regIndex)) << ", ptr %r"
                         << regIndex << ".slot, align 8\n";
                }
            }
        }

        const std::size_t count = fn.code.size();
        if (count == 0) {
            out_ << "  " << returnValue(resultType, nullptr) << "\n}\n\n";
            return;
        }

        /* Basic-block leaders, plus a synthetic end block for branches that
           target one past the last instruction. */
        std::vector<char> leader(count, 0);
        leader[0] = 1;
        bool endIsLeader = false;
        for (std::size_t i = 0; i < count; ++i) {
            const ir::Inst& inst = fn.code[i];
            const bool branches = inst.opcode == ir::Opcode::Jump ||
                                  inst.opcode == ir::Opcode::JumpIfFalse ||
                                  inst.opcode == ir::Opcode::JumpIfTrue ||
                                  inst.opcode == ir::Opcode::PushHandler;
            if (branches) {
                const int target = inst.imm;
                if (target >= 0 && target < static_cast<int>(count)) {
                    leader[static_cast<std::size_t>(target)] = 1;
                } else if (target == static_cast<int>(count)) {
                    endIsLeader = true;
                }
                if (i + 1 < count) leader[i + 1] = 1;
            } else if (inst.opcode == ir::Opcode::Return && i + 1 < count) {
                leader[i + 1] = 1;
            }
        }

        bool terminated = false;
        for (std::size_t i = 0; i < count; ++i) {
            if (leader[i] && i > 0) {
                if (!terminated) out_ << "  br label %" << blockLabel(i) << "\n";
                out_ << blockLabel(i) << ":\n";
                terminated = false;
            }
            if (terminated) continue; /* unreachable until the next leader */
            emitInstruction(fn.code[i], i, terminated);
        }

        if (endIsLeader) {
            if (!terminated) out_ << "  br label %" << blockLabel(count) << "\n";
            out_ << blockLabel(count) << ":\n";
            out_ << "  " << returnValue(resultType, nullptr) << "\n";
        } else if (!terminated) {
            out_ << "  " << returnValue(resultType, nullptr) << "\n";
        }
        out_ << "}\n\n";
    }

private:
    const ir::Module& module_;
    const ModuleTypes& types_;
    std::size_t index_;
    const std::unordered_map<std::string, int>& stringIds_;
    std::ostringstream& out_;
    int temp_ = 0;
    std::unordered_set<int> multiDefRegs_;
    std::vector<std::string> handlerStack_;
    std::string lastPoppedHandler_;
    std::string currentClosure_;  /* closure register for GetUpvalue/SetUpvalue */
    std::string currentUpvalues_; /* upvalues array ptr register */

    static std::string blockLabel(std::size_t index) {
        return index == 0 ? "entry" : "L" + std::to_string(index);
    }
    std::string reg(int index) {
        if (multiDefRegs_.count(index)) {
            const std::string cell = fresh();
            out_ << "  " << cell << " = load i64, ptr %r" << index << ".slot, align 8\n";
            return unboxInto(fresh(), cell, typeOf(index));
        }
        return "%r" + std::to_string(index);
    }
    static std::string slot(int index) { return "%s" + std::to_string(index); }

    Ty typeOf(int regIndex) const {
        const FunctionTypes& fnTypes = types_.functions[index_];
        if (regIndex < 0 || regIndex >= static_cast<int>(fnTypes.regs.size())) return Ty::Int;
        return normalize(fnTypes.regs[static_cast<std::size_t>(regIndex)]);
    }

    Ty slotType(int index) const {
        const FunctionTypes& fnTypes = types_.functions[index_];
        if (index < 0 || index >= static_cast<int>(fnTypes.slots.size())) return Ty::Int;
        return normalize(fnTypes.slots[static_cast<std::size_t>(index)]);
    }

    static std::string nilIntLit() {
        return std::to_string(static_cast<long long>(VYX_NIL_INT));
    }

    static std::string nilDoubleBitsLit() {
        return std::to_string(static_cast<long long>(VYX_NIL_DOUBLE_BITS));
    }

    static std::string nilDoubleLit() {
        return formatDouble(nilDoubleValue());
    }

    std::string nilCellFor(Ty type) const {
        switch (normalize(type)) {
        case Ty::Bool: return "0";
        case Ty::Double: return nilDoubleBitsLit();
        case Ty::Str:
        case Ty::Arr:
        case Ty::Dict:
        case Ty::Closure: return "0";
        default: return nilIntLit();
        }
    }

    std::string fresh() { return "%t" + std::to_string(temp_++); }

    std::string freshFrameAddress() {
        const std::string addr = fresh();
        out_ << "  " << addr << " = call ptr @llvm.frameaddress.p0(i32 0)\n";
        return addr;
    }

    /* Emit a copy of `src` into `dst`. */
    std::string copyInto(const std::string& dst, const std::string& src, Ty type) {
        switch (normalize(type)) {
        case Ty::Bool:
            out_ << "  " << dst << " = and i1 " << src << ", true\n";
            break;
        case Ty::Double:
            out_ << "  " << dst << " = fadd double " << src << ", 0.000000e+00\n";
            break;
        case Ty::Str:
        case Ty::Arr:
        case Ty::Dict:
            out_ << "  " << dst << " = getelementptr inbounds i8, ptr " << src << ", i64 0\n";
            break;
        default:
            out_ << "  " << dst << " = add i64 " << src << ", 0\n";
            break;
        }
        return dst;
    }

    /* Box a register value from the enclosing scope into a pointer suitable
       for storing in an upvalue cell. Handles both local-register captures
       (isLocal) and parent-upvalue captures (!isLocal). */
    std::string boxRegForUpvalue(const ir::Upvalue& uv) {
        std::string src;
        if (uv.isLocal) {
            const std::string cell = fresh();
            out_ << "  " << cell << " = load i64, ptr %s" << uv.regOrSlot << ", align 8\n";
            src = fresh();
            out_ << "  " << src << " = add i64 " << cell << ", 0\n";
        } else {
            const std::string cell = fresh();
            out_ << "  " << cell << " = call ptr @vyxrt_closure_upvalue(ptr "
                 << currentUpvalues_ << ", i64 " << uv.regOrSlot << ")\n";
            src = fresh();
            out_ << "  " << src << " = call ptr @vyxrt_upvalue_get(ptr " << cell << ")\n";
        }
        const Ty type = tyFromTypeKind(uv.typeKind);
        if (isPointer(type)) return src;
        const std::string boxed = fresh();
        out_ << "  " << boxed << " = inttoptr i64 " << src << " to ptr\n";
        return boxed;
    }

    /* Emit a conversion of `src` (typed `from`) into `dst`. */
    std::string convertInto(const std::string& dst, const std::string& src, Ty from, Ty to) {
        from = normalize(from);
        to = normalize(to);
        if (from == to) return copyInto(dst, src, to);

        /* Booleans live as i1; widen or narrow through i64 for anything else.
           Both branches recurse with i64 endpoints, so this terminates. */
        if (from == Ty::Bool) {
            if (to == Ty::Int) {
                out_ << "  " << dst << " = zext i1 " << src << " to i64\n";
                return dst;
            }
            const std::string cell = fresh();
            out_ << "  " << cell << " = zext i1 " << src << " to i64\n";
            return convertInto(dst, cell, Ty::Int, to);
        }
        if (to == Ty::Bool) {
            const std::string cell =
                from == Ty::Int ? src : convertInto(fresh(), src, from, Ty::Int);
            out_ << "  " << dst << " = trunc i64 " << cell << " to i1\n";
            return dst;
        }

        if (from == Ty::Int && to == Ty::Double) {
            const std::string isnil = fresh();
            out_ << "  " << isnil << " = icmp eq i64 " << src << ", " << nilIntLit() << "\n";
            const std::string converted = fresh();
            out_ << "  " << converted << " = sitofp i64 " << src << " to double\n";
            out_ << "  " << dst << " = select i1 " << isnil << ", double " << nilDoubleLit()
                 << ", double " << converted << "\n";
            return dst;
        }
        if (from == Ty::Double && to == Ty::Int) {
            const std::string bits = fresh();
            out_ << "  " << bits << " = bitcast double " << src << " to i64\n";
            const std::string isnil = fresh();
            out_ << "  " << isnil << " = icmp eq i64 " << bits << ", " << nilDoubleBitsLit() << "\n";
            const std::string converted = fresh();
            out_ << "  " << converted << " = fptosi double " << src << " to i64\n";
            out_ << "  " << dst << " = select i1 " << isnil << ", i64 " << nilIntLit()
                 << ", i64 " << converted << "\n";
            return dst;
        }
        if (isPointer(from) && to == Ty::Int) {
            const std::string isnil = fresh();
            out_ << "  " << isnil << " = icmp eq ptr " << src << ", null\n";
            const std::string bits = fresh();
            out_ << "  " << bits << " = ptrtoint ptr " << src << " to i64\n";
            out_ << "  " << dst << " = select i1 " << isnil << ", i64 " << nilIntLit()
                 << ", i64 " << bits << "\n";
            return dst;
        }
        if (from == Ty::Int && isPointer(to)) {
            const std::string isnil = fresh();
            out_ << "  " << isnil << " = icmp eq i64 " << src << ", " << nilIntLit() << "\n";
            const std::string converted = fresh();
            out_ << "  " << converted << " = inttoptr i64 " << src << " to ptr\n";
            out_ << "  " << dst << " = select i1 " << isnil << ", ptr null, ptr "
                 << converted << "\n";
            return dst;
        }
        if (isPointer(from) && to == Ty::Double) {
            const std::string isnil = fresh();
            out_ << "  " << isnil << " = icmp eq ptr " << src << ", null\n";
            const std::string bits = fresh();
            out_ << "  " << bits << " = ptrtoint ptr " << src << " to i64\n";
            const std::string converted = fresh();
            out_ << "  " << converted << " = bitcast i64 " << bits << " to double\n";
            out_ << "  " << dst << " = select i1 " << isnil << ", double " << nilDoubleLit()
                 << ", double " << converted << "\n";
            return dst;
        }
        if (from == Ty::Double && isPointer(to)) {
            const std::string bits = fresh();
            out_ << "  " << bits << " = bitcast double " << src << " to i64\n";
            const std::string isnil = fresh();
            out_ << "  " << isnil << " = icmp eq i64 " << bits << ", " << nilDoubleBitsLit() << "\n";
            const std::string converted = fresh();
            out_ << "  " << converted << " = inttoptr i64 " << bits << " to ptr\n";
            out_ << "  " << dst << " = select i1 " << isnil << ", ptr null, ptr "
                 << converted << "\n";
            return dst;
        }
        return copyInto(dst, src, to);
    }

    std::string convertArgToC(const std::string& value, Ty from, CType to) {
        from = normalize(from);
        if (to == CType::Double) {
            if (from == Ty::Double) return value;
            const std::string d = fresh();
            out_ << "  " << d << " = sitofp i64 " << value << " to double\n";
            return d;
        }
        if (to == CType::Int64) {
            if (from == Ty::Int) return value;
            const std::string i = fresh();
            out_ << "  " << i << " = fptosi double " << value << " to i64\n";
            return i;
        }
        if (to == CType::Int32) {
            if (from == Ty::Int) {
                const std::string s = fresh();
                out_ << "  " << s << " = trunc i64 " << value << " to i32\n";
                return s;
            }
            const std::string i = fresh();
            out_ << "  " << i << " = fptosi double " << value << " to i64\n";
            const std::string s = fresh();
            out_ << "  " << s << " = trunc i64 " << i << " to i32\n";
            return s;
        }
        if (from == Ty::Str) return value;
        const std::string p = fresh();
        out_ << "  " << p << " = inttoptr i64 " << value << " to ptr\n";
        return p;
    }

    void emitCallNative(const ir::Inst& inst, const std::string& dst, Ty dstType) {
        const ir::Function& fn = module_.functions[index_];
        const std::string name = nativeNameOf(fn, inst);
        const NativeSig* sig = nativeSignature(name);
        if (sig == nullptr) {
            out_ << "  ; unsupported native: " << name << "\n";
            emitConstantInto(dst, dstType, ir::Constant{std::monostate{}});
            return;
        }

        std::string call = std::string("call ") + llvmCType(sig->result) + " @" + sig->fn + "(";
        for (std::size_t a = 0; a < inst.args.size(); ++a) {
            const std::string argument =
                convertArgToC(reg(inst.args[a]), typeOf(inst.args[a]), sig->params[a]);
            if (a) call += ", ";
            call += std::string(llvmCType(sig->params[a])) + " " + argument;
        }
        call += ")";

        if (sig->result == CType::Void) {
            out_ << "  " << call << "\n";
            emitConstantInto(dst, dstType, ir::Constant{std::monostate{}});
            return;
        }

        const std::string raw = fresh();
        out_ << "  " << raw << " = " << call << "\n";
        if (sig->result == CType::Int32) {
            out_ << "  " << dst << " = zext i32 " << raw << " to i64\n";
        } else {
            convertInto(dst, raw, ctypeToTy(sig->result), dstType);
        }
    }

    /* Slot traffic: box a value into an i64 cell (returns the cell name). */
    std::string box(const std::string& value, Ty type) {
        switch (normalize(type)) {
        case Ty::Bool: {
            const std::string cell = fresh();
            out_ << "  " << cell << " = zext i1 " << value << " to i64\n";
            return cell;
        }
        case Ty::Double: {
            const std::string cell = fresh();
            out_ << "  " << cell << " = bitcast double " << value << " to i64\n";
            return cell;
        }
        case Ty::Str:
        case Ty::Arr:
        case Ty::Dict:
        case Ty::Closure: {
            const std::string cell = fresh();
            out_ << "  " << cell << " = ptrtoint ptr " << value << " to i64\n";
            return cell;
        }
        default:
            return value;
        }
    }

    /* Slot traffic: unbox a cell into `dst` with the given static type. */
    std::string unboxInto(const std::string& dst, const std::string& cell, Ty type) {
        switch (normalize(type)) {
        case Ty::Bool:
            out_ << "  " << dst << " = trunc i64 " << cell << " to i1\n";
            return dst;
        case Ty::Double:
            out_ << "  " << dst << " = bitcast i64 " << cell << " to double\n";
            return dst;
        case Ty::Str:
        case Ty::Arr:
        case Ty::Dict:
        case Ty::Closure:
            out_ << "  " << dst << " = inttoptr i64 " << cell << " to ptr\n";
            return dst;
        default:
            out_ << "  " << dst << " = add i64 " << cell << ", 0\n";
            return dst;
        }
    }

    /* Materialise a constant directly into `dst`. */
    void emitConstantInto(const std::string& dst, Ty dstType, const ir::Constant& value) {
        dstType = normalize(dstType);

        if (std::holds_alternative<std::string>(value)) {
            const std::string& text = std::get<std::string>(value);
            const std::string target = isPointer(dstType) ? dst : fresh();
            out_ << "  " << target << " = getelementptr inbounds [" << (text.size() + 1)
                 << " x i8], ptr @.str." << stringId(text) << ", i64 0, i64 0\n";
            if (target != dst) convertInto(dst, target, Ty::Str, dstType);
            return;
        }

        if (std::holds_alternative<std::monostate>(value)) {
            if (dstType == Ty::Bool) {
                out_ << "  " << dst << " = and i1 false, true\n";
            } else if (dstType == Ty::Double) {
                out_ << "  " << dst << " = fadd double " << nilDoubleLit()
                     << ", 0.000000e+00\n";
            } else if (isPointer(dstType)) {
                out_ << "  " << dst << " = inttoptr i64 0 to ptr\n";
            } else {
                out_ << "  " << dst << " = add i64 " << nilIntLit() << ", 0\n";
            }
            return;
        }

        bool floating = false;
        double fp = 0.0;
        std::int64_t literal = 0;
        if (std::holds_alternative<std::int64_t>(value)) {
            literal = std::get<std::int64_t>(value);
        } else if (std::holds_alternative<bool>(value)) {
            literal = std::get<bool>(value) ? 1 : 0;
        } else if (std::holds_alternative<double>(value)) {
            floating = true;
            fp = std::get<double>(value);
        }

        if (dstType == Ty::Bool) {
            if (floating) {
                const std::string cell = fresh();
                out_ << "  " << cell << " = fptosi double " << formatDouble(fp) << " to i64\n";
                out_ << "  " << dst << " = trunc i64 " << cell << " to i1\n";
            } else {
                out_ << "  " << dst << " = and i1 " << (literal != 0 ? "true" : "false")
                     << ", true\n";
            }
        } else if (dstType == Ty::Double) {
            if (floating) out_ << "  " << dst << " = fadd double " << formatDouble(fp)
                               << ", 0.000000e+00\n";
            else out_ << "  " << dst << " = sitofp i64 " << literal << " to double\n";
        } else if (isPointer(dstType)) {
            if (floating) {
                const std::string bits = fresh();
                out_ << "  " << bits << " = bitcast double " << formatDouble(fp) << " to i64\n";
                out_ << "  " << dst << " = inttoptr i64 " << bits << " to ptr\n";
            } else {
                out_ << "  " << dst << " = inttoptr i64 " << literal << " to ptr\n";
            }
        } else {
            if (floating) out_ << "  " << dst << " = fptosi double " << formatDouble(fp)
                               << " to i64\n";
            else out_ << "  " << dst << " = add i64 " << literal << ", 0\n";
        }
    }

    /* Render `value` as a `ptr` to a NUL-terminated string, allocating for
       non-string scalars. */
    std::string asString(const std::string& value, Ty type) {
        switch (normalize(type)) {
        case Ty::Str:
        case Ty::Arr:
            return value;
        case Ty::Bool: {
            const std::string cell = fresh();
            out_ << "  " << cell << " = zext i1 " << value << " to i64\n";
            const std::string tmp = fresh();
            out_ << "  " << tmp << " = call ptr @vyxrt_int_to_str(i64 " << cell << ")\n";
            return tmp;
        }
        case Ty::Double: {
            const std::string tmp = fresh();
            out_ << "  " << tmp << " = call ptr @vyxrt_double_to_str(double " << value << ")\n";
            return tmp;
        }
        default: {
            const std::string tmp = fresh();
            out_ << "  " << tmp << " = call ptr @vyxrt_int_to_str(i64 " << value << ")\n";
            return tmp;
        }
        }
    }

    /* A boolean condition is already an i1; everything else needs a compare. */
    std::string i1Truthiness(const std::string& value, Ty type) {
        if (normalize(type) == Ty::Bool) return value;
        const std::string tmp = fresh();
        if (normalize(type) == Ty::Double) {
            const std::string nonzero = fresh();
            const std::string bits = fresh();
            const std::string isnil = fresh();
            const std::string notnil = fresh();
            out_ << "  " << nonzero << " = fcmp une double " << value << ", 0.000000e+00\n";
            out_ << "  " << bits << " = bitcast double " << value << " to i64\n";
            out_ << "  " << isnil << " = icmp eq i64 " << bits << ", " << nilDoubleBitsLit() << "\n";
            out_ << "  " << notnil << " = xor i1 " << isnil << ", true\n";
            out_ << "  " << tmp << " = and i1 " << nonzero << ", " << notnil << "\n";
        } else if (isPointer(type)) {
            out_ << "  " << tmp << " = icmp ne ptr " << value << ", null\n";
        } else {
            const std::string nonzero = fresh();
            const std::string isnil = fresh();
            const std::string notnil = fresh();
            out_ << "  " << nonzero << " = icmp ne i64 " << value << ", 0\n";
            out_ << "  " << isnil << " = icmp eq i64 " << value << ", " << nilIntLit() << "\n";
            out_ << "  " << notnil << " = xor i1 " << isnil << ", true\n";
            out_ << "  " << tmp << " = and i1 " << nonzero << ", " << notnil << "\n";
        }
        return tmp;
    }

    /* Widen an i1 into `dst` as an i64 0/1 cell. */
    void boolInto(const std::string& dst, const std::string& i1) {
        out_ << "  " << dst << " = zext i1 " << i1 << " to i64\n";
    }

    /* Name an i1 destination: reuse `dst` when it is boolean typed so the
       result needs no copy. */
    std::string i1Dest(const std::string& dst, Ty dstType) {
        return normalize(dstType) == Ty::Bool ? dst : fresh();
    }

    std::string returnValue(Ty type, const std::string* value) {
        type = normalize(type);
        if (!value) {
            if (type == Ty::Bool) return "ret i1 false";
            if (type == Ty::Double) return "ret double " + nilDoubleLit();
            if (isPointer(type)) return "ret ptr null";
            return "ret i64 " + nilIntLit();
        }
        if (type == Ty::Bool) return "ret i1 " + *value;
        if (type == Ty::Double) return "ret double " + *value;
        if (isPointer(type)) return "ret ptr " + *value;
        return "ret i64 " + *value;
    }

    int stringId(const std::string& text) const {
        const auto found = stringIds_.find(text);
        return found == stringIds_.end() ? 0 : found->second;
    }

    void emitInstruction(const ir::Inst& inst, std::size_t ip, bool& terminated) {
        const std::string dst =
            inst.dst >= 0
                ? (multiDefRegs_.count(inst.dst) ? fresh() : reg(inst.dst))
                : std::string();
        const Ty dstType = inst.dst >= 0 ? typeOf(inst.dst) : Ty::Int;

        switch (inst.opcode) {
        case ir::Opcode::Constant:
            emitConstantInto(dst, dstType, inst.constant);
            break;

        case ir::Opcode::Load: {
            const std::string cell = fresh();
            out_ << "  " << cell << " = load i64, ptr " << slot(inst.src1) << ", align 8\n";
            unboxInto(dst, cell, dstType);
            break;
        }

        case ir::Opcode::Store: {
            const Ty target = slotType(inst.src2);
            const std::string converted =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), target);
            const std::string cell = box(converted, target);
            out_ << "  store i64 " << cell << ", ptr " << slot(inst.src2) << ", align 8\n";
            break;
        }

        case ir::Opcode::Add:
        case ir::Opcode::Sub:
        case ir::Opcode::Mul:
        case ir::Opcode::Div:
        case ir::Opcode::Mod: {
            const Ty leftType = typeOf(inst.src1);
            const Ty rightType = typeOf(inst.src2);
            const Ty type = joinTypes(leftType, rightType);

            if (type == Ty::Str && inst.opcode == ir::Opcode::Add) {
                /* String concatenation goes through the runtime. */
                const std::string lhs = asString(reg(inst.src1), leftType);
                const std::string rhs = asString(reg(inst.src2), rightType);
                out_ << "  " << dst << " = call ptr @vyxrt_concat(ptr " << lhs << ", ptr " << rhs
                     << ")\n";
                break;
            }
            if (type == Ty::Str || type == Ty::Arr) {
                out_ << "  ; unsupported: arithmetic on " << llvmType(type) << "\n";
                emitConstantInto(dst, dstType, ir::Constant{std::monostate{}});
                break;
            }

            const std::string lhs = convertInto(fresh(), reg(inst.src1), leftType, type);
            const std::string rhs = convertInto(fresh(), reg(inst.src2), rightType, type);
            if (type == Ty::Double) {
                const char* op = inst.opcode == ir::Opcode::Add ? "fadd"
                               : inst.opcode == ir::Opcode::Sub ? "fsub"
                               : inst.opcode == ir::Opcode::Mul ? "fmul"
                               : inst.opcode == ir::Opcode::Div ? "fdiv" : "frem";
                out_ << "  " << dst << " = " << op << " double " << lhs << ", " << rhs << "\n";
            } else {
                const char* op = inst.opcode == ir::Opcode::Add ? "add"
                               : inst.opcode == ir::Opcode::Sub ? "sub"
                               : inst.opcode == ir::Opcode::Mul ? "mul"
                               : inst.opcode == ir::Opcode::Div ? "sdiv" : "srem";
                if (inst.opcode == ir::Opcode::Div || inst.opcode == ir::Opcode::Mod) {
                    const std::string idTag = fresh();
                    const std::string id = idTag.size() > 2 ? idTag.substr(2) : idTag;
                    const std::string zero = fresh();
                    out_ << "  " << zero << " = icmp eq i64 " << rhs << ", 0\n";
                    out_ << "  br i1 " << zero << ", label %divzero." << id
                         << ", label %divok." << id << "\n";
                    out_ << "divzero." << id << ":\n";
                    out_ << "  call void @vyxrt_fatal_div_zero() noreturn\n";
                    out_ << "  unreachable\n";
                    out_ << "divok." << id << ":\n";
                }
                if (inst.opcode == ir::Opcode::Div || inst.opcode == ir::Opcode::Mod) {
                    const std::string isMin = fresh();
                    const std::string isNeg1 = fresh();
                    const std::string both = fresh();
                    out_ << "  " << isMin << " = icmp eq i64 " << lhs
                         << ", -9223372036854775808\n";
                    out_ << "  " << isNeg1 << " = icmp eq i64 " << rhs << ", -1\n";
                    out_ << "  " << both << " = and i1 " << isMin << ", " << isNeg1 << "\n";
                    if (inst.opcode == ir::Opcode::Div) {
                        const std::string idTag2 = fresh();
                        const std::string oid = idTag2.size() > 2 ? idTag2.substr(2) : idTag2;
                        out_ << "  br i1 " << both << ", label %ovf." << oid
                             << ", label %ovfok." << oid << "\n";
                        out_ << "ovf." << oid << ":\n";
                        out_ << "  call void @vyxrt_fatal_overflow() noreturn\n";
                        out_ << "  unreachable\n";
                        out_ << "ovfok." << oid << ":\n";
                    } else {
                        const std::string safe = fresh();
                        out_ << "  " << safe << " = select i1 " << both
                             << ", i64 1, i64 " << rhs << "\n";
                        out_ << "  " << dst << " = srem i64 " << lhs << ", " << safe << "\n";
                        break;
                    }
                }
                out_ << "  " << dst << " = " << op << " i64 " << lhs << ", " << rhs << "\n";
            }
            break;
        }

        case ir::Opcode::Negate: {
            const Ty type = typeOf(inst.src1);
            if (type == Ty::Double) {
                out_ << "  " << dst << " = fneg double " << reg(inst.src1) << "\n";
            } else if (isPointer(type)) {
                out_ << "  ; unsupported: negate " << llvmType(type) << "\n";
                emitConstantInto(dst, dstType, ir::Constant{std::monostate{}});
            } else {
                out_ << "  " << dst << " = sub i64 0, " << reg(inst.src1) << "\n";
            }
            break;
        }

        case ir::Opcode::Not: {
            const std::string truth = i1Truthiness(reg(inst.src1), typeOf(inst.src1));
            const std::string inverted = i1Dest(dst, dstType);
            out_ << "  " << inverted << " = xor i1 " << truth << ", true\n";
            if (inverted != dst) boolInto(dst, inverted);
            break;
        }

        case ir::Opcode::Equal:
        case ir::Opcode::NotEqual:
        case ir::Opcode::Less:
        case ir::Opcode::Greater:
        case ir::Opcode::LessEqual:
        case ir::Opcode::GreaterEqual: {
            const Ty leftType = typeOf(inst.src1);
            const Ty rightType = typeOf(inst.src2);
            const Ty type = joinTypes(leftType, rightType);
            const std::string lhs = convertInto(fresh(), reg(inst.src1), leftType, type);
            const std::string rhs = convertInto(fresh(), reg(inst.src2), rightType, type);
            const std::string truth = i1Dest(dst, dstType);

            if (type == Ty::Double) {
                if (inst.opcode == ir::Opcode::Equal || inst.opcode == ir::Opcode::NotEqual) {
                    const std::string lhsBits = fresh();
                    const std::string rhsBits = fresh();
                    const std::string lhsNil = fresh();
                    const std::string rhsNil = fresh();
                    const std::string bothNil = fresh();
                    const std::string anyNil = fresh();
                    const std::string orderedEq = fresh();
                    const std::string eq = fresh();
                    out_ << "  " << lhsBits << " = bitcast double " << lhs << " to i64\n";
                    out_ << "  " << rhsBits << " = bitcast double " << rhs << " to i64\n";
                    out_ << "  " << lhsNil << " = icmp eq i64 " << lhsBits << ", "
                         << nilDoubleBitsLit() << "\n";
                    out_ << "  " << rhsNil << " = icmp eq i64 " << rhsBits << ", "
                         << nilDoubleBitsLit() << "\n";
                    out_ << "  " << bothNil << " = and i1 " << lhsNil << ", " << rhsNil << "\n";
                    out_ << "  " << anyNil << " = or i1 " << lhsNil << ", " << rhsNil << "\n";
                    out_ << "  " << orderedEq << " = fcmp oeq double " << lhs << ", " << rhs
                         << "\n";
                    out_ << "  " << eq << " = select i1 " << anyNil << ", i1 " << bothNil
                         << ", i1 " << orderedEq << "\n";
                    if (inst.opcode == ir::Opcode::Equal) {
                        out_ << "  " << truth << " = and i1 " << eq << ", true\n";
                    } else {
                        const std::string inverted = fresh();
                        out_ << "  " << inverted << " = xor i1 " << eq << ", true\n";
                        out_ << "  " << truth << " = and i1 " << inverted << ", true\n";
                    }
                } else {
                    const char* cmp = inst.opcode == ir::Opcode::Less ? "olt"
                                    : inst.opcode == ir::Opcode::Greater ? "ogt"
                                    : inst.opcode == ir::Opcode::LessEqual ? "ole" : "oge";
                    out_ << "  " << truth << " = fcmp " << cmp << " double " << lhs << ", "
                         << rhs << "\n";
                }
            } else if (type == Ty::Str &&
                       (inst.opcode == ir::Opcode::Equal ||
                        inst.opcode == ir::Opcode::NotEqual)) {
                const std::string eq = fresh();
                out_ << "  " << eq << " = call i32 @vyxrt_str_equal(ptr " << lhs << ", ptr "
                     << rhs << ")\n";
                out_ << "  " << truth << " = icmp "
                     << (inst.opcode == ir::Opcode::Equal ? "ne" : "eq") << " i32 " << eq
                     << ", 0\n";
            } else if (isPointer(type)) {
                /* Pointers only support identity comparison. */
                const char* cmp = (inst.opcode == ir::Opcode::NotEqual) ? "ne" : "eq";
                out_ << "  " << truth << " = icmp " << cmp << " ptr " << lhs << ", " << rhs
                     << "\n";
            } else if (type == Ty::Bool) {
                const char* cmp = inst.opcode == ir::Opcode::Equal ? "eq"
                                : inst.opcode == ir::Opcode::NotEqual ? "ne"
                                : inst.opcode == ir::Opcode::Less ? "slt"
                                : inst.opcode == ir::Opcode::Greater ? "sgt"
                                : inst.opcode == ir::Opcode::LessEqual ? "sle" : "sge";
                out_ << "  " << truth << " = icmp " << cmp << " i1 " << lhs << ", " << rhs
                     << "\n";
            } else {
                const char* cmp = inst.opcode == ir::Opcode::Equal ? "eq"
                                : inst.opcode == ir::Opcode::NotEqual ? "ne"
                                : inst.opcode == ir::Opcode::Less ? "slt"
                                : inst.opcode == ir::Opcode::Greater ? "sgt"
                                : inst.opcode == ir::Opcode::LessEqual ? "sle" : "sge";
                out_ << "  " << truth << " = icmp " << cmp << " i64 " << lhs << ", " << rhs
                     << "\n";
            }
            if (truth != dst) boolInto(dst, truth);
            break;
        }

        case ir::Opcode::And:
        case ir::Opcode::Or: {
            const std::string lhs = i1Truthiness(reg(inst.src1), typeOf(inst.src1));
            const std::string rhs = i1Truthiness(reg(inst.src2), typeOf(inst.src2));
            const std::string combined = i1Dest(dst, dstType);
            out_ << "  " << combined << " = "
                 << (inst.opcode == ir::Opcode::And ? "and" : "or") << " i1 " << lhs << ", "
                 << rhs << "\n";
            if (combined != dst) boolInto(dst, combined);
            break;
        }

        case ir::Opcode::NewArray:
        case ir::Opcode::NewStruct: {
            const std::string size = reg(inst.src1);
            out_ << "  " << dst << " = call ptr @vyxrt_new_array(i64 " << size << ")\n";
            break;
        }

        case ir::Opcode::ArrayGet: {
            if (typeOf(inst.src1) == Ty::Dict) {
                const std::string dict =
                    convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Dict);
                const Ty keyType = typeOf(inst.src2);
                const std::string key = box(reg(inst.src2), keyType);
                const std::string tag = keyType == Ty::Int   ? "0"
                                        : keyType == Ty::Double ? "1"
                                        : keyType == Ty::Bool   ? "2"
                                                                : "3";
                const std::string cell = fresh();
                out_ << "  " << cell << " = call i64 @vyxrt_dict_get(ptr " << dict
                     << ", i64 " << tag << ", i64 " << key << ")\n";
                unboxInto(dst, cell, dstType);
                break;
            }
            const std::string arr =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Arr);
            const std::string cell = fresh();
            out_ << "  " << cell << " = call i64 @vyxrt_array_get(ptr " << arr
                 << ", i64 " << reg(inst.src2) << ")\n";
            unboxInto(dst, cell, dstType);
            break;
        }

        case ir::Opcode::ArraySet: {
            if (typeOf(inst.src1) == Ty::Dict) {
                const std::string dict =
                    convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Dict);
                const Ty keyType = typeOf(inst.src2);
                const std::string key = box(reg(inst.src2), keyType);
                const std::string tag = keyType == Ty::Int   ? "0"
                                        : keyType == Ty::Double ? "1"
                                        : keyType == Ty::Bool   ? "2"
                                                                : "3";
                const Ty valueType = typeOf(inst.dst);
                const std::string value = box(reg(inst.dst), valueType);
                const std::string valueTag = valueType == Ty::Int   ? "0"
                                            : valueType == Ty::Double ? "1"
                                            : valueType == Ty::Bool   ? "2"
                                                                    : "3";
                const std::string updated = fresh();
                out_ << "  " << updated << " = call ptr @vyxrt_dict_set(ptr " << dict
                     << ", i64 " << tag << ", i64 " << key << ", i64 " << valueTag
                     << ", i64 " << value << ")\n";
                break;
            }
            const std::string arr =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Arr);
            const std::string cell = box(reg(inst.dst), typeOf(inst.dst));
            out_ << "  call void @vyxrt_array_set(ptr " << arr
                 << ", i64 " << reg(inst.src2) << ", i64 " << cell << ")\n";
            break;
        }

        case ir::Opcode::GetField: {
            const std::string arr =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Arr);
            const std::string cell = fresh();
            out_ << "  " << cell << " = call i64 @vyxrt_array_get(ptr " << arr
                 << ", i64 " << inst.imm << ")\n";
            unboxInto(dst, cell, dstType);
            break;
        }

        case ir::Opcode::SetField: {
            const std::string arr =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Arr);
            const std::string cell = box(reg(inst.dst), typeOf(inst.dst));
            out_ << "  call void @vyxrt_array_set(ptr " << arr
                 << ", i64 " << inst.imm << ", i64 " << cell << ")\n";
            break;
        }

        case ir::Opcode::ArrayLen: {
            if (typeOf(inst.src1) == Ty::Str) {
                const std::string s =
                    convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
                out_ << "  " << dst << " = call i64 @vyxrt_str_len(ptr " << s << ")\n";
                break;
            }
            const std::string arr =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Arr);
            out_ << "  " << dst << " = call i64 @vyxrt_array_len(ptr " << arr << ")\n";
            break;
        }

        case ir::Opcode::ArraySlice: {
            const std::string arr =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Arr);
            const std::string len =
                convertInto(fresh(), reg(inst.src2), typeOf(inst.src2), Ty::Int);
            out_ << "  " << dst << " = call ptr @vyxrt_array_slice(ptr " << arr
                 << ", i64 " << len << ")\n";
            break;
        }

        case ir::Opcode::Jump:
            out_ << "  br label %" << blockLabel(static_cast<std::size_t>(std::max(0, inst.imm)))
                 << "\n";
            terminated = true;
            break;

        case ir::Opcode::JumpIfFalse:
        case ir::Opcode::JumpIfTrue: {
            const std::string truth = i1Truthiness(reg(inst.src1), typeOf(inst.src1));
            const std::string next = blockLabel(ip + 1);
            const std::string target =
                blockLabel(static_cast<std::size_t>(std::max(0, inst.imm)));
            const bool onTrue = inst.opcode == ir::Opcode::JumpIfTrue;
            out_ << "  br i1 " << truth << ", label %" << (onTrue ? target : next) << ", label %"
                 << (onTrue ? next : target) << "\n";
            terminated = true;
            break;
        }

        case ir::Opcode::Call: {
            if (inst.imm < 0 || inst.imm >= static_cast<int>(module_.functions.size())) {
                out_ << "  ; unsupported: call target out of range\n";
                if (!dst.empty()) emitConstantInto(dst, dstType, ir::Constant{std::monostate{}});
                break;
            }
            const FunctionTypes& calleeTypes =
                types_.functions[static_cast<std::size_t>(inst.imm)];
            const ir::Function& callee = module_.functions[static_cast<std::size_t>(inst.imm)];

            std::string call = "call " +
                               std::string(llvmType(normalize(calleeTypes.result))) + " @" +
                               callee.name + "(";
            if (callee.name != "main") call += "ptr null";
            for (std::size_t a = 0; a < inst.args.size(); ++a) {
                const Ty want = a < calleeTypes.params.size() ? normalize(calleeTypes.params[a])
                                                              : Ty::Int;
                const std::string argument =
                    convertInto(fresh(), reg(inst.args[a]), typeOf(inst.args[a]), want);
                if (callee.name != "main" || a) call += ", ";
                call += std::string(llvmType(want)) + " " + argument;
            }
            call += ")";

            const Ty resultType = normalize(calleeTypes.result);
            if (dst.empty()) {
                out_ << "  " << call << "\n";
            } else if (dstType == resultType) {
                out_ << "  " << dst << " = " << call << "\n";
            } else {
                const std::string raw = fresh();
                out_ << "  " << raw << " = " << call << "\n";
                convertInto(dst, raw, resultType, dstType);
            }
            break;
        }

        case ir::Opcode::CallNative:
            emitCallNative(inst, dst, dstType);
            break;

        case ir::Opcode::ReadLine:
            out_ << "  " << dst << " = call ptr @vyxrt_read_line()\n";
            break;

        case ir::Opcode::ReadInt:
            out_ << "  " << dst << " = call i64 @vyxrt_read_int()\n";
            break;

        case ir::Opcode::ReadDouble:
            out_ << "  " << dst << " = call double @vyxrt_read_double()\n";
            break;

        case ir::Opcode::DictNew:
            out_ << "  " << dst << " = call ptr @vyxrt_dict_new()\n";
            break;

        case ir::Opcode::DictGet: {
            const std::string dict =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Dict);
            const Ty keyType = typeOf(inst.src2);
            const std::string key = box(reg(inst.src2), keyType);
            const std::string tag = keyType == Ty::Int   ? "0"
                                    : keyType == Ty::Double ? "1"
                                    : keyType == Ty::Bool   ? "2"
                                                            : "3";
            const std::string cell = fresh();
            out_ << "  " << cell << " = call i64 @vyxrt_dict_get(ptr " << dict
                 << ", i64 " << tag << ", i64 " << key << ")\n";
            unboxInto(dst, cell, dstType);
            break;
        }

        case ir::Opcode::DictSet: {
            const std::string dict =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Dict);
            const Ty keyType = typeOf(inst.src2);
            const std::string key = box(reg(inst.src2), keyType);
            const std::string tag = keyType == Ty::Int   ? "0"
                                    : keyType == Ty::Double ? "1"
                                    : keyType == Ty::Bool   ? "2"
                                                            : "3";
            const Ty valueType = typeOf(inst.dst);
            const std::string value = box(reg(inst.dst), valueType);
            const std::string valueTag = valueType == Ty::Int   ? "0"
                                        : valueType == Ty::Double ? "1"
                                        : valueType == Ty::Bool   ? "2"
                                                                : "3";
            const std::string updated = fresh();
            out_ << "  " << updated << " = call ptr @vyxrt_dict_set(ptr " << dict
                 << ", i64 " << tag << ", i64 " << key << ", i64 " << valueTag
                 << ", i64 " << value << ")\n";
            break;
        }

        case ir::Opcode::DictHas: {
            const std::string dict =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Dict);
            const Ty keyType = typeOf(inst.src2);
            const std::string key = box(reg(inst.src2), keyType);
            const std::string tag = keyType == Ty::Int   ? "0"
                                    : keyType == Ty::Double ? "1"
                                    : keyType == Ty::Bool   ? "2"
                                                            : "3";
            const std::string found = fresh();
            out_ << "  " << found << " = call i32 @vyxrt_dict_has(ptr " << dict
                 << ", i64 " << tag << ", i64 " << key << ")\n";
            out_ << "  " << dst << " = trunc i32 " << found << " to i1\n";
            break;
        }

        case ir::Opcode::DictLen: {
            const std::string dict =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Dict);
            out_ << "  " << dst << " = call i64 @vyxrt_dict_len(ptr " << dict << ")\n";
            break;
        }

        case ir::Opcode::DictKeys: {
            const std::string dict =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Dict);
            out_ << "  " << dst << " = call ptr @vyxrt_dict_keys(ptr " << dict << ")\n";
            break;
        }

        case ir::Opcode::ReadFile: {
            const std::string path =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
            out_ << "  " << dst << " = call ptr @vyxrt_read_file(ptr " << path << ")\n";
            break;
        }

        case ir::Opcode::WriteFile: {
            const std::string path =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
            const std::string text =
                convertInto(fresh(), reg(inst.src2), typeOf(inst.src2), Ty::Str);
            const std::string ok = fresh();
            out_ << "  " << ok << " = call i32 @vyxrt_write_file(ptr " << path
                 << ", ptr " << text << ")\n";
            out_ << "  " << dst << " = trunc i32 " << ok << " to i1\n";
            break;
        }

        case ir::Opcode::Move:
            convertInto(dst, reg(inst.src1), typeOf(inst.src1), dstType);
            break;

        case ir::Opcode::Closure: {
            const int fnIndex = inst.imm;
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module_.functions.size())) {
                out_ << "  ; unsupported: closure target out of range\n";
                if (!dst.empty()) emitConstantInto(dst, dstType, ir::Constant{std::monostate{}});
                break;
            }
            const std::vector<ir::Upvalue>& upvalues =
                module_.functions[static_cast<std::size_t>(fnIndex)].upvalues;
            const std::string numUv = std::to_string(upvalues.size());
            const std::string cells = fresh();
            out_ << "  " << cells << " = alloca ptr, i64 " << numUv << "\n";
            for (std::size_t u = 0; u < upvalues.size(); ++u) {
                const std::string cell = fresh();
                out_ << "  " << cell << " = call ptr @vyxrt_upvalue_new()\n";
                const std::string boxed = boxRegForUpvalue(upvalues[static_cast<std::size_t>(u)]);
                out_ << "  call void @vyxrt_upvalue_set(ptr " << cell << ", ptr " << boxed << ")\n";
                out_ << "  store ptr " << cell << ", ptr " << cells << ", align 8\n";
            }
            const std::string closure = fresh();
            const std::string fnName = module_.functions[static_cast<std::size_t>(fnIndex)].name;
            out_ << "  " << closure << " = call ptr @vyxrt_closure_new(ptr @" << fnName
                 << ", i64 " << numUv << ", ptr " << cells << ")\n";
            currentClosure_ = closure;
            currentUpvalues_ = closure;
            if (!dst.empty()) {
                out_ << "  " << dst << " = ptrtoint ptr " << closure << " to i64\n";
            }
            break;
        }

        case ir::Opcode::GetUpvalue: {
            const std::string cell = fresh();
            out_ << "  " << cell << " = call ptr @vyxrt_closure_upvalue(ptr " << currentUpvalues_
                 << ", i64 " << inst.src1 << ")\n";
            const std::string value = fresh();
            out_ << "  " << value << " = call ptr @vyxrt_upvalue_get(ptr " << cell << ")\n";
            if (!dst.empty()) {
                if (isPointer(dstType)) {
                    convertInto(dst, value, Ty::Closure, dstType);
                } else {
                    const std::string bits = fresh();
                    out_ << "  " << bits << " = ptrtoint ptr " << value << " to i64\n";
                    unboxInto(dst, bits, dstType);
                }
            }
            break;
        }

        case ir::Opcode::SetUpvalue: {
            const std::string cell = fresh();
            out_ << "  " << cell << " = call ptr @vyxrt_closure_upvalue(ptr " << currentUpvalues_
                 << ", i64 " << inst.src1 << ")\n";
            const std::string value = fresh();
            copyInto(value, reg(inst.src2), dstType);
            /* upvalue_set stores a boxed (ptr) value; non-pointer values need
               inttoptr to convert the i64 cell to a ptr. */
            if (isPointer(dstType)) {
                out_ << "  call void @vyxrt_upvalue_set(ptr " << cell << ", ptr " << value << ")\n";
            } else {
                const std::string boxed = fresh();
                out_ << "  " << boxed << " = inttoptr i64 " << value << " to ptr\n";
                out_ << "  call void @vyxrt_upvalue_set(ptr " << cell << ", ptr " << boxed << ")\n";
            }
            break;
        }

        case ir::Opcode::CloseUpvalue: {
            out_ << "  call void @vyxrt_closure_close_all(ptr " << currentUpvalues_ << ")\n";
            break;
        }

        case ir::Opcode::CallClosure: {
            const std::string closure = fresh();
            out_ << "  " << closure << " = inttoptr i64 " << reg(inst.src1) << " to ptr\n";
            const std::string fnPtr = fresh();
            out_ << "  " << fnPtr << " = call ptr @vyxrt_closure_fn(ptr " << closure << ")\n";

            /* Bitcast to i64 (ptr, i64 x8)* for the generic calling convention.
               First argument is the closure pointer; its upvalues are accessed via vyxrt_closure_upvalue. */
            const std::string typedFn = fresh();
            out_ << "  " << typedFn << " = bitcast ptr " << fnPtr
                 << " to i64 (ptr, i64, i64, i64, i64, i64, i64, i64, i64)*\n";

            /* Build argument list: closure pointer first, then boxed args. */
            std::string args;
            args += "ptr " + closure;
            for (int a = 0; a < 8; ++a) {
                args += ", ";
                if (a < static_cast<int>(inst.args.size())) {
                    const std::string arg = box(reg(inst.args[a]), typeOf(inst.args[a]));
                    args += "i64 " + arg;
                } else {
                    args += "i64 0";
                }
            }

            const std::string result = fresh();
            out_ << "  " << result << " = call i64 " << typedFn << "(" << args << ")\n";

            if (!dst.empty()) {
                convertInto(dst, result, Ty::Int, dstType);
            }
            break;
        }

        case ir::Opcode::PushHandler: {
            const std::string handler = fresh();
            const std::string failed = fresh();
            const std::string cond = fresh();
            const std::string bodyTag = fresh();
            const std::string bodyLabel = "trybody." + bodyTag.substr(2);
            out_ << "  " << handler << " = call ptr @vyxrt_handler_new()\n";
            out_ << "  call void @vyxrt_handler_link(ptr " << handler << ")\n";
            const std::string frameAddr = freshFrameAddress();
            out_ << "  " << failed << " = call i32 @_setjmp(ptr " << handler << ", ptr "
                 << frameAddr << ")\n";
            handlerStack_.push_back(handler);
            out_ << "  " << cond << " = icmp ne i32 " << failed << ", 0\n";
            out_ << "  br i1 " << cond << ", label %"
                 << blockLabel(static_cast<std::size_t>(std::max(0, inst.imm)))
                 << ", label %" << bodyLabel << "\n";
            out_ << bodyLabel << ":\n";
            break;
        }

        case ir::Opcode::PopHandler: {
            if (!handlerStack_.empty()) {
                lastPoppedHandler_ = handlerStack_.back();
                handlerStack_.pop_back();
                out_ << "  call void @vyxrt_handler_pop(ptr " << lastPoppedHandler_ << ")\n";
                out_ << "  call void @vyxrt_handler_free(ptr " << lastPoppedHandler_ << ")\n";
            }
            break;
        }

        case ir::Opcode::LoadError: {
            const std::string message = fresh();
            out_ << "  " << message << " = call ptr @vyxrt_last_error()\n";
            copyInto(dst, message, Ty::Str);
            if (!lastPoppedHandler_.empty()) {
                out_ << "  call void @vyxrt_handler_free(ptr " << lastPoppedHandler_ << ")\n";
                lastPoppedHandler_.clear();
            }
            break;
        }

        case ir::Opcode::StrLen: {
            const std::string s =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
            out_ << "  " << dst << " = call i64 @vyxrt_str_len(ptr " << s << ")\n";
            break;
        }

        case ir::Opcode::StrCharAt: {
            const std::string s =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
            const std::string idx =
                convertInto(fresh(), reg(inst.src2), typeOf(inst.src2), Ty::Int);
            out_ << "  " << dst << " = call ptr @vyxrt_str_char_at(ptr " << s
                 << ", i64 " << idx << ")\n";
            break;
        }

        case ir::Opcode::StrSubstr: {
            const std::string s =
                convertInto(fresh(), reg(inst.args[0]), typeOf(inst.args[0]), Ty::Str);
            const std::string start =
                convertInto(fresh(), reg(inst.args[1]), typeOf(inst.args[1]), Ty::Int);
            const std::string len =
                convertInto(fresh(), reg(inst.args[2]), typeOf(inst.args[2]), Ty::Int);
            out_ << "  " << dst << " = call ptr @vyxrt_str_substr(ptr " << s
                 << ", i64 " << start << ", i64 " << len << ")\n";
            break;
        }

        case ir::Opcode::StrContains: {
            const std::string a =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
            const std::string b =
                convertInto(fresh(), reg(inst.src2), typeOf(inst.src2), Ty::Str);
            const std::string found = fresh();
            out_ << "  " << found << " = call i32 @vyxrt_str_contains(ptr " << a
                 << ", ptr " << b << ")\n";
            out_ << "  " << dst << " = trunc i32 " << found << " to i1\n";
            break;
        }

        case ir::Opcode::StrIndexOf: {
            const std::string a =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
            const std::string b =
                convertInto(fresh(), reg(inst.src2), typeOf(inst.src2), Ty::Str);
            out_ << "  " << dst << " = call i64 @vyxrt_str_index_of(ptr " << a
                 << ", ptr " << b << ")\n";
            break;
        }

        case ir::Opcode::StrSplit: {
            const std::string a =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Str);
            const std::string b =
                convertInto(fresh(), reg(inst.src2), typeOf(inst.src2), Ty::Str);
            out_ << "  " << dst << " = call ptr @vyxrt_str_split(ptr " << a
                 << ", ptr " << b << ")\n";
            break;
        }

        case ir::Opcode::Exit: {
            const std::string code =
                convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Int);
            out_ << "  call void @vyxrt_exit(i64 " << code << ") noreturn\n";
            out_ << "  unreachable\n";
            break;
        }

        case ir::Opcode::Print: {
            const Ty type = typeOf(inst.src1);
            if (type == Ty::Double) {
                out_ << "  call void @vyxrt_print_cell_double(double " << reg(inst.src1)
                     << ")\n";
            } else if (type == Ty::Dict) {
                const std::string str = fresh();
                out_ << "  " << str << " = call ptr @vyxrt_dict_format(ptr " << reg(inst.src1) << ")\n";
                out_ << "  call void @vyxrt_print_str(ptr " << str << ")\n";
            } else if (type == Ty::Arr) {
                const std::string str = fresh();
                out_ << "  " << str << " = call ptr @vyxrt_array_format(ptr " << reg(inst.src1) << ")\n";
                out_ << "  call void @vyxrt_print_str(ptr " << str << ")\n";
            } else if (isPointer(type)) {
                out_ << "  call void @vyxrt_print_str(ptr " << reg(inst.src1) << ")\n";
            } else if (type == Ty::Bool) {
                const std::string value = convertInto(fresh(), reg(inst.src1), type, Ty::Int);
                out_ << "  call void @vyxrt_print_int(i64 " << value << ")\n";
            } else {
                const std::string value = convertInto(fresh(), reg(inst.src1), type, Ty::Int);
                out_ << "  call void @vyxrt_print_cell_int(i64 " << value << ")\n";
            }
            break;
        }

        case ir::Opcode::Spawn: {
            const int fnIndex = inst.imm;
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module_.functions.size())) {
                out_ << "  ; unsupported: spawn target out of range\n";
                if (!dst.empty()) emitConstantInto(dst, dstType, ir::Constant{std::monostate{}});
                break;
            }
            /* Box up to eight arguments as i64 cells, matching the generic
               calling convention used by CallClosure and vyxrt_spawn. */
            std::string argCells[8];
            for (int a = 0; a < 8; ++a) {
                if (a < static_cast<int>(inst.args.size())) {
                    argCells[a] = box(reg(inst.args[a]), typeOf(inst.args[a]));
                } else {
                    argCells[a] = "0";
                }
            }
            out_ << "  " << dst << " = call i64 @vyxrt_spawn(i64 " << fnIndex
                 << ", i64 " << argCells[0] << ", i64 " << argCells[1]
                 << ", i64 " << argCells[2] << ", i64 " << argCells[3]
                 << ", i64 " << argCells[4] << ", i64 " << argCells[5]
                 << ", i64 " << argCells[6] << ", i64 " << argCells[7] << ")\n";
            break;
        }

        case ir::Opcode::Yield:
            out_ << "  call void @vyxrt_yield()\n";
            break;

        case ir::Opcode::ChanNew: {
            const std::string cap = inst.src1 >= 0
                ? convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), Ty::Int)
                : "0";
            out_ << "  " << dst << " = call ptr @vyxrt_chan_new(i64 " << cap << ")\n";
            break;
        }

        case ir::Opcode::ChanSend: {
            const std::string chan =
                convertArgToC(reg(inst.src1), typeOf(inst.src1), CType::Ptr);
            const std::string value = box(reg(inst.src2), typeOf(inst.src2));
            out_ << "  call void @vyxrt_chan_send(ptr " << chan << ", i64 " << value << ")\n";
            break;
        }

        case ir::Opcode::ChanRecv: {
            const std::string chan =
                convertArgToC(reg(inst.src1), typeOf(inst.src1), CType::Ptr);
            out_ << "  " << dst << " = call i64 @vyxrt_chan_recv(ptr " << chan << ")\n";
            break;
        }

        case ir::Opcode::ChanClose: {
            const std::string chan =
                convertArgToC(reg(inst.src1), typeOf(inst.src1), CType::Ptr);
            out_ << "  call void @vyxrt_chan_close(ptr " << chan << ")\n";
            break;
        }

        case ir::Opcode::Return: {
            const Ty resultType = normalize(types_.functions[index_].result);
            if (inst.src1 < 0) {
                out_ << "  " << returnValue(resultType, nullptr) << "\n";
            } else {
                const std::string value =
                    convertInto(fresh(), reg(inst.src1), typeOf(inst.src1), resultType);
                out_ << "  " << returnValue(resultType, &value) << "\n";
            }
            terminated = true;
            break;
        }
        }

        if (inst.dst >= 0 && multiDefRegs_.count(inst.dst) &&
            inst.opcode != ir::Opcode::ArraySet && inst.opcode != ir::Opcode::SetField &&
            inst.opcode != ir::Opcode::DictSet) {
            const std::string cell = box(dst, dstType);
            out_ << "  store i64 " << cell << ", ptr %r" << inst.dst << ".slot, align 8\n";
        }
    }
};

}  // namespace

std::string emitLlvmIr(const ir::Module& module) {
    const ModuleTypes types = inferTypes(module);

    /* One global per distinct string literal, in first-seen order. */
    std::unordered_map<std::string, int> stringIds;
    std::vector<const std::string*> strings;
    for (const ir::Function& fn : module.functions) {
        for (const ir::Inst& inst : fn.code) {
            if (inst.opcode != ir::Opcode::Constant) continue;
            if (!std::holds_alternative<std::string>(inst.constant)) continue;
            const std::string& text = std::get<std::string>(inst.constant);
            if (stringIds.find(text) != stringIds.end()) continue;
            stringIds.emplace(text, static_cast<int>(strings.size()));
            strings.push_back(&text);
        }
    }

    std::ostringstream out;
    out << "; Vyx -> LLVM IR\n";
    out << "; scalar types: i64 / double / bool(i64) / string(ptr)\n";
    out << "; runtime: vyxrt (runtime/src/os.c)\n\n";

    out << "declare void @vyxrt_print_int(i64)\n";
    out << "declare void @vyxrt_print_double(double)\n";
    out << "declare void @vyxrt_print_str(ptr)\n";
    out << "declare void @vyxrt_print_cell_int(i64)\n";
    out << "declare void @vyxrt_print_cell_double(double)\n";
    out << "declare ptr @vyxrt_concat(ptr, ptr)\n";
    out << "declare ptr @vyxrt_int_to_str(i64)\n";
    out << "declare ptr @vyxrt_double_to_str(double)\n";
    out << "declare ptr @vyxrt_new_array(i64)\n";
    out << "declare i64 @vyxrt_array_get(ptr, i64)\n";
    out << "declare void @vyxrt_array_set(ptr, i64, i64)\n";
    out << "declare i64 @vyxrt_array_len(ptr)\n";
    out << "declare ptr @vyxrt_array_slice(ptr, i64)\n";
    out << "declare ptr @vyxrt_array_format(ptr)\n";
    out << "declare ptr @vyxrt_read_line()\n";
    out << "declare i64 @vyxrt_read_int()\n";
    out << "declare double @vyxrt_read_double()\n";
    out << "declare i64 @vyxrt_str_len(ptr)\n";
    out << "declare ptr @vyxrt_str_char_at(ptr, i64)\n";
    out << "declare ptr @vyxrt_str_substr(ptr, i64, i64)\n";
    out << "declare i32 @vyxrt_str_contains(ptr, ptr)\n";
    out << "declare i64 @vyxrt_str_index_of(ptr, ptr)\n";
    out << "declare i32 @vyxrt_str_equal(ptr, ptr)\n";
    out << "declare ptr @vyxrt_str_split(ptr, ptr)\n";
    out << "declare ptr @vyxrt_dict_new()\n";
    out << "declare i64 @vyxrt_dict_get(ptr, i64, i64)\n";
    out << "declare ptr @vyxrt_dict_set(ptr, i64, i64, i64, i64)\n";
    out << "declare i32 @vyxrt_dict_has(ptr, i64, i64)\n";
    out << "declare i64 @vyxrt_dict_len(ptr)\n";
    out << "declare ptr @vyxrt_dict_keys(ptr)\n";
    out << "declare ptr @vyxrt_dict_format(ptr)\n";
    out << "declare void @vyxrt_fatal_div_zero() noreturn\n";
    out << "declare void @vyxrt_fatal_overflow() noreturn\n";
    out << "declare void @vyxrt_exit(i64) noreturn\n";
    out << "declare ptr @vyxrt_handler_new()\n";
    out << "declare void @vyxrt_handler_link(ptr)\n";
    out << "declare i32 @_setjmp(ptr, ptr)\n";
    out << "declare ptr @llvm.frameaddress.p0(i32 immarg)\n";
    out << "declare void @vyxrt_handler_pop(ptr)\n";
    out << "declare void @vyxrt_handler_free(ptr)\n";
    out << "declare ptr @vyxrt_last_error()\n";
    out << "declare ptr @vyxrt_read_file(ptr)\n";
    out << "declare i32 @vyxrt_write_file(ptr, ptr)\n";
    out << "declare ptr @vyxrt_upvalue_new()\n";
    out << "declare ptr @vyxrt_closure_new(i32, i64, ptr)\n";
    out << "declare ptr @vyxrt_closure_upvalue(ptr, i64)\n";
    out << "declare ptr @vyxrt_closure_cells(ptr)\n";
    out << "declare ptr @vyxrt_upvalue_get(ptr)\n";
    out << "declare void @vyxrt_upvalue_set(ptr, ptr)\n";
    out << "declare ptr @vyxrt_closure_fn(ptr)\n";
    out << "declare void @vyxrt_upvalue_close(ptr)\n";
    out << "declare double @vyxrt_math_sqrt(double)\n";
    out << "declare double @vyxrt_math_sin(double)\n";
    out << "declare double @vyxrt_math_cos(double)\n";
    out << "declare double @vyxrt_math_pow(double, double)\n";
    out << "declare double @vyxrt_math_floor(double)\n";
    out << "declare double @vyxrt_math_ceil(double)\n";
    out << "declare double @vyxrt_math_abs(double)\n";
    out << "declare double @vyxrt_time_now()\n";
    out << "declare void @vyxrt_time_sleep_ms(i32)\n";
    out << "declare void @vyxrt_random_seed(i64)\n";
    out << "declare i64 @vyxrt_random_int(i64, i64)\n";
    out << "declare double @vyxrt_random_double()\n";
    out << "declare i32 @vyxrt_fs_exists(ptr)\n";
    out << "declare ptr @vyxrt_fs_list_dir(ptr)\n";
    out << "declare i64 @vyxrt_spawn(i64, i64, i64, i64, i64, i64, i64, i64, i64)\n";
    out << "declare void @vyxrt_yield()\n";
    out << "declare ptr @vyxrt_chan_new(i64)\n";
    out << "declare void @vyxrt_chan_send(ptr, i64)\n";
    out << "declare i64 @vyxrt_chan_recv(ptr)\n";
    out << "declare void @vyxrt_chan_close(ptr)\n\n";

    for (std::size_t i = 0; i < strings.size(); ++i) {
        const std::string& text = *strings[i];
        out << "@.str." << i << " = private unnamed_addr constant [" << text.size() + 1
            << " x i8] c\"" << escapeLlvmString(text) << "\\00\"\n";
    }
    if (!strings.empty()) out << '\n';

    /* Function table so vyxrt_spawn can look up a function pointer by IR
       function index. Forward references to @fnname are resolved by the
       assembler/linker. */
    if (!module.functions.empty()) {
        out << "@vyxrt_fn_table_count = constant i32 " << module.functions.size() << "\n";
        out << "@vyxrt_fn_table = constant [" << module.functions.size() << " x ptr] [";
        for (std::size_t i = 0; i < module.functions.size(); ++i) {
            if (i) out << ", ";
            out << "ptr @" << module.functions[i].name;
        }
        out << "]\n\n";
    }

    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        FunctionEmitter emitter(module, types, i, stringIds, out);
        emitter.emit();
    }
    return out.str();
}

}  // namespace vyx
