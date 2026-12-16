#include "vyx/vm/disasm.hpp"
#include "vyx/vm/bytecode.hpp"
#include "vyx/ir/ir.hpp"

#include <cassert>
#include <cstdint>
#include <string>
#include <variant>

namespace {

using namespace vyx;

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

/* Find "name <spaces> count" regardless of how the column is padded. */
bool hasCount(const std::string& text, const std::string& name, std::size_t count) {
    const std::string expected = std::to_string(count);
    std::size_t pos = 0;
    while ((pos = text.find(name, pos)) != std::string::npos) {
        std::size_t cursor = pos + name.size();
        while (cursor < text.size() && text[cursor] == ' ') ++cursor;
        const std::size_t start = cursor;
        while (cursor < text.size() && text[cursor] >= '0' && text[cursor] <= '9') ++cursor;
        if (cursor > start && text.compare(start, cursor - start, expected) == 0) return true;
        pos += name.size();
    }
    return false;
}

/* ---- bytecode ------------------------------------------------------------ */

vm::Inst instruction(vm::Op op, int a = 0, int b = 0, int c = 0) {
    vm::Inst inst;
    inst.op = op;
    inst.a = a;
    inst.b = b;
    inst.c = c;
    return inst;
}

vm::BytecodeModule tinyBytecodeModule() {
    vm::BytecodeModule module;

    vm::Proto main;
    main.name = "main";
    main.regCount = 3;
    main.localCount = 1;
    main.constants.push_back(ir::Constant(std::int64_t{7}));
    main.constants.push_back(ir::Constant(std::string("tag")));
    main.code.push_back(instruction(vm::Op::PushConst, 0, 0));
    main.code.push_back(instruction(vm::Op::LoadLocal, 1, 0));
    main.code.push_back(instruction(vm::Op::Add, 2, 0, 1));
    main.code.push_back(instruction(vm::Op::JumpIfFalse, 2, 4));
    main.code.push_back(instruction(vm::Op::Print, 2));
    main.code.push_back(instruction(vm::Op::Call, 0, 1, 1));
    main.code.push_back(instruction(vm::Op::Return, 0));
    main.code.push_back(instruction(vm::Op::Halt));

    module.mainIndex = 0;
    module.functions.push_back(std::move(main));
    return module;
}

void testBytecodeHeaderAndEntry() {
    const std::string text = vm::disassemble(tinyBytecodeModule());
    assert(contains(text, "fn main (regs 3, slots 1, consts 2)"));
    assert(contains(text, "[entry]"));
}

void testBytecodeOperands() {
    const std::string text = vm::disassemble(tinyBytecodeModule());
    /* A constant is printed with its resolved literal, not its index. */
    assert(contains(text, "const   r0, 7"));
    assert(contains(text, "load    r1, s0"));
    assert(contains(text, "add     r2, r0, r1"));
    assert(contains(text, "jf      r2, -> 4"));
    assert(contains(text, "print   r2"));
    assert(contains(text, "call    r0, fn1 (1 args)"));
    assert(contains(text, "ret     r0"));
    assert(contains(text, "halt"));
}

/* Instructions are numbered so a listing can be cross-referenced with a jump
   target. */
void testBytecodeOffsetsArePrinted() {
    const std::string text = vm::disassemble(tinyBytecodeModule());
    assert(contains(text, "   0  const"));
    assert(contains(text, "   3  jf"));
    assert(contains(text, "   7  halt"));
}

void testBytecodeStringConstantIsQuoted() {
    vm::BytecodeModule module = tinyBytecodeModule();
    module.functions[0].code[1] = instruction(vm::Op::PushConst, 1, 1);
    const std::string text = vm::disassemble(module);
    assert(contains(text, "const   r1, \"tag\""));
}

/* A corrupt constant index must be reported, not read out of bounds. */
void testBytecodeOutOfRangeConstant() {
    vm::BytecodeModule module = tinyBytecodeModule();
    module.functions[0].code[0] = instruction(vm::Op::PushConst, 0, 99);
    const std::string text = vm::disassemble(module);
    assert(contains(text, "<bad const 99>"));
}

void testBytecodeStatistics() {
    const std::string text = vm::statistics(tinyBytecodeModule());
    assert(contains(text, "bytecode statistics"));
    assert(contains(text, "functions    1"));
    assert(contains(text, "instructions 8"));
    assert(contains(text, "registers    3"));
    assert(contains(text, "slots        1"));
    assert(contains(text, "constants    2"));
    assert(contains(text, "jumps        1"));
    assert(contains(text, "calls        1"));
    assert(hasCount(text, "const", 1));
    assert(hasCount(text, "halt", 1));
}

/* ---- IR ------------------------------------------------------------------ */

ir::Inst irInstruction(ir::Opcode opcode, int dst = -1, int src1 = -1, int src2 = -1, int imm = 0) {
    ir::Inst inst;
    inst.opcode = opcode;
    inst.dst = dst;
    inst.src1 = src1;
    inst.src2 = src2;
    inst.imm = imm;
    return inst;
}

ir::Module tinyIrModule() {
    ir::Function fn;
    fn.name = "run";
    fn.paramCount = 1;
    fn.localCount = 1;

    ir::Inst first = irInstruction(ir::Opcode::Constant, 0);
    first.constant = ir::Constant(std::int64_t{41});
    fn.code.push_back(std::move(first));
    fn.code.push_back(irInstruction(ir::Opcode::Load, 1, 0));
    fn.code.push_back(irInstruction(ir::Opcode::Add, 2, 1, 0));
    fn.code.push_back(irInstruction(ir::Opcode::JumpIfFalse, -1, 2, -1, 3));

    ir::Inst call = irInstruction(ir::Opcode::Call, 3);
    call.name = "helper";
    call.args = {2};
    fn.code.push_back(std::move(call));
    fn.code.push_back(irInstruction(ir::Opcode::Return, -1, 3));

    ir::Module module;
    module.mainIndex = 0;
    module.functions.push_back(std::move(fn));
    return module;
}

void testIrHeaderAndEntry() {
    const std::string text = vm::disassemble(tinyIrModule());
    assert(contains(text, "fn run (params 1, slots 1, ir 6)"));
    assert(contains(text, "[entry]"));
}

void testIrOperands() {
    const std::string text = vm::disassemble(tinyIrModule());
    assert(contains(text, "const   r0 = 41"));
    assert(contains(text, "load    r1, s0"));
    assert(contains(text, "add     r2, r1, r0"));
    /* A conditional jump prints its condition and its absolute target. */
    assert(contains(text, "jfalse  r2, -> 3"));
    /* A call prints its resolved callee name and its arguments, not an index. */
    assert(contains(text, "call    r3, helper(r2)"));
    assert(contains(text, "ret     r3"));
}

void testIrStatistics() {
    const std::string text = vm::statistics(tinyIrModule());
    assert(contains(text, "ir statistics"));
    assert(contains(text, "functions    1"));
    assert(contains(text, "instructions 6"));
    /* Four SSA names: r0..r3. */
    assert(contains(text, "registers    4"));
    assert(contains(text, "slots        1"));
    assert(hasCount(text, "add", 1));
    assert(hasCount(text, "call", 1));
}

/* Two functions, each with its own register space, must not be summed into
   one inflated register count. */
void testIrRegistersArePerFunction() {
    ir::Module module = tinyIrModule();
    ir::Function second;
    second.name = "extra";
    second.code.push_back(irInstruction(ir::Opcode::Constant, 0));
    second.code.push_back(irInstruction(ir::Opcode::Return, -1, 0));
    module.functions.push_back(std::move(second));

    const std::string text = vm::statistics(module);
    assert(contains(text, "functions    2"));
    assert(contains(text, "registers    5"));
}

}  // namespace

void runDisasmTests() {
    testBytecodeHeaderAndEntry();
    testBytecodeOperands();
    testBytecodeOffsetsArePrinted();
    testBytecodeStringConstantIsQuoted();
    testBytecodeOutOfRangeConstant();
    testBytecodeStatistics();
    testIrHeaderAndEntry();
    testIrOperands();
    testIrStatistics();
    testIrRegistersArePerFunction();
}
