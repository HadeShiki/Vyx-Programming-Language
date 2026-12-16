#include "vyx/ir/passes.hpp"

#include <cassert>
#include <cstdint>
#include <string>
#include <variant>

namespace {

using namespace vyx;

ir::Inst make(ir::Opcode opcode, int dst = -1, int src1 = -1, int src2 = -1, int imm = 0) {
    ir::Inst inst;
    inst.opcode = opcode;
    inst.dst = dst;
    inst.src1 = src1;
    inst.src2 = src2;
    inst.imm = imm;
    return inst;
}

ir::Inst constant(int dst, ir::Constant value) {
    ir::Inst inst = make(ir::Opcode::Constant, dst);
    inst.constant = std::move(value);
    return inst;
}

ir::Module moduleWith(ir::Function fn) {
    ir::Module module;
    module.mainIndex = 0;
    module.functions.push_back(std::move(fn));
    return module;
}

std::size_t countOpcodes(const ir::Function& fn, ir::Opcode opcode) {
    std::size_t total = 0;
    for (const ir::Inst& inst : fn.code) total += inst.opcode == opcode ? 1 : 0;
    return total;
}

/* 2 + 3 must fold to a constant, and the now-dead operands must disappear. */
void testConstantFolding() {
    ir::Function fn;
    fn.name = "fold";
    fn.code.push_back(constant(0, std::int64_t{2}));
    fn.code.push_back(constant(1, std::int64_t{3}));
    fn.code.push_back(make(ir::Opcode::Add, 2, 0, 1));
    fn.code.push_back(make(ir::Opcode::Return, -1, 2));

    const ir::PassStats stats = ir::optimizeFunction(fn);
    assert(stats.instructionsBefore == 4);
    assert(stats.instructionsAfter < stats.instructionsBefore);
    assert(fn.code.size() == 2);
    assert(fn.code[0].opcode == ir::Opcode::Constant);
    assert(std::get<std::int64_t>(fn.code[0].constant) == 5);
    assert(fn.code[1].opcode == ir::Opcode::Return);
    assert(fn.code[1].src1 == fn.code[0].dst);
}

void testStringConcatenationFolds() {
    ir::Function fn;
    fn.name = "strfold";
    fn.code.push_back(constant(0, std::string("ab")));
    fn.code.push_back(constant(1, std::string("cd")));
    fn.code.push_back(make(ir::Opcode::Add, 2, 0, 1));
    fn.code.push_back(make(ir::Opcode::Return, -1, 2));

    ir::optimizeFunction(fn);
    assert(fn.code.size() == 2);
    assert(std::get<std::string>(fn.code[0].constant) == "abcd");
}

/* Division by zero must not be folded away: the VM has to report it. */
void testNoFoldOnDivisionByZero() {
    ir::Function fn;
    fn.name = "divzero";
    fn.code.push_back(constant(0, std::int64_t{1}));
    fn.code.push_back(constant(1, std::int64_t{0}));
    fn.code.push_back(make(ir::Opcode::Div, 2, 0, 1));
    fn.code.push_back(make(ir::Opcode::Return, -1, 2));

    ir::optimizeFunction(fn);
    assert(countOpcodes(fn, ir::Opcode::Div) == 1);
}

/* store then load of the same slot is a copy: the load should vanish. */
void testCopyPropagation() {
    ir::Function fn;
    fn.name = "copy";
    fn.localCount = 1;
    fn.code.push_back(constant(0, std::int64_t{7}));
    fn.code.push_back(make(ir::Opcode::Store, -1, 0, 0));
    fn.code.push_back(make(ir::Opcode::Load, 1, 0));
    fn.code.push_back(make(ir::Opcode::Return, -1, 1));

    ir::optimizeFunction(fn);
    assert(countOpcodes(fn, ir::Opcode::Load) == 0);
    assert(fn.code.back().opcode == ir::Opcode::Return);
    assert(fn.code.back().src1 == 0);
}

/* A branch on a known value becomes a jump or disappears entirely. */
void testBranchFolding() {
    ir::Function fn;
    fn.name = "branch";
    fn.code.push_back(constant(0, true));
    fn.code.push_back(make(ir::Opcode::JumpIfFalse, -1, 0, -1, 4));
    fn.code.push_back(constant(1, std::int64_t{1}));
    fn.code.push_back(make(ir::Opcode::Return, -1, 1));
    fn.code.push_back(make(ir::Opcode::Return, -1, 0));

    ir::optimizeFunction(fn);
    assert(countOpcodes(fn, ir::Opcode::JumpIfFalse) == 0);
    assert(countOpcodes(fn, ir::Opcode::JumpIfTrue) == 0);
    assert(countOpcodes(fn, ir::Opcode::Jump) == 0);
    assert(fn.code.back().opcode == ir::Opcode::Return);
    assert(fn.code.back().src1 == 1); /* the taken path */
}

/* A jump that lands on another jump is retargeted to the final destination,
   and a jump to the very next instruction disappears. */
void testJumpThreading() {
    ir::Function fn;
    fn.name = "thread";
    fn.paramCount = 1;
    fn.localCount = 1;
    fn.code.push_back(make(ir::Opcode::Load, 0, 0));                 /* 0 */
    fn.code.push_back(make(ir::Opcode::JumpIfFalse, -1, 0, -1, 3));  /* 1 */
    fn.code.push_back(make(ir::Opcode::Return, -1, 0));              /* 2 */
    fn.code.push_back(make(ir::Opcode::Jump, -1, -1, -1, 4));        /* 3 */
    fn.code.push_back(make(ir::Opcode::Return, -1, 0));              /* 4 */

    ir::optimizeFunction(fn);
    /* The conditional now targets the return directly, and the forwarding
       jump (which fell through to it) is gone. */
    assert(countOpcodes(fn, ir::Opcode::Jump) == 0);
    assert(fn.code.size() == 4);
    assert(fn.code[1].opcode == ir::Opcode::JumpIfFalse);
    assert(fn.code[1].imm == 3);
    assert(fn.code.back().opcode == ir::Opcode::Return);
}

/* A jump to the next instruction is a no-op. */
void testFallthroughJumpRemoved() {
    ir::Function fn;
    fn.name = "fallthrough";
    fn.code.push_back(make(ir::Opcode::Jump, -1, -1, -1, 1));
    fn.code.push_back(make(ir::Opcode::Return, -1, -1));

    ir::optimizeFunction(fn);
    assert(fn.code.size() == 1);
    assert(fn.code[0].opcode == ir::Opcode::Return);
}

void testDeadCodeElimination() {
    ir::Function fn;
    fn.name = "dce";
    fn.code.push_back(constant(0, std::int64_t{1}));
    fn.code.push_back(constant(1, std::int64_t{2})); /* never read */
    fn.code.push_back(make(ir::Opcode::Return, -1, 0));

    const ir::PassStats stats = ir::optimizeFunction(fn);
    assert(stats.deadInstructions >= 1);
    assert(fn.code.size() == 2);
    assert(fn.code[0].opcode == ir::Opcode::Constant);
    assert(fn.code[1].opcode == ir::Opcode::Return);
}

void testUnreachableRemoval() {
    ir::Function fn;
    fn.name = "unreachable";
    fn.code.push_back(constant(0, std::int64_t{1}));
    fn.code.push_back(make(ir::Opcode::Return, -1, 0));
    fn.code.push_back(constant(1, std::int64_t{2}));
    fn.code.push_back(make(ir::Opcode::Return, -1, 1));

    const ir::PassStats stats = ir::optimizeFunction(fn);
    assert(stats.unreachableRemoved >= 1);
    assert(fn.code.size() == 2);
}

void testOptimizeModuleAggregates() {
    ir::Function first;
    first.name = "a";
    first.code.push_back(constant(0, std::int64_t{1}));
    first.code.push_back(constant(1, std::int64_t{2}));
    first.code.push_back(make(ir::Opcode::Add, 2, 0, 1));
    first.code.push_back(make(ir::Opcode::Return, -1, 2));

    ir::Function second;
    second.name = "b";
    second.code.push_back(constant(0, std::int64_t{4}));
    second.code.push_back(make(ir::Opcode::Return, -1, 0));

    ir::Module module;
    module.mainIndex = 0;
    module.functions.push_back(std::move(first));
    module.functions.push_back(std::move(second));

    const ir::PassStats stats = ir::optimizeModule(module);
    assert(stats.instructionsBefore == 6);
    assert(stats.instructionsAfter < stats.instructionsBefore);
    assert(stats.removed() == stats.instructionsBefore - stats.instructionsAfter);
}

void testVerifierAcceptsValidModule() {
    ir::Function fn;
    fn.name = "ok";
    fn.localCount = 1;
    fn.code.push_back(constant(0, std::int64_t{1}));
    fn.code.push_back(make(ir::Opcode::Store, -1, 0, 0));
    fn.code.push_back(make(ir::Opcode::JumpIfFalse, -1, 0, -1, 0));
    fn.code.push_back(make(ir::Opcode::Return, -1, 0));

    std::string error;
    assert(ir::verifyModule(moduleWith(std::move(fn)), &error));
    assert(error.empty());
}

void testVerifierRejectsBadJump() {
    ir::Function fn;
    fn.name = "bad";
    fn.code.push_back(make(ir::Opcode::Jump, -1, -1, -1, 99));
    fn.code.push_back(make(ir::Opcode::Return, -1, -1));

    std::string error;
    assert(!ir::verifyModule(moduleWith(std::move(fn)), &error));
    assert(!error.empty());
}

void testVerifierRejectsBadSlot() {
    ir::Function fn;
    fn.name = "badsSlot";
    fn.localCount = 1;
    fn.code.push_back(make(ir::Opcode::Load, 0, 5));
    fn.code.push_back(make(ir::Opcode::Return, -1, 0));

    std::string error;
    assert(!ir::verifyModule(moduleWith(std::move(fn)), &error));
}

}  // namespace

void runPassTests() {
    testConstantFolding();
    testStringConcatenationFolds();
    testNoFoldOnDivisionByZero();
    testCopyPropagation();
    testBranchFolding();
    testJumpThreading();
    testFallthroughJumpRemoved();
    testDeadCodeElimination();
    testUnreachableRemoval();
    testOptimizeModuleAggregates();
    testVerifierAcceptsValidModule();
    testVerifierRejectsBadJump();
    testVerifierRejectsBadSlot();
}
