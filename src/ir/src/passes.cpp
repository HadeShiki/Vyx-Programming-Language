#include "vyx/ir/passes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace vyx::ir {
namespace {
bool isPure(Opcode op) {
    switch (op) {
    case Opcode::Constant:
    case Opcode::Load:
    case Opcode::Move:
    case Opcode::LoadError:
    case Opcode::ReadFile:
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Div:
    case Opcode::Mod:
    case Opcode::Negate:
    case Opcode::Not:
    case Opcode::Equal:
    case Opcode::NotEqual:
    case Opcode::Less:
    case Opcode::Greater:
    case Opcode::LessEqual:
    case Opcode::GreaterEqual:
    case Opcode::And:
    case Opcode::Or:
    case Opcode::NewArray:
    case Opcode::ArrayGet:
    case Opcode::ArrayLen:
    case Opcode::ArraySlice:
    case Opcode::DictNew:
    case Opcode::DictGet:
    case Opcode::DictHas:
    case Opcode::DictLen:
    case Opcode::DictKeys:
    case Opcode::GetField:
    case Opcode::GetUpvalue:
        return true;
    default:
        return false;
    }
}

bool writesDst(Opcode op) {
    return isPure(op) || op == Opcode::Call || op == Opcode::CallClosure ||
           op == Opcode::CallNative ||
           op == Opcode::ReadLine || op == Opcode::ReadInt ||
           op == Opcode::ReadDouble || op == Opcode::StrLen ||
           op == Opcode::StrCharAt || op == Opcode::StrSubstr ||
           op == Opcode::StrContains || op == Opcode::StrIndexOf ||
           op == Opcode::StrSplit || op == Opcode::DictSet ||
           op == Opcode::WriteFile || op == Opcode::Closure ||
           op == Opcode::GetUpvalue;
}

bool isFoldable(Opcode op) {
    switch (op) {
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Div:
    case Opcode::Mod:
    case Opcode::Negate:
    case Opcode::Not:
    case Opcode::Equal:
    case Opcode::NotEqual:
    case Opcode::Less:
    case Opcode::Greater:
    case Opcode::LessEqual:
    case Opcode::GreaterEqual:
    case Opcode::And:
    case Opcode::Or:
        return true;
    default:
        return false;
    }
}

template <typename InstT, typename Fn>
void forEachReadOperand(InstT& inst, Fn&& fn) {
    switch (inst.opcode) {
    case Opcode::Constant:
    case Opcode::Jump:
    case Opcode::DictNew:
    case Opcode::PushHandler:
    case Opcode::PopHandler:
    case Opcode::LoadError:
    case Opcode::ReadLine:
    case Opcode::ReadInt:
    case Opcode::ReadDouble:
    case Opcode::Load: /* src1 is a slot */
        break;

    case Opcode::StrLen:
        fn(inst.src1);
        break;

    case Opcode::StrCharAt:
    case Opcode::StrContains:
    case Opcode::StrIndexOf:
    case Opcode::StrSplit:
    case Opcode::WriteFile:
        fn(inst.src1);
        fn(inst.src2);
        break;

    case Opcode::StrSubstr:
        for (auto& arg : inst.args) fn(arg);
        break;

    case Opcode::DictLen:
    case Opcode::DictKeys:
        fn(inst.src1);
        break;

    case Opcode::DictGet:
    case Opcode::DictHas:
        fn(inst.src1);
        fn(inst.src2);
        break;

    case Opcode::Store: /* src2 is a slot */
        fn(inst.src1);
        break;

    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::Mul:
    case Opcode::Div:
    case Opcode::Mod:
    case Opcode::Equal:
    case Opcode::NotEqual:
    case Opcode::Less:
    case Opcode::Greater:
    case Opcode::LessEqual:
    case Opcode::GreaterEqual:
    case Opcode::And:
    case Opcode::Or:
    case Opcode::ArrayGet:
    case Opcode::ArrayLen:
    case Opcode::ArraySlice:
        fn(inst.src1);
        fn(inst.src2);
        break;

    case Opcode::ReadFile:
    case Opcode::Negate:
    case Opcode::Not:
    case Opcode::Move:
    case Opcode::NewArray:
    case Opcode::GetField:
    case Opcode::JumpIfFalse:
    case Opcode::JumpIfTrue:
    case Opcode::Print:
    case Opcode::Exit:
    case Opcode::Return:
        fn(inst.src1);
        break;

    case Opcode::ArraySet:
    case Opcode::SetField:
    case Opcode::DictSet:
        fn(inst.src1);
        fn(inst.src2);
        fn(inst.dst);
        break;

    case Opcode::SetUpvalue:
        fn(inst.src2);
        break;

    case Opcode::Call:
        for (auto& arg : inst.args) fn(arg);
        break;

    case Opcode::CallClosure:
        fn(inst.src1);
        for (auto& arg : inst.args) fn(arg);
        break;

    case Opcode::CallNative:
        for (auto& arg : inst.args) fn(arg);
        break;
    }
}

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

bool asInt(const Constant& value, std::int64_t& out) {
    if (!std::holds_alternative<std::int64_t>(value)) return false;
    out = std::get<std::int64_t>(value);
    return true;
}

bool asDouble(const Constant& value, double& out) {
    if (std::holds_alternative<std::int64_t>(value)) {
        out = static_cast<double>(std::get<std::int64_t>(value));
        return true;
    }
    if (std::holds_alternative<double>(value)) {
        out = std::get<double>(value);
        return true;
    }
    return false;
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

/* Wrap-around signed arithmetic without invoking UB. */
inline std::int64_t wrapAdd(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b));
}
inline std::int64_t wrapSub(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b));
}
inline std::int64_t wrapMul(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b));
}

constexpr std::int64_t kIntMin = std::numeric_limits<std::int64_t>::min();

bool foldBinary(Opcode op, const Constant& a, const Constant& b, Constant& out) {
    std::int64_t ai = 0;
    std::int64_t bi = 0;
    const bool aIsInt = asInt(a, ai);
    const bool bIsInt = asInt(b, bi);
    const bool bothInt = aIsInt && bIsInt;

    switch (op) {
    case Opcode::Add:
        if (std::holds_alternative<std::string>(a) && std::holds_alternative<std::string>(b)) {
            out = std::get<std::string>(a) + std::get<std::string>(b);
            return true;
        }
        if (bothInt) {
            out = wrapAdd(ai, bi);
            return true;
        }
        break;

    case Opcode::Sub:
        if (bothInt) {
            out = wrapSub(ai, bi);
            return true;
        }
        break;

    case Opcode::Mul:
        if (bothInt) {
            out = wrapMul(ai, bi);
            return true;
        }
        break;

    case Opcode::Mod:
        if (bothInt) {
            if (bi == 0) return false;
            if (bi == -1 && ai == kIntMin) return false;
            out = ai % bi;
            return true;
        }
        break;

    case Opcode::Div:
        if (bothInt) {
            if (bi == 0) return false;
            if (bi == -1 && ai == kIntMin) return false;
            /* Matches the VM: exact integer division stays an integer. */
            if (ai % bi == 0) {
                out = ai / bi;
                return true;
            }
        }
        break;

    case Opcode::Equal:
    case Opcode::NotEqual: {
        bool equal = false;
        double ad = 0;
        double bd = 0;
        if (asDouble(a, ad) && asDouble(b, bd)) equal = ad == bd;
        else equal = a == b;
        out = (op == Opcode::Equal) ? equal : !equal;
        return true;
    }

    case Opcode::Less:
    case Opcode::Greater:
    case Opcode::LessEqual:
    case Opcode::GreaterEqual: {
        double ad = 0;
        double bd = 0;
        if (!asDouble(a, ad) || !asDouble(b, bd)) return false;
        bool value = false;
        if (op == Opcode::Less) value = ad < bd;
        else if (op == Opcode::Greater) value = ad > bd;
        else if (op == Opcode::LessEqual) value = ad <= bd;
        else value = ad >= bd;
        out = value;
        return true;
    }

    case Opcode::And:
        out = truthiness(a) && truthiness(b);
        return true;

    case Opcode::Or:
        out = truthiness(a) || truthiness(b);
        return true;

    default:
        return false;
    }

    /* Non-integer numeric fallback (mixed int/double or doubles). */
    double ad = 0;
    double bd = 0;
    if (!asDouble(a, ad) || !asDouble(b, bd)) return false;

    switch (op) {
    case Opcode::Add: out = ad + bd; return true;
    case Opcode::Sub: out = ad - bd; return true;
    case Opcode::Mul: out = ad * bd; return true;
    case Opcode::Div:
        if (bd == 0.0) return false;
        out = ad / bd;
        return true;
    case Opcode::Mod:
        if (bd == 0.0) return false;
        out = std::fmod(ad, bd);
        return true;
    default:
        return false;
    }
}

bool foldUnary(Opcode op, const Constant& a, Constant& out) {
    if (op == Opcode::Not) {
        out = !truthiness(a);
        return true;
    }
    if (op == Opcode::Negate) {
        std::int64_t i = 0;
        if (asInt(a, i)) {
            if (i == kIntMin) return false;
            out = -i;
            return true;
        }
        double d = 0;
        if (std::holds_alternative<double>(a)) {
            d = std::get<double>(a);
            out = -d;
            return true;
        }
        return false;
    }
    return false;
}

struct Known {
    bool valid = false;
    Constant value;
    int defIndex = -1;
};

void rebuild(Function& fn, const std::vector<char>& keep) {
    const std::size_t n = fn.code.size();
    std::vector<int> oldToNew(n + 1, 0);
    int next = 0;
    for (std::size_t i = 0; i < n; ++i) oldToNew[i] = keep[i] ? next++ : -1;
    const int newSize = next;

    int following = newSize;
    for (std::size_t i = n; i-- > 0;) {
        if (oldToNew[i] < 0) oldToNew[i] = following;
        else following = oldToNew[i];
    }
    oldToNew[n] = newSize;

    std::vector<Inst> code;
    code.reserve(static_cast<std::size_t>(newSize));
    for (std::size_t i = 0; i < n; ++i) {
        if (keep[i]) code.push_back(std::move(fn.code[i]));
    }

    auto remap = [&](int target) {
        if (target < 0 || target > static_cast<int>(n)) return newSize;
        return oldToNew[static_cast<std::size_t>(target)];
    };
    for (Inst& inst : code) {
        switch (inst.opcode) {
        case Opcode::Jump:
        case Opcode::PushHandler:
            inst.imm = remap(inst.imm);
            break;
        case Opcode::JumpIfFalse:
        case Opcode::JumpIfTrue:
            inst.imm = remap(inst.imm);
            break;
        default:
            break;
        }
    }
    fn.code = std::move(code);
}

bool foldConstants(Function& fn, PassStats& stats) {
    const int maxIndex = maxRegisterIndex(fn);
    std::vector<Known> known(static_cast<std::size_t>(maxIndex));
    std::vector<int> defCount(static_cast<std::size_t>(maxIndex), 0);
    for (const Inst& inst : fn.code) {
        if (writesDst(inst.opcode) && inst.dst >= 0 && inst.dst < maxIndex) {
            ++defCount[static_cast<std::size_t>(inst.dst)];
        }
    }
    bool changed = false;

    for (std::size_t i = 0; i < fn.code.size(); ++i) {
        Inst& inst = fn.code[i];
        const bool writes = writesDst(inst.opcode);
        const int dst = inst.dst;

        if (inst.opcode == Opcode::Constant) {
            if (writes && dst >= 0 && dst < maxIndex &&
                defCount[static_cast<std::size_t>(dst)] == 1) {
                known[static_cast<std::size_t>(dst)] = Known{true, inst.constant, static_cast<int>(i)};
            }
            continue;
        }

        if (isFoldable(inst.opcode)) {
            const auto lookup = [&](int reg, Constant& out) {
                if (reg < 0 || reg >= maxIndex) return false;
                const Known& entry = known[static_cast<std::size_t>(reg)];
                if (!entry.valid || entry.defIndex >= static_cast<int>(i)) return false;
                out = entry.value;
                return true;
            };

            Constant a;
            Constant b;
            Constant folded;
            bool didFold = false;

            if (inst.opcode == Opcode::Negate || inst.opcode == Opcode::Not) {
                if (lookup(inst.src1, a)) didFold = foldUnary(inst.opcode, a, folded);
            } else if (lookup(inst.src1, a) && lookup(inst.src2, b)) {
                didFold = foldBinary(inst.opcode, a, b, folded);
            }

            if (didFold) {
                inst = Inst{};
                inst.opcode = Opcode::Constant;
                inst.dst = dst;
                inst.constant = std::move(folded);
                if (writes && dst >= 0 && dst < maxIndex &&
                    defCount[static_cast<std::size_t>(dst)] == 1) {
                    known[static_cast<std::size_t>(dst)] = Known{true, inst.constant, static_cast<int>(i)};
                }
                ++stats.constantsFolded;
                changed = true;
                continue;
            }
        }

        if (writes && dst >= 0 && dst < maxIndex) {
            known[static_cast<std::size_t>(dst)].valid = false;
        }
    }
    return changed;
}

bool propagateCopies(Function& fn, PassStats& stats) {
    const std::size_t n = fn.code.size();
    if (n == 0) return false;

    /* Basic-block leaders. */
    std::vector<char> leader(n, 0);
    leader[0] = 1;
    for (std::size_t i = 0; i < n; ++i) {
        const Opcode op = fn.code[i].opcode;
        const int target = fn.code[i].imm;
        if (op == Opcode::Jump || op == Opcode::JumpIfFalse || op == Opcode::JumpIfTrue ||
            op == Opcode::PushHandler) {
            if (target >= 0 && target < static_cast<int>(n)) leader[static_cast<std::size_t>(target)] = 1;
            if (i + 1 < n) leader[i + 1] = 1;
        } else if (op == Opcode::Return) {
            if (i + 1 < n) leader[i + 1] = 1;
        }
    }

    const int maxIndex = maxRegisterIndex(fn);
    std::vector<int> alias(static_cast<std::size_t>(maxIndex), -1);
    std::vector<int> slotValue(static_cast<std::size_t>(fn.localCount < 0 ? 0 : fn.localCount), -1);
    std::vector<char> drop(n, 0);
    bool changed = false;

    for (std::size_t i = 0; i < n; ++i) {
        if (leader[i]) std::fill(slotValue.begin(), slotValue.end(), -1);

        Inst& inst = fn.code[i];
        if (inst.opcode == Opcode::Store) {
            const int slot = inst.src2;
            if (slot >= 0 && slot < static_cast<int>(slotValue.size())) {
                slotValue[static_cast<std::size_t>(slot)] = inst.src1;
            }
            continue;
        }
        if (inst.opcode == Opcode::Load) {
            const int slot = inst.src1;
            if (slot < 0 || slot >= static_cast<int>(slotValue.size())) continue;
            const int source = slotValue[static_cast<std::size_t>(slot)];
            if (source < 0 || source == inst.dst) continue;
            if (inst.dst < 0 || inst.dst >= maxIndex) continue;
            alias[static_cast<std::size_t>(inst.dst)] = source;
            drop[i] = 1;
            ++stats.copiesPropagated;
            changed = true;
        }
    }

    if (!changed) return false;

    /* Resolve alias chains (bounded so a malformed graph cannot spin). */
    for (int reg = 0; reg < maxIndex; ++reg) {
        int current = alias[static_cast<std::size_t>(reg)];
        int guard = 0;
        while (current >= 0 && alias[static_cast<std::size_t>(current)] >= 0 && guard++ < maxIndex) {
            current = alias[static_cast<std::size_t>(current)];
        }
        alias[static_cast<std::size_t>(reg)] = current;
    }

    /* Apply aliases to every read operand. */
    for (Inst& inst : fn.code) {
        forEachReadOperand(inst, [&](auto& operand) {
            const int index = static_cast<int>(operand);
            if (index < 0 || index >= maxIndex) return;
            const int replacement = alias[static_cast<std::size_t>(index)];
            if (replacement >= 0 && replacement != index) operand = replacement;
        });
    }

    std::vector<char> keep(n, 1);
    for (std::size_t i = 0; i < n; ++i) keep[i] = drop[i] ? 0 : 1;
    rebuild(fn, keep);
    return true;
}

bool foldBranches(Function& fn, PassStats& stats) {
    const int maxIndex = maxRegisterIndex(fn);
    std::vector<Known> known(static_cast<std::size_t>(maxIndex));
    std::vector<int> defCount(static_cast<std::size_t>(maxIndex), 0);

    for (const Inst& inst : fn.code) {
        if (writesDst(inst.opcode) && inst.dst >= 0 && inst.dst < maxIndex) {
            ++defCount[static_cast<std::size_t>(inst.dst)];
        }
    }
    for (std::size_t i = 0; i < fn.code.size(); ++i) {
        const Inst& inst = fn.code[i];
        if (inst.opcode == Opcode::Constant && inst.dst >= 0 && inst.dst < maxIndex &&
            defCount[static_cast<std::size_t>(inst.dst)] == 1) {
            known[static_cast<std::size_t>(inst.dst)] =
                Known{true, inst.constant, static_cast<int>(i)};
        }
    }

    bool changed = false;
    for (std::size_t i = 0; i < fn.code.size(); ++i) {
        Inst& inst = fn.code[i];
        if (inst.opcode != Opcode::JumpIfFalse && inst.opcode != Opcode::JumpIfTrue) continue;
        const int cond = inst.src1;
        if (cond < 0 || cond >= maxIndex) continue;
        const Known& entry = known[static_cast<std::size_t>(cond)];
        if (!entry.valid || entry.defIndex >= static_cast<int>(i)) continue;

        const bool value = truthiness(entry.value);
        const bool taken = (inst.opcode == Opcode::JumpIfTrue) ? value : !value;
        const int target = inst.imm;

        inst = Inst{};
        inst.opcode = Opcode::Jump;
        /* Taken: branch to the real target. Not taken: jump to the next
           instruction, which jump threading then drops. */
        inst.imm = taken ? target : static_cast<int>(i) + 1;
        ++stats.branchesFolded;
        changed = true;
    }
    return changed;
}

bool threadJumps(Function& fn, PassStats& stats) {
    const std::size_t n = fn.code.size();
    std::vector<char> drop(n, 0);
    bool changed = false;

    for (std::size_t i = 0; i < n; ++i) {
        Inst& inst = fn.code[i];
        const bool isJump = inst.opcode == Opcode::Jump;
        const bool isCond = inst.opcode == Opcode::JumpIfFalse || inst.opcode == Opcode::JumpIfTrue;
        if (!isJump && !isCond) continue;

        int target = inst.imm;
        int guard = 0;
        while (target >= 0 && target < static_cast<int>(n) && guard++ < 256) {
            const Inst& landing = fn.code[static_cast<std::size_t>(target)];
            if (landing.opcode != Opcode::Jump) break;
            const int next = landing.imm;
            if (next == target) break;
            target = next;
        }
        if (target != inst.imm) {
            inst.imm = target;
            ++stats.jumpsThreaded;
            changed = true;
        }
        if (target == static_cast<int>(i) + 1) {
            drop[i] = 1;
            changed = true;
        }
    }

    if (changed) {
        std::vector<char> keep(n, 1);
        for (std::size_t i = 0; i < n; ++i) keep[i] = drop[i] ? 0 : 1;
        rebuild(fn, keep);
    }
    return changed;
}

bool eliminateDeadCode(Function& fn, PassStats& stats,
                       const std::unordered_set<int>* pureFunctions = nullptr) {
    bool changedAny = false;

    for (;;) {
        const int maxIndex = maxRegisterIndex(fn);
        std::vector<char> used(static_cast<std::size_t>(maxIndex), 0);
        for (Inst& inst : fn.code) {
            forEachReadOperand(inst, [&](auto& operand) {
                const int index = static_cast<int>(operand);
                if (index >= 0 && index < maxIndex) used[static_cast<std::size_t>(index)] = 1;
            });
        }

        std::vector<char> keep(fn.code.size(), 1);
        std::size_t removed = 0;
        for (std::size_t i = 0; i < fn.code.size(); ++i) {
            const Inst& inst = fn.code[i];
            if (!isPure(inst.opcode)) {
                /* Calls to #[pure] functions are also eliminable when unused. */
                if ((inst.opcode == Opcode::Call || inst.opcode == Opcode::CallClosure) &&
                    pureFunctions && pureFunctions->count(inst.imm)) {
                    if (inst.dst < 0 || inst.dst >= maxIndex ||
                        !used[static_cast<std::size_t>(inst.dst)]) {
                        keep[i] = 0;
                        ++removed;
                    }
                }
                continue;
            }
            if (inst.dst < 0) continue;
            if (inst.dst >= maxIndex) continue;
            if (used[static_cast<std::size_t>(inst.dst)]) continue;
            keep[i] = 0;
            ++removed;
        }
        if (removed == 0) break;

        stats.deadInstructions += removed;
        rebuild(fn, keep);
        changedAny = true;
    }
    return changedAny;
}

bool removeUnreachable(Function& fn, PassStats& stats) {
    const std::size_t n = fn.code.size();
    if (n == 0) return false;

    std::vector<char> reachable(n, 0);
    std::vector<int> work;
    work.reserve(n);
    reachable[0] = 1;
    work.push_back(0);

    auto push = [&](int target) {
        if (target < 0 || target >= static_cast<int>(n)) return;
        if (reachable[static_cast<std::size_t>(target)]) return;
        reachable[static_cast<std::size_t>(target)] = 1;
        work.push_back(target);
    };

    while (!work.empty()) {
        const int ip = work.back();
        work.pop_back();
        const Inst& inst = fn.code[static_cast<std::size_t>(ip)];
        switch (inst.opcode) {
        case Opcode::Jump:
            push(inst.imm);
            break;
        case Opcode::JumpIfFalse:
        case Opcode::JumpIfTrue:
            push(inst.imm);
            push(ip + 1);
            break;
        case Opcode::PushHandler:
            push(inst.imm);
            push(ip + 1);
            break;
        case Opcode::Return:
            break;
        default:
            push(ip + 1);
            break;
        }
    }

    std::size_t reachableCount = 0;
    for (const char flag : reachable) reachableCount += flag ? 1 : 0;
    if (reachableCount == n) return false;

    stats.unreachableRemoved += n - reachableCount;
    rebuild(fn, reachable);
    return true;
}

}  // namespace

PassStats optimizeFunction(Function& function, int maxIterations,
                           const std::unordered_set<int>* pureFunctions) {
    PassStats stats;
    stats.instructionsBefore = function.code.size();

    for (int iteration = 0; iteration < maxIterations; ++iteration) {
        ++stats.passes;
        bool changed = false;
        changed |= foldConstants(function, stats);
        changed |= propagateCopies(function, stats);
        changed |= foldBranches(function, stats);
        changed |= threadJumps(function, stats);
        changed |= eliminateDeadCode(function, stats, pureFunctions);
        changed |= removeUnreachable(function, stats);
        if (!changed) break;
    }

    stats.instructionsAfter = function.code.size();
    return stats;
}

PassStats optimizeModule(Module& module, int optLevel) {
    PassStats total;
    if (optLevel <= 0) {
        for (Function& function : module.functions) {
            total.instructionsBefore += function.code.size();
            total.instructionsAfter += function.code.size();
        }
        return total;
    }
    int maxIterations = (optLevel >= 2) ? 64 : 8;

    /* Collect indices of #[pure] functions so dead-code elimination can
       drop calls to them when their result is unused. */
    std::unordered_set<int> pureFunctions;
    for (int i = 0; i < static_cast<int>(module.functions.size()); ++i) {
        if (module.functions[static_cast<std::size_t>(i)].pure) {
            pureFunctions.insert(i);
        }
    }

    for (Function& function : module.functions) {
        const PassStats stats = optimizeFunction(function, maxIterations, &pureFunctions);
        total.instructionsBefore += stats.instructionsBefore;
        total.instructionsAfter += stats.instructionsAfter;
        total.constantsFolded += stats.constantsFolded;
        total.copiesPropagated += stats.copiesPropagated;
        total.deadInstructions += stats.deadInstructions;
        total.branchesFolded += stats.branchesFolded;
        total.jumpsThreaded += stats.jumpsThreaded;
        total.unreachableRemoved += stats.unreachableRemoved;
        total.passes += stats.passes;
    }
    return total;
}

bool verifyModule(const Module& module, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };

    if (module.mainIndex < 0 || module.mainIndex >= static_cast<int>(module.functions.size())) {
        return fail("main function index out of range");
    }

    for (const Function& fn : module.functions) {
        if (fn.paramCount < 0 || fn.localCount < 0) {
            return fail("function '" + fn.name + "' has a negative frame size");
        }
        const std::size_t n = fn.code.size();
        const int maxIndex = maxRegisterIndex(fn);

        for (std::size_t i = 0; i < n; ++i) {
            const Inst& inst = fn.code[i];
            const std::string where = "function '" + fn.name + "' at " + std::to_string(i) + ": ";

            if (inst.opcode == Opcode::Jump || inst.opcode == Opcode::JumpIfFalse ||
                inst.opcode == Opcode::JumpIfTrue || inst.opcode == Opcode::PushHandler) {
                if (inst.imm < 0 || inst.imm > static_cast<int>(n)) {
                    return fail(where + "jump target out of range");
                }
            }
            if (inst.opcode == Opcode::Call) {
                if (inst.imm < 0 || inst.imm >= static_cast<int>(module.functions.size())) {
                    return fail(where + "call target out of range");
                }
            }
            if (inst.opcode == Opcode::Closure) {
                if (inst.imm < 0 || inst.imm >= static_cast<int>(module.functions.size())) {
                    return fail(where + "closure target out of range");
                }
            }
            if (inst.opcode == Opcode::CallClosure) {
                if (inst.src1 < 0 || inst.src1 >= maxIndex) {
                    return fail(where + "callclosure source register out of range");
                }
            }
            if (inst.opcode == Opcode::Call || writesDst(inst.opcode)) {
                if (inst.dst >= maxIndex) return fail(where + "destination register out of range");
            }
            if (inst.opcode == Opcode::Load && (inst.src1 < 0 || inst.src1 >= fn.localCount)) {
                return fail(where + "load slot out of range");
            }
            if (inst.opcode == Opcode::Store && (inst.src2 < 0 || inst.src2 >= fn.localCount)) {
                return fail(where + "store slot out of range");
            }
            if (isPure(inst.opcode) && inst.opcode != Opcode::Constant) {
                forEachReadOperand(inst, [&](const auto& operand) {
                    if (static_cast<int>(operand) >= maxIndex) fail(where + "source register out of range");
                });
            }
        }
    }
    return true;
}

}  // namespace vyx::ir
