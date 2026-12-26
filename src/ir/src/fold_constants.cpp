#include "vyx/ir/passes_internal.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace vyx::ir {
namespace {

bool isFoldable(Opcode op) { return metaOf(op).foldable; }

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

}  // namespace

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

}  // namespace vyx::ir