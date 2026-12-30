#include "vyx/ir/lowering.hpp"

#include <unordered_map>
#include <utility>
#include <variant>

namespace vyx {
namespace {

int structFieldCountFor(const std::unordered_map<std::string, int>& counts,
                        const std::string& annotation) {
    std::string base = annotation;
    while (!base.empty() && base.back() == '?') base.pop_back();
    auto it = counts.find(base);
    if (it != counts.end()) return it->second;
    const std::size_t lt = base.find('<');
    if (lt != std::string::npos) {
        base = base.substr(0, lt);
        it = counts.find(base);
        if (it != counts.end()) return it->second;
    }
    return -1;
}

struct FunctionLowerer {
    ir::Function fn;
    int nextRegister = 0;
    int lastExprReg = -1;
    const std::unordered_set<std::string>* nativeFunctions = nullptr;
    std::string sourceFile;
    std::string currentFile;
    int currentLine = 0;
    int currentColumn = 0;

    struct LoopContext {
        std::vector<int> breakPatches;
        std::vector<int> continuePatches;
    };
    std::vector<LoopContext> loopStack;
    std::unordered_map<std::string, int> structFieldCounts;

    int fresh() { return nextRegister++; }

    struct LocationGuard {
        FunctionLowerer& owner;
        std::string file;
        int line;
        int column;

        LocationGuard(FunctionLowerer& o, const SourceLocation& location)
            : owner(o), file(o.currentFile), line(o.currentLine), column(o.currentColumn) {
            owner.currentFile = owner.sourceFile;
            owner.currentLine = location.line;
            owner.currentColumn = location.column;
        }

        ~LocationGuard() {
            owner.currentFile = file;
            owner.currentLine = line;
            owner.currentColumn = column;
        }
    };

    int addConstant(const ir::Constant& value) {
        fn.constants.push_back(value);
        return static_cast<int>(fn.constants.size()) - 1;
    }

    int emit(ir::Inst inst) {
        if (inst.line == 0) {
            inst.sourceFile = currentFile;
            inst.line = currentLine;
            inst.column = currentColumn;
        }
        fn.code.push_back(std::move(inst));
        return static_cast<int>(fn.code.size()) - 1;
    }

    int lowerExpr(const ast::BaseExpr& expr) {
        LocationGuard guard(*this, expr.location);
        if (const auto* literal = dynamic_cast<const ast::LiteralExpr*>(&expr)) {
            int dst = fresh();
            ir::Inst inst;
            inst.opcode = ir::Opcode::Constant;
            inst.dst = dst;
            inst.constant = std::visit([](auto&& v) -> ir::Constant { return v; }, literal->value);
            emit(inst);
            return dst;
        }
        if (const auto* ident = dynamic_cast<const ast::IdentifierExpr*>(&expr)) {
            int dst = fresh();
            ir::Inst inst;
            inst.dst = dst;
            if (!ident->resolvedFunctionName.empty()) {
                inst.opcode = ir::Opcode::Closure;
                inst.imm = ident->resolvedFunction >= 0 ? ident->resolvedFunction : 0;
                inst.name = ident->resolvedFunctionName;
            } else if (ident->resolvedSlot >= 0) {
                inst.opcode = ir::Opcode::Load;
                inst.src1 = ident->resolvedSlot;
            } else if (ident->resolvedUpvalueIndex >= 0) {
                inst.opcode = ir::Opcode::GetUpvalue;
                inst.src1 = ident->resolvedUpvalueIndex;
            } else {
                inst.opcode = ir::Opcode::Load;
                inst.src1 = 0;
            }
            emit(inst);
            return dst;
        }
        if (const auto* unary = dynamic_cast<const ast::UnaryExpr*>(&expr)) {
            int operand = lowerExpr(*unary->operand);
            int dst = fresh();
            ir::Inst inst;
            inst.opcode = unary->op == "!" ? ir::Opcode::Not : ir::Opcode::Negate;
            inst.dst = dst;
            inst.src1 = operand;
            emit(inst);
            return dst;
        }
        if (const auto* condExpr = dynamic_cast<const ast::ConditionalExpr*>(&expr)) {
            int condReg = lowerExpr(*condExpr->condition);
            int resultReg = fresh();
            ir::Inst jumpElse;
            jumpElse.opcode = ir::Opcode::JumpIfFalse;
            jumpElse.src1 = condReg;
            int elseJump = emit(jumpElse);
            int thenReg = lowerExpr(*condExpr->thenExpr);
            {
                ir::Inst move;
                move.opcode = ir::Opcode::Move;
                move.dst = resultReg;
                move.src1 = thenReg;
                emit(move);
            }
            ir::Inst jumpEnd;
            jumpEnd.opcode = ir::Opcode::Jump;
            int endJump = emit(jumpEnd);
            fn.code[static_cast<std::size_t>(elseJump)].imm =
                static_cast<int>(fn.code.size());
            int elseReg = lowerExpr(*condExpr->elseExpr);
            {
                ir::Inst move;
                move.opcode = ir::Opcode::Move;
                move.dst = resultReg;
                move.src1 = elseReg;
                emit(move);
            }
            fn.code[static_cast<std::size_t>(endJump)].imm =
                static_cast<int>(fn.code.size());
            return resultReg;
        }
        if (const auto* binary = dynamic_cast<const ast::BinaryExpr*>(&expr)) {
            if (binary->op == "&&" || binary->op == "||") {
                int left = lowerExpr(*binary->left);
                int resultReg = fresh();
                ir::Inst condJump;
                condJump.opcode = binary->op == "&&" ? ir::Opcode::JumpIfFalse
                                                      : ir::Opcode::JumpIfTrue;
                condJump.src1 = left;
                int altJump = emit(condJump);
                int right = lowerExpr(*binary->right);
                int rightBool = fresh();
                {
                    ir::Inst combine;
                    combine.opcode = binary->op == "&&" ? ir::Opcode::And : ir::Opcode::Or;
                    combine.dst = rightBool;
                    combine.src1 = right;
                    combine.src2 = right;
                    emit(combine);
                }
                {
                    ir::Inst move;
                    move.opcode = ir::Opcode::Move;
                    move.dst = resultReg;
                    move.src1 = rightBool;
                    emit(move);
                }
                ir::Inst jumpEnd;
                jumpEnd.opcode = ir::Opcode::Jump;
                int endJump = emit(jumpEnd);
                fn.code[static_cast<std::size_t>(altJump)].imm =
                    static_cast<int>(fn.code.size());
                int shortReg = fresh();
                {
                    ir::Inst init;
                    init.opcode = ir::Opcode::Constant;
                    init.dst = shortReg;
                    init.constant = (binary->op == "&&") ? false : true;
                    emit(init);
                }
                {
                    ir::Inst move;
                    move.opcode = ir::Opcode::Move;
                    move.dst = resultReg;
                    move.src1 = shortReg;
                    emit(move);
                }
                fn.code[static_cast<std::size_t>(endJump)].imm =
                    static_cast<int>(fn.code.size());
                return resultReg;
            }
            int left = lowerExpr(*binary->left);
            int right = lowerExpr(*binary->right);
            int dst = fresh();
            ir::Inst inst;
            inst.dst = dst;
            inst.src1 = left;
            inst.src2 = right;
            const std::string& op = binary->op;
            if (op == "+") inst.opcode = ir::Opcode::Add;
            else if (op == "-") inst.opcode = ir::Opcode::Sub;
            else if (op == "*") inst.opcode = ir::Opcode::Mul;
            else if (op == "/") inst.opcode = ir::Opcode::Div;
            else if (op == "%") inst.opcode = ir::Opcode::Mod;
            else if (op == "==") inst.opcode = ir::Opcode::Equal;
            else if (op == "!=") inst.opcode = ir::Opcode::NotEqual;
            else if (op == "<") inst.opcode = ir::Opcode::Less;
            else if (op == ">") inst.opcode = ir::Opcode::Greater;
            else if (op == "<=") inst.opcode = ir::Opcode::LessEqual;
            else if (op == ">=") inst.opcode = ir::Opcode::GreaterEqual;
            else if (op == "&&") inst.opcode = ir::Opcode::And;
            else if (op == "||") inst.opcode = ir::Opcode::Or;
            emit(inst);
            return dst;
        }
        if (const auto* call = dynamic_cast<const ast::CallExpr*>(&expr)) {
        if ((call->callee == "map" || call->callee == "filter" ||
             call->callee == "reduce" || call->callee == "every" ||
             call->callee == "some") &&
            call->resolvedFunction >= 0 && call->arguments.size() >= 2 &&
            call->auxIndexSlot >= 0) {
                const auto* fnIdent =
                    dynamic_cast<const ast::IdentifierExpr*>(call->arguments[1].get());
                const std::string fnName = fnIdent ? fnIdent->name : call->callee;
                const int fnIndex = call->resolvedFunction;
                int arrReg = lowerExpr(*call->arguments[0]);
                int lenReg = fresh();
                {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::ArrayLen;
                    inst.dst = lenReg;
                    inst.src1 = arrReg;
                    emit(inst);
                }
                auto constReg = [&](std::int64_t v) {
                    int r = fresh();
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Constant;
                    inst.dst = r;
                    inst.constant = v;
                    emit(inst);
                    return r;
                };
                auto loadSlot = [&](int slot) {
                    int r = fresh();
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Load;
                    inst.dst = r;
                    inst.src1 = slot;
                    emit(inst);
                    return r;
                };
                auto storeSlot = [&](int slot, int valueReg) {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Store;
                    inst.src1 = valueReg;
                    inst.src2 = slot;
                    emit(inst);
                };
                auto bumpSlot = [&](int slot) {
                    int current = loadSlot(slot);
                    int one = constReg(1);
                    int next = fresh();
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Add;
                    inst.dst = next;
                    inst.src1 = current;
                    inst.src2 = one;
                    emit(inst);
                    storeSlot(slot, next);
                };
                auto callFn = [&](std::vector<int> fnArgs) {
            int dst = fresh();
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Call;
                    inst.dst = dst;
                    inst.imm = fnIndex;
                    inst.name = fnName;
                    inst.args = fnArgs;
                    inst.src2 = static_cast<int>(fnArgs.size());
                    emit(inst);
                    return dst;
                };
                auto patchToEnd = [&](int jumpIdx) {
                    fn.code[static_cast<std::size_t>(jumpIdx)].imm =
                        static_cast<int>(fn.code.size());
                };

                storeSlot(call->auxIndexSlot, constReg(0));

                if (call->callee == "reduce") {
                    storeSlot(call->auxAccSlot, lowerExpr(*call->arguments[2]));
                    int loopStart = static_cast<int>(fn.code.size());
                    int indexReg = loadSlot(call->auxIndexSlot);
                    int condReg = fresh();
                    {
                        ir::Inst inst;
                        inst.opcode = ir::Opcode::Less;
                        inst.dst = condReg;
                        inst.src1 = indexReg;
                        inst.src2 = lenReg;
                        emit(inst);
                    }
                    ir::Inst jump;
                    jump.opcode = ir::Opcode::JumpIfFalse;
                    jump.src1 = condReg;
                    int exitJump = emit(jump);
                    int elemReg = fresh();
                    {
                        ir::Inst inst;
                        inst.opcode = ir::Opcode::ArrayGet;
                        inst.dst = elemReg;
                        inst.src1 = arrReg;
                        inst.src2 = indexReg;
                        emit(inst);
                    }
                    int accReg = loadSlot(call->auxAccSlot);
                    int nextAcc = callFn({accReg, elemReg});
                    storeSlot(call->auxAccSlot, nextAcc);
                    bumpSlot(call->auxIndexSlot);
                    ir::Inst back;
                    back.opcode = ir::Opcode::Jump;
                    back.imm = loopStart;
                    emit(back);
                    patchToEnd(exitJump);
                    return loadSlot(call->auxAccSlot);
                }

                if (call->callee == "every" || call->callee == "some") {
                    const bool identity = call->callee == "every";
                    int resultReg = fresh();
                    {
                        ir::Inst inst;
                        inst.opcode = ir::Opcode::Constant;
                        inst.dst = resultReg;
                        inst.constant = identity;
                        emit(inst);
                    }
                    int loopStart = static_cast<int>(fn.code.size());
                    int indexReg = loadSlot(call->auxIndexSlot);
                    int condReg = fresh();
                    {
                        ir::Inst inst;
                        inst.opcode = ir::Opcode::Less;
                        inst.dst = condReg;
                        inst.src1 = indexReg;
                        inst.src2 = lenReg;
                        emit(inst);
                    }
                    ir::Inst exitJumpInst;
                    exitJumpInst.opcode = ir::Opcode::JumpIfFalse;
                    exitJumpInst.src1 = condReg;
                    int exitJump = emit(exitJumpInst);
                    int elemReg = fresh();
                    {
                        ir::Inst inst;
                        inst.opcode = ir::Opcode::ArrayGet;
                        inst.dst = elemReg;
                        inst.src1 = arrReg;
                        inst.src2 = indexReg;
                        emit(inst);
                    }
                    int keepReg = callFn({elemReg});
                    ir::Inst earlyExit;
                    earlyExit.src1 = keepReg;
                    earlyExit.opcode = identity ? ir::Opcode::JumpIfFalse : ir::Opcode::JumpIfTrue;
                    int earlyExitJump = emit(earlyExit);
                    bumpSlot(call->auxIndexSlot);
                    ir::Inst back;
                    back.opcode = ir::Opcode::Jump;
                    back.imm = loopStart;
                    emit(back);
                    patchToEnd(earlyExitJump);

                    ir::Inst constInst;
                    constInst.opcode = ir::Opcode::Constant;
                    constInst.dst = resultReg;
                    constInst.constant = !identity;
                    emit(constInst);
                    patchToEnd(exitJump);
                    return resultReg;
                }

                int resultReg = fresh();
                {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::NewArray;
                    inst.dst = resultReg;
                    inst.src1 = lenReg;
                    emit(inst);
                }
                if (call->callee == "filter") storeSlot(call->auxAccSlot, constReg(0));
                int loopStart = static_cast<int>(fn.code.size());
                int indexReg = loadSlot(call->auxIndexSlot);
                int condReg = fresh();
                {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Less;
                    inst.dst = condReg;
                    inst.src1 = indexReg;
                    inst.src2 = lenReg;
                    emit(inst);
                }
                ir::Inst exitJumpInst;
                exitJumpInst.opcode = ir::Opcode::JumpIfFalse;
                exitJumpInst.src1 = condReg;
                int exitJump = emit(exitJumpInst);
                int elemReg = fresh();
                {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::ArrayGet;
                    inst.dst = elemReg;
                    inst.src1 = arrReg;
                    inst.src2 = indexReg;
                    emit(inst);
                }
                if (call->callee == "map") {
                    int mappedReg = callFn({elemReg});
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::ArraySet;
                    inst.src1 = resultReg;
                    inst.src2 = indexReg;
                    inst.dst = mappedReg;
                    emit(inst);
                } else {
                    int keepReg = callFn({elemReg});
                    ir::Inst jump;
                    jump.opcode = ir::Opcode::JumpIfFalse;
                    jump.src1 = keepReg;
                    int skipJump = emit(jump);
                    int countReg = loadSlot(call->auxAccSlot);
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::ArraySet;
                    inst.src1 = resultReg;
                    inst.src2 = countReg;
                    inst.dst = elemReg;
                    emit(inst);
                    bumpSlot(call->auxAccSlot);
                    patchToEnd(skipJump);
                }
                bumpSlot(call->auxIndexSlot);
                ir::Inst back;
                back.opcode = ir::Opcode::Jump;
                back.imm = loopStart;
                emit(back);
                patchToEnd(exitJump);

                if (call->callee == "filter") {
                    int countReg = loadSlot(call->auxAccSlot);
                    int sliceReg = fresh();
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::ArraySlice;
                    inst.dst = sliceReg;
                    inst.src1 = resultReg;
                    inst.src2 = countReg;
                    emit(inst);
                    return sliceReg;
                }
                return resultReg;
            }
            std::vector<int> args;
            for (const auto& arg : call->arguments) args.push_back(lowerExpr(*arg));
            if (call->callee == "print" && call->resolvedFunction < 0) {
                for (int arg : args) {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Print;
                    inst.src1 = arg;
                    emit(inst);
                }
                int dst = fresh();
                ir::Inst nilInst;
                nilInst.opcode = ir::Opcode::Constant;
                nilInst.dst = dst;
                nilInst.constant = std::monostate{};
                emit(nilInst);
                return dst;
            }
            if (call->callee == "exit" && call->resolvedFunction < 0) {
                ir::Inst inst;
                inst.opcode = ir::Opcode::Exit;
                inst.src1 = args.empty() ? -1 : args[0];
                emit(inst);
                int dst = fresh();
                ir::Inst nilInst;
                nilInst.opcode = ir::Opcode::Constant;
                nilInst.dst = dst;
                nilInst.constant = std::monostate{};
                emit(nilInst);
                return dst;
            }
            if (call->callee == "newArray" && call->resolvedFunction < 0) {
                int dst = fresh();
                ir::Inst inst;
                inst.opcode = ir::Opcode::NewArray;
                inst.dst = dst;
                inst.src1 = args.empty() ? -1 : args[0];
                emit(inst);
                return dst;
            }
            if (call->resolvedFunction < 0 &&
                (call->callee == "readFile" || call->callee == "writeFile")) {
                int dst = fresh();
                ir::Inst inst;
                inst.dst = dst;
                inst.src1 = args.empty() ? -1 : args[0];
                inst.src2 = args.size() > 1 ? args[1] : -1;
                inst.opcode =
                    call->callee == "readFile" ? ir::Opcode::ReadFile : ir::Opcode::WriteFile;
                emit(inst);
                return dst;
            }
            if (call->resolvedFunction < 0 &&
                (call->callee == "readLine" || call->callee == "readInt" ||
                 call->callee == "readDouble")) {
                int dst = fresh();
                ir::Inst inst;
                inst.dst = dst;
                if (call->callee == "readLine") inst.opcode = ir::Opcode::ReadLine;
                else if (call->callee == "readInt") inst.opcode = ir::Opcode::ReadInt;
                else inst.opcode = ir::Opcode::ReadDouble;
                emit(inst);
                return dst;
            }
            if (call->resolvedFunction < 0 &&
                (call->callee == "strLen" || call->callee == "strCharAt" ||
                 call->callee == "strSubstr" || call->callee == "strContains" ||
                 call->callee == "strIndexOf" || call->callee == "strSplit")) {
                int dst = fresh();
                ir::Inst inst;
                inst.dst = dst;
                inst.src1 = args.empty() ? -1 : args[0];
                inst.src2 = args.size() > 1 ? args[1] : -1;
                inst.args = args;
                if (call->callee == "strLen") inst.opcode = ir::Opcode::StrLen;
                else if (call->callee == "strCharAt") inst.opcode = ir::Opcode::StrCharAt;
                else if (call->callee == "strSubstr") inst.opcode = ir::Opcode::StrSubstr;
                else if (call->callee == "strContains") inst.opcode = ir::Opcode::StrContains;
                else if (call->callee == "strIndexOf") inst.opcode = ir::Opcode::StrIndexOf;
                else inst.opcode = ir::Opcode::StrSplit;
                emit(inst);
                return dst;
            }
            if (call->callee == "len" && call->resolvedFunction < 0) {
                int dst = fresh();
                ir::Inst inst;
                if (call->resolvedFunction == -3) inst.opcode = ir::Opcode::StrLen;
                else if (call->resolvedFunction == -4) inst.opcode = ir::Opcode::DictLen;
                else inst.opcode = ir::Opcode::ArrayLen;
                inst.dst = dst;
                inst.src1 = args.empty() ? -1 : args[0];
                emit(inst);
                return dst;
            }
            if (call->resolvedFunction < 0 &&
                (call->callee == "dict" || call->callee == "dictGet" ||
                 call->callee == "dictHas" || call->callee == "dictLen" ||
                 call->callee == "dictKeys")) {
                int dst = fresh();
                ir::Inst inst;
                inst.dst = dst;
                inst.src1 = args.empty() ? -1 : args[0];
                inst.src2 = args.size() > 1 ? args[1] : -1;
                if (call->callee == "dict") inst.opcode = ir::Opcode::DictNew;
                else if (call->callee == "dictGet") inst.opcode = ir::Opcode::DictGet;
                else if (call->callee == "dictHas") inst.opcode = ir::Opcode::DictHas;
                else if (call->callee == "dictLen") inst.opcode = ir::Opcode::DictLen;
                else inst.opcode = ir::Opcode::DictKeys;
                inst.elemType = call->resolvedElemType;
                emit(inst);
                return dst;
            }
            if (call->callee == "chan" || call->callee == "chanSend" ||
                call->callee == "chanRecv" || call->callee == "chanClose") {
                /* ChanSend and ChanClose have no destination register.
                   ChanNew and ChanRecv do.  Allocate dst only for the latter. */
                if (call->callee == "chanSend") {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::ChanSend;
                    inst.dst = -1;
                    inst.src1 = args.empty() ? -1 : args[0];
                    inst.src2 = args.size() > 1 ? args[1] : -1;
                    emit(inst);
                    return -1;
                }
                if (call->callee == "chanClose") {
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::ChanClose;
                    inst.dst = -1;
                    inst.src1 = args.empty() ? -1 : args[0];
                    emit(inst);
                    return -1;
                }
                int dst = fresh();
                ir::Inst inst;
                inst.dst = dst;
                if (call->callee == "chan") {
                    inst.opcode = ir::Opcode::ChanNew;
                    inst.src1 = args.empty() ? -1 : args[0];
                } else {
                    inst.opcode = ir::Opcode::ChanRecv;
                    inst.src1 = args.empty() ? -1 : args[0];
                }
                emit(inst);
                return dst;
            }
            int dst = fresh();
            ir::Inst inst;
            inst.dst = dst;
            inst.src2 = static_cast<int>(args.size());
            inst.name = call->resolvedName.empty() ? call->callee : call->resolvedName;
            inst.args = args;

            if (nativeFunctions && nativeFunctions->contains(call->callee)) {
                inst.opcode = ir::Opcode::CallNative;
                inst.src1 = addConstant(call->callee);
            } else if (call->resolvedFunction >= 0) {
                inst.opcode = ir::Opcode::Call;
                inst.imm = call->resolvedFunction;
            } else {
                /* Closure call: load the closure value from its variable slot. */
                int calleeReg = fresh();
                {
                    ir::Inst loadInst;
                    loadInst.opcode = ir::Opcode::Load;
                    loadInst.dst = calleeReg;
                    loadInst.src1 = call->calleeSlot >= 0 ? call->calleeSlot : 0;
                    emit(loadInst);
                }
                inst.opcode = ir::Opcode::CallClosure;
                inst.src1 = calleeReg;
            }
            emit(inst);
            return dst;
        }
        if (const auto* fn = dynamic_cast<const ast::FnExpr*>(&expr)) {
            int dst = fresh();
            ir::Inst inst;
            inst.opcode = ir::Opcode::Closure;
            inst.dst = dst;
            inst.imm = fn->resolvedFunction;
            emit(inst);
            return dst;
        }
        if (const auto* fieldAccess = dynamic_cast<const ast::FieldAccessExpr*>(&expr)) {
            if (fieldAccess->isEnumAccess) {
                int dst = fresh();
                ir::Inst inst;
                inst.opcode = ir::Opcode::Constant;
                inst.dst = dst;
                inst.constant = static_cast<std::int64_t>(fieldAccess->resolvedFieldIndex);
                emit(inst);
                return dst;
            }
            int objectReg = lowerExpr(*fieldAccess->object);
            int dst = fresh();
            ir::Inst inst;
            inst.opcode = ir::Opcode::GetField;
            inst.elemType = fieldAccess->resolvedElemType;
            inst.dst = dst;
            inst.src1 = objectReg;
            inst.imm = fieldAccess->resolvedFieldIndex;
            emit(inst);
            return dst;
        }
        if (const auto* arrayLit = dynamic_cast<const ast::ArrayLiteralExpr*>(&expr)) {
            int countReg = fresh();
            ir::Inst countInst;
            countInst.opcode = ir::Opcode::Constant;
            countInst.dst = countReg;
            countInst.constant = static_cast<std::int64_t>(arrayLit->elements.size());
            emit(countInst);
            int dst = fresh();
            ir::Inst newInst;
            newInst.opcode = ir::Opcode::NewArray;
            newInst.dst = dst;
            newInst.src1 = countReg;
            emit(newInst);
            for (std::size_t i = 0; i < arrayLit->elements.size(); ++i) {
                int elemReg = lowerExpr(*arrayLit->elements[i]);
                int idxReg = fresh();
                ir::Inst idxInst;
                idxInst.opcode = ir::Opcode::Constant;
                idxInst.dst = idxReg;
                idxInst.constant = static_cast<std::int64_t>(i);
                emit(idxInst);
                ir::Inst setInst;
                setInst.opcode = ir::Opcode::ArraySet;
                setInst.src1 = dst;
                setInst.src2 = idxReg;
                setInst.dst = elemReg;
                emit(setInst);
            }
            return dst;
        }
        if (const auto* dictLit = dynamic_cast<const ast::DictLiteralExpr*>(&expr)) {
            int dst = fresh();
            ir::Inst newInst;
            newInst.opcode = ir::Opcode::DictNew;
            newInst.dst = dst;
            emit(newInst);
            for (auto& [key, value] : dictLit->entries) {
                int keyReg = lowerExpr(*key);
                int valueReg = lowerExpr(*value);
                ir::Inst setInst;
                setInst.opcode = ir::Opcode::DictSet;
                setInst.src1 = dst;
                setInst.src2 = keyReg;
                setInst.dst = valueReg;
                emit(setInst);
            }
            return dst;
        }
        if (const auto* indexExpr = dynamic_cast<const ast::ArrayIndexExpr*>(&expr)) {
            int objectReg = lowerExpr(*indexExpr->object);
            int indexReg = lowerExpr(*indexExpr->index);
            int dst = fresh();
            ir::Inst inst;
            inst.opcode = indexExpr->isDict ? ir::Opcode::DictGet
                            : indexExpr->isStringIndex
                                  ? ir::Opcode::StrCharAt
                                  : ir::Opcode::ArrayGet;
            inst.elemType = indexExpr->resolvedElemType;
            inst.dst = dst;
            inst.src1 = objectReg;
            inst.src2 = indexReg;
            emit(inst);
            return dst;
        }
        int dst = fresh();
        ir::Inst inst;
        inst.opcode = ir::Opcode::Constant;
        inst.dst = dst;
        emit(inst);
        return dst;
    }

    void storeBack(const ast::BaseExpr& target, int valueReg) {
        if (const auto* ident = dynamic_cast<const ast::IdentifierExpr*>(&target)) {
            if (ident->resolvedSlot >= 0) {
                ir::Inst store;
                store.opcode = ir::Opcode::Store;
                store.src1 = valueReg;
                store.src2 = ident->resolvedSlot;
                emit(store);
            }
            return;
        }
        if (const auto* field = dynamic_cast<const ast::FieldAccessExpr*>(&target)) {
            int parentReg = lowerExpr(*field->object);
            ir::Inst inst;
            inst.opcode = ir::Opcode::SetField;
            inst.src1 = parentReg;
            inst.imm = field->resolvedFieldIndex;
            inst.dst = valueReg;
            emit(inst);
            storeBack(*field->object, parentReg);
            return;
        }
        if (const auto* index = dynamic_cast<const ast::ArrayIndexExpr*>(&target)) {
            int parentReg = lowerExpr(*index->object);
            int idxReg = lowerExpr(*index->index);
            ir::Inst inst;
            inst.opcode = ir::Opcode::ArraySet;
            inst.src1 = parentReg;
            inst.src2 = idxReg;
            inst.dst = valueReg;
            emit(inst);
            storeBack(*index->object, parentReg);
        }
    }

    void lowerStmt(const ast::BaseStmt& stmt) {
        LocationGuard guard(*this, stmt.location);
        if (const auto* letStmt = dynamic_cast<const ast::LetStmt*>(&stmt)) {
            int value;
            if (letStmt->initializer) {
                value = lowerExpr(*letStmt->initializer);
            } else {
                const int fieldCount = letStmt->annotation
                    ? structFieldCountFor(structFieldCounts, *letStmt->annotation) : -1;
                if (fieldCount >= 0) {
                    int countReg = fresh();
                    ir::Inst countInst;
                    countInst.opcode = ir::Opcode::Constant;
                    countInst.dst = countReg;
                    countInst.constant = static_cast<std::int64_t>(fieldCount);
                    emit(countInst);
                    value = fresh();
                    ir::Inst newInst;
                    newInst.opcode = ir::Opcode::NewStruct;
                    newInst.dst = value;
                    newInst.src1 = countReg;
                    emit(newInst);
                } else {
                    value = fresh();
                    ir::Inst inst;
                    inst.opcode = ir::Opcode::Constant;
                    inst.dst = value;
                    emit(inst);
                }
            }
            ir::Inst inst;
            inst.opcode = ir::Opcode::Store;
            inst.src1 = value;
            inst.src2 = letStmt->slot;
            emit(inst);
            return;
        }
        if (const auto* assign = dynamic_cast<const ast::AssignStmt*>(&stmt)) {
            int value = lowerExpr(*assign->value);
            ir::Inst inst;
            if (assign->resolvedUpvalueIndex >= 0) {
                inst.opcode = ir::Opcode::SetUpvalue;
                inst.src1 = assign->resolvedUpvalueIndex;
                inst.src2 = value;
            } else {
                inst.opcode = ir::Opcode::Store;
                inst.src1 = value;
                inst.src2 = assign->resolvedSlot;
            }
            emit(inst);
            return;
        }
        if (const auto* fieldAssign = dynamic_cast<const ast::FieldAssignStmt*>(&stmt)) {
            int objectReg = lowerExpr(*fieldAssign->object);
            int valueReg = lowerExpr(*fieldAssign->value);
            ir::Inst inst;
            inst.opcode = ir::Opcode::SetField;
            inst.src1 = objectReg;
            inst.imm = fieldAssign->resolvedFieldIndex;
            inst.dst = valueReg;
            emit(inst);
            storeBack(*fieldAssign->object, objectReg);
            return;
        }
        if (const auto* arrayAssign = dynamic_cast<const ast::ArrayAssignStmt*>(&stmt)) {
            int objectReg = lowerExpr(*arrayAssign->object);
            int indexReg = lowerExpr(*arrayAssign->index);
            int valueReg = lowerExpr(*arrayAssign->value);
            ir::Inst inst;
            inst.opcode = arrayAssign->isDict ? ir::Opcode::DictSet : ir::Opcode::ArraySet;
            inst.src1 = objectReg;
            inst.src2 = indexReg;
            inst.dst = valueReg;
            emit(inst);
            storeBack(*arrayAssign->object, objectReg);
            return;
        }
        if (const auto* tryStmt = dynamic_cast<const ast::TryStmt*>(&stmt)) {
            ir::Inst push;
            push.opcode = ir::Opcode::PushHandler;
            int pushIdx = emit(push);
            lowerBlock(*tryStmt->tryBody);
            ir::Inst pop;
            pop.opcode = ir::Opcode::PopHandler;
            emit(pop);
            ir::Inst jump;
            jump.opcode = ir::Opcode::Jump;
            int jumpIdx = emit(jump);
            fn.code[static_cast<std::size_t>(pushIdx)].imm =
                static_cast<int>(fn.code.size());
            if (tryStmt->errorSlot >= 0) {
                int errReg = fresh();
                ir::Inst load;
                load.opcode = ir::Opcode::LoadError;
                load.dst = errReg;
                emit(load);
                ir::Inst store;
                store.opcode = ir::Opcode::Store;
                store.src1 = errReg;
                store.src2 = tryStmt->errorSlot;
                emit(store);
            }
            lowerBlock(*tryStmt->catchBody);
            fn.code[static_cast<std::size_t>(jumpIdx)].imm =
                static_cast<int>(fn.code.size());
            return;
        }
        if (const auto* structDecl = dynamic_cast<const ast::StructDecl*>(&stmt)) {
            // Struct declarations are compile-time only; no IR emitted.
            (void)structDecl;
            return;
        }
        if (const auto* enumDecl = dynamic_cast<const ast::EnumDecl*>(&stmt)) {
            // Enum declarations are compile-time only; no IR emitted.
            (void)enumDecl;
            return;
        }
        if (const auto* ret = dynamic_cast<const ast::ReturnStmt*>(&stmt)) {
            int value = ret->value ? lowerExpr(*ret->value) : -1;
            ir::Inst inst;
            inst.opcode = ir::Opcode::Return;
            inst.src1 = value;
            emit(inst);
            return;
        }
        if (const auto* exprStmt = dynamic_cast<const ast::ExprStmt*>(&stmt)) {
            lastExprReg = lowerExpr(*exprStmt->expression);
            return;
        }
        if (const auto* ifStmt = dynamic_cast<const ast::IfStmt*>(&stmt)) {
            int cond = lowerExpr(*ifStmt->condition);
            ir::Inst jumpFalse;
            jumpFalse.opcode = ir::Opcode::JumpIfFalse;
            jumpFalse.src1 = cond;
            int falseJump = emit(jumpFalse);
            if (ifStmt->thenBranch) lowerBlock(*ifStmt->thenBranch);
            if (ifStmt->elseBranch) {
                ir::Inst jump;
                jump.opcode = ir::Opcode::Jump;
                int endJump = emit(jump);
                fn.code[static_cast<std::size_t>(falseJump)].imm = static_cast<int>(fn.code.size());
                lowerBlock(*ifStmt->elseBranch);
                fn.code[static_cast<std::size_t>(endJump)].imm = static_cast<int>(fn.code.size());
            } else {
                fn.code[static_cast<std::size_t>(falseJump)].imm = static_cast<int>(fn.code.size());
            }
            return;
        }
        if (const auto* whileStmt = dynamic_cast<const ast::WhileStmt*>(&stmt)) {
            loopStack.push_back(LoopContext{});
            int condStart = static_cast<int>(fn.code.size());
            int cond = lowerExpr(*whileStmt->condition);
            ir::Inst jumpFalse;
            jumpFalse.opcode = ir::Opcode::JumpIfFalse;
            jumpFalse.src1 = cond;
            int breakJumpIdx = emit(jumpFalse);
            lowerBlock(*whileStmt->body);
            ir::Inst jumpBack;
            jumpBack.opcode = ir::Opcode::Jump;
            jumpBack.imm = condStart;
            emit(jumpBack);
            int breakTarget = static_cast<int>(fn.code.size());
            fn.code[static_cast<std::size_t>(breakJumpIdx)].imm = breakTarget;
            for (int idx : loopStack.back().breakPatches) fn.code[static_cast<std::size_t>(idx)].imm = breakTarget;
            for (int idx : loopStack.back().continuePatches) fn.code[static_cast<std::size_t>(idx)].imm = condStart;
            loopStack.pop_back();
            return;
        }
        if (const auto* doWhileStmt = dynamic_cast<const ast::DoWhileStmt*>(&stmt)) {
            loopStack.push_back(LoopContext{});
            int bodyStart = static_cast<int>(fn.code.size());
            lowerBlock(*doWhileStmt->body);
            int condStart = static_cast<int>(fn.code.size());
            int cond = lowerExpr(*doWhileStmt->condition);
            ir::Inst jumpFalse;
            jumpFalse.opcode = ir::Opcode::JumpIfFalse;
            jumpFalse.src1 = cond;
            int breakJumpIdx = emit(jumpFalse);
            ir::Inst jumpBack;
            jumpBack.opcode = ir::Opcode::Jump;
            jumpBack.imm = bodyStart;
            emit(jumpBack);
            int breakTarget = static_cast<int>(fn.code.size());
            fn.code[static_cast<std::size_t>(breakJumpIdx)].imm = breakTarget;
            for (int idx : loopStack.back().breakPatches) fn.code[static_cast<std::size_t>(idx)].imm = breakTarget;
            for (int idx : loopStack.back().continuePatches) fn.code[static_cast<std::size_t>(idx)].imm = condStart;
            loopStack.pop_back();
            return;
        }
        if (const auto* forIn = dynamic_cast<const ast::ForInStmt*>(&stmt)) {
            int iterReg = lowerExpr(*forIn->iterable);
            if (forIn->iterKind == 2) {
                int keysReg = fresh();
                ir::Inst keys;
                keys.opcode = ir::Opcode::DictKeys;
                keys.dst = keysReg;
                keys.src1 = iterReg;
                emit(keys);
                iterReg = keysReg;
            }
            int lenReg = fresh();
            {
                ir::Inst inst;
                inst.opcode =
                    forIn->iterKind == 1 ? ir::Opcode::StrLen : ir::Opcode::ArrayLen;
                inst.dst = lenReg;
                inst.src1 = iterReg;
                emit(inst);
            }
            auto constReg = [&](std::int64_t v) {
                int r = fresh();
                ir::Inst inst;
                inst.opcode = ir::Opcode::Constant;
                inst.dst = r;
                inst.constant = v;
                emit(inst);
                return r;
            };
            auto loadSlot = [&](int slot) {
                int r = fresh();
                ir::Inst inst;
                inst.opcode = ir::Opcode::Load;
                inst.dst = r;
                inst.src1 = slot;
                emit(inst);
                return r;
            };
            auto storeSlot = [&](int slot, int valueReg) {
                ir::Inst inst;
                inst.opcode = ir::Opcode::Store;
                inst.src1 = valueReg;
                inst.src2 = slot;
                emit(inst);
            };
            storeSlot(forIn->indexSlot, constReg(0));
            int loopStart = static_cast<int>(fn.code.size());
            int indexReg = loadSlot(forIn->indexSlot);
            int condReg = fresh();
            {
                ir::Inst inst;
                inst.opcode = ir::Opcode::Less;
                inst.dst = condReg;
                inst.src1 = indexReg;
                inst.src2 = lenReg;
                emit(inst);
            }
            ir::Inst jump;
            jump.opcode = ir::Opcode::JumpIfFalse;
            jump.src1 = condReg;
            int exitJump = emit(jump);
            int elemReg = fresh();
            {
                ir::Inst inst;
                inst.opcode =
                    forIn->iterKind == 1 ? ir::Opcode::StrCharAt : ir::Opcode::ArrayGet;
                inst.dst = elemReg;
                inst.src1 = iterReg;
                inst.src2 = indexReg;
                inst.elemType = forIn->elemType;
                emit(inst);
            }
            storeSlot(forIn->valueSlot, elemReg);
            lowerBlock(*forIn->body);
            int nextReg = fresh();
            {
                ir::Inst inst;
                inst.opcode = ir::Opcode::Add;
                inst.dst = nextReg;
                inst.src1 = indexReg;
                inst.src2 = constReg(1);
                emit(inst);
            }
            storeSlot(forIn->indexSlot, nextReg);
            ir::Inst back;
            back.opcode = ir::Opcode::Jump;
            back.imm = loopStart;
            emit(back);
            fn.code[static_cast<std::size_t>(exitJump)].imm =
                static_cast<int>(fn.code.size());
            return;
        }
        if (const auto* forStmt = dynamic_cast<const ast::ForStmt*>(&stmt)) {
            loopStack.push_back(LoopContext{});
            if (forStmt->init) lowerStmt(*forStmt->init);
            int condStart = static_cast<int>(fn.code.size());
            int breakJumpIdx = -1;
            if (forStmt->condition) {
                int cond = lowerExpr(*forStmt->condition);
                ir::Inst jumpFalse;
                jumpFalse.opcode = ir::Opcode::JumpIfFalse;
                jumpFalse.src1 = cond;
                breakJumpIdx = emit(jumpFalse);
            }
            lowerBlock(*forStmt->body);
            int continueTarget = static_cast<int>(fn.code.size());
            if (forStmt->update) lowerStmt(*forStmt->update);
            ir::Inst jumpBack;
            jumpBack.opcode = ir::Opcode::Jump;
            jumpBack.imm = condStart;
            emit(jumpBack);
            int breakTarget = static_cast<int>(fn.code.size());
            if (breakJumpIdx >= 0) fn.code[static_cast<std::size_t>(breakJumpIdx)].imm = breakTarget;
            for (int idx : loopStack.back().breakPatches) fn.code[static_cast<std::size_t>(idx)].imm = breakTarget;
            for (int idx : loopStack.back().continuePatches) fn.code[static_cast<std::size_t>(idx)].imm = continueTarget;
            loopStack.pop_back();
            return;
        }
        if (const auto* brk = dynamic_cast<const ast::BreakStmt*>(&stmt)) {
            ir::Inst inst;
            inst.opcode = ir::Opcode::Jump;
            inst.imm = -1;
            int idx = emit(inst);
            loopStack.back().breakPatches.push_back(idx);
            return;
        }
        if (const auto* cont = dynamic_cast<const ast::ContinueStmt*>(&stmt)) {
            ir::Inst inst;
            inst.opcode = ir::Opcode::Jump;
            inst.imm = -1;
            int idx = emit(inst);
            loopStack.back().continuePatches.push_back(idx);
            return;
        }
        if (const auto* spawn = dynamic_cast<const ast::SpawnStmt*>(&stmt)) {
            if (const auto* call = dynamic_cast<const ast::CallExpr*>(spawn->call.get())) {
                std::vector<int> argRegs;
                for (const auto& arg : call->arguments) argRegs.push_back(lowerExpr(*arg));
                int dst = fresh();
                ir::Inst inst;
                inst.opcode = ir::Opcode::Spawn;
                inst.dst = dst;
                inst.args = argRegs;
                if (call->resolvedFunction >= 0) {
                    inst.imm = call->resolvedFunction;
                } else {
                    /* Closure spawn: load the closure into a temp register and
                       spawn it. The VM Spawn opcode takes a function index, so
                       closure spawns are not supported yet. */
                    (void)call;
                    inst.opcode = ir::Opcode::Spawn;
                    inst.imm = -1;
                }
                emit(inst);
                return;
            }
            return;
        }
        if (const auto* yieldStmt = dynamic_cast<const ast::YieldStmt*>(&stmt)) {
            (void)yieldStmt;
            ir::Inst inst;
            inst.opcode = ir::Opcode::Yield;
            emit(inst);
            return;
        }
        if (const auto* block = dynamic_cast<const ast::BlockStmt*>(&stmt)) {
            lowerBlock(*block);
            return;
        }
    }

    int lowerBlock(const ast::BlockStmt& block) {
        int lastValue = -1;
        for (const auto& stmt : block.statements) {
            if (const auto* es = dynamic_cast<const ast::ExprStmt*>(stmt.get())) {
                lastValue = lowerExpr(*es->expression);
            } else {
                lowerStmt(*stmt);
            }
        }
        return lastValue;
    }
};

}

ir::Module lowerToIr(const ast::Module& module) {
    return lowerToIr(module, {}, nullptr);
}

ir::Module lowerToIr(const ast::Module& module,
                     const std::unordered_set<std::string>& nativeFunctions,
                     int* lastExprReg,
                     const std::string& sourceFile) {
    ir::Module irModule;

    // Collect struct field counts from module-level struct declarations.
    std::unordered_map<std::string, int> structFieldCounts;
    for (const auto& stmt : module.statements) {
        if (const auto* structDecl = dynamic_cast<const ast::StructDecl*>(stmt.get())) {
            structFieldCounts[structDecl->name] = static_cast<int>(structDecl->fields.size());
        }
    }

    for (const ast::FunctionDecl& decl : module.functions) {
        FunctionLowerer lowerer;
        lowerer.nativeFunctions = &nativeFunctions;
        lowerer.sourceFile = sourceFile;
        lowerer.structFieldCounts = structFieldCounts;
        lowerer.fn.name = decl.name;
        lowerer.fn.paramCount = static_cast<int>(decl.parameters.size());
        for (const auto& attr : decl.attributes) {
            if (attr.name == "inline") lowerer.fn.inlineHint = true;
            if (attr.name == "pure") lowerer.fn.pure = true;
            if (attr.name == "export") lowerer.fn.exported = true;
        }
        lowerer.fn.localCount = decl.maxSlots > 0 ? decl.maxSlots : lowerer.fn.paramCount;
        if (!decl.typeParameters.empty()) {
            int nilReg = lowerer.fresh();
            ir::Inst nilInst;
            nilInst.opcode = ir::Opcode::Constant;
            nilInst.dst = nilReg;
            lowerer.emit(nilInst);
            ir::Inst ret;
            ret.opcode = ir::Opcode::Return;
            ret.src1 = nilReg;
            lowerer.emit(ret);
            irModule.functions.push_back(std::move(lowerer.fn));
            continue;
        }
        if (decl.body) {
            int lastValue = lowerer.lowerBlock(*decl.body);
            lowerer.fn.localCount = std::max(lowerer.fn.localCount, lowerer.nextRegister);
            int nilReg = lowerer.fresh();
            ir::Inst nilInst;
            nilInst.opcode = ir::Opcode::Constant;
            nilInst.dst = nilReg;
            lowerer.emit(nilInst);
            ir::Inst ret;
            ret.opcode = ir::Opcode::Return;
            ret.src1 = lastValue >= 0 ? lastValue : nilReg;
            lowerer.emit(ret);
            for (const ast::Capture& uv : decl.upvalues) {
                ir::Upvalue u;
                u.index = uv.index;
                u.isLocal = uv.isLocal;
                u.regOrSlot = uv.regOrSlot;
                u.typeKind = static_cast<int>(uv.type.kind);
                lowerer.fn.upvalues.push_back(u);
            }
        }
        irModule.functions.push_back(std::move(lowerer.fn));
    }

    /* Only synthesize a 'main' entry point if the module doesn't already
       define one. */
    bool hasMain = false;
    for (const auto& fn : irModule.functions) {
        if (fn.name == "main") { hasMain = true; break; }
    }
    if (!hasMain) {
        FunctionLowerer mainLowerer;
        mainLowerer.nativeFunctions = &nativeFunctions;
        mainLowerer.sourceFile = sourceFile;
        mainLowerer.structFieldCounts = structFieldCounts;
        mainLowerer.fn.name = "main";
        mainLowerer.fn.paramCount = 0;
        mainLowerer.fn.localCount = module.maxSlots;
        for (const auto& stmt : module.statements) mainLowerer.lowerStmt(*stmt);
        int nilReg = mainLowerer.fresh();
        ir::Inst nilInst;
        nilInst.opcode = ir::Opcode::Constant;
        nilInst.dst = nilReg;
        mainLowerer.emit(nilInst);
        ir::Inst ret;
        ret.opcode = ir::Opcode::Return;
        ret.src1 = nilReg;
        mainLowerer.emit(ret);
        irModule.mainIndex = static_cast<int>(irModule.functions.size());
        irModule.functions.push_back(std::move(mainLowerer.fn));
        if (lastExprReg) *lastExprReg = mainLowerer.lastExprReg;
    }
    return irModule;
}

}
