#include "vyx/vm/validate.hpp"
#include "vyx/vm/bytecode.hpp"

#include <cassert>
#include <cstdint>
#include <string>

namespace {

using namespace vyx;

vm::Inst at(vm::Op op, int a = 0, int b = 0, int c = 0) {
    vm::Inst inst;
    inst.op = op;
    inst.a = a;
    inst.b = b;
    inst.c = c;
    return inst;
}

/* A minimal, obviously valid module: one function that returns a constant. */
vm::BytecodeModule validModule() {
    vm::BytecodeModule module;

    vm::Proto main;
    main.name = "main";
    main.regCount = 2;
    main.localCount = 1;
    main.constants.push_back(ir::Constant(std::int64_t{1}));
    main.code.push_back(at(vm::Op::PushConst, 0, 0));
    main.code.push_back(at(vm::Op::StoreLocal, 0, 0));
    main.code.push_back(at(vm::Op::LoadLocal, 1, 0));
    main.code.push_back(at(vm::Op::Return, 1));
    main.code.push_back(at(vm::Op::Halt));

    module.mainIndex = 0;
    module.functions.push_back(std::move(main));
    return module;
}

bool validate(const vm::BytecodeModule& module) {
    std::string error;
    if (vm::validateBytecode(module, error)) {
        assert(error.empty());
        return true;
    }
    assert(!error.empty());
    return false;
}

void testAcceptsValidModule() {
    assert(validate(validModule()));
}

/* Every jump to a legal target, including the one-past-the-end fallthrough. */
void testAcceptsEdgeTargets() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code.insert(module.functions[0].code.begin(),
                                    at(vm::Op::Jump, 4)); /* to code.size() */
    assert(validate(module));
}

void testRejectsBadMainIndex() {
    vm::BytecodeModule module = validModule();
    module.mainIndex = 5;
    assert(!validate(module));

    module = validModule();
    module.mainIndex = -1;
    assert(!validate(module));
}

void testRejectsNegativeFrameSize() {
    vm::BytecodeModule module = validModule();
    module.functions[0].regCount = -1;
    assert(!validate(module));

    module = validModule();
    module.functions[0].localCount = -1;
    assert(!validate(module));
}

void testRejectsUnknownOpcode() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[0].op = static_cast<vm::Op>(99);
    assert(!validate(module));
}

void testRejectsBadConstantIndex() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[0] = at(vm::Op::PushConst, 0, 9);
    assert(!validate(module));

    module = validModule();
    module.functions[0].code[0] = at(vm::Op::PushConst, 0, -1);
    assert(!validate(module));
}

void testRejectsBadRegister() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[2] = at(vm::Op::LoadLocal, 5, 0);
    assert(!validate(module));

    module = validModule();
    module.functions[0].code[3] = at(vm::Op::Return, -2);
    assert(!validate(module));
}

void testRejectsBadSlot() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[1] = at(vm::Op::StoreLocal, 0, 3);
    assert(!validate(module));
}

void testRejectsBadJumpTarget() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[0] = at(vm::Op::Jump, 99);
    assert(!validate(module));

    module = validModule();
    module.functions[0].code[0] = at(vm::Op::Jump, -1);
    assert(!validate(module));
}

void testRejectsBadConditionalJump() {
    vm::BytecodeModule module = validModule();
    /* Valid condition, bad target. */
    module.functions[0].code[0] = at(vm::Op::JumpIfFalse, 1, 99);
    assert(!validate(module));

    module = validModule();
    /* Bad condition register. */
    module.functions[0].code[0] = at(vm::Op::JumpIfTrue, 9, 2);
    assert(!validate(module));
}

void testRejectsBadCallTarget() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[0] = at(vm::Op::Call, 0, 7, 0);
    assert(!validate(module));

    module = validModule();
    module.functions[0].code[0] = at(vm::Op::Call, 0, 0, -1);
    assert(!validate(module));
}

void testRejectsNegativeFieldIndex() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[1] = at(vm::Op::GetField, 0, 0, -1);
    assert(!validate(module));

    module = validModule();
    module.functions[0].code[1] = at(vm::Op::SetField, 0, -1, 0);
    assert(!validate(module));
}

void testRejectsBadArithmeticOperands() {
    vm::BytecodeModule module = validModule();
    module.functions[0].code[1] = at(vm::Op::Add, 0, 1, 9);
    assert(!validate(module));
}

void testAcceptsConcurrencyOpcodes() {
    vm::BytecodeModule module = validModule();
    vm::Proto worker;
    worker.name = "worker";
    worker.code.push_back(at(vm::Op::Halt));
    module.functions.push_back(std::move(worker));

    auto& code = module.functions[0].code;
    code.insert(code.begin(), at(vm::Op::ChanNew, 0, 1));
    code.insert(code.begin() + 1, at(vm::Op::ChanSend, 0, 1));
    code.insert(code.begin() + 2, at(vm::Op::ChanRecv, 1, 0));
    code.insert(code.begin() + 3, at(vm::Op::ChanClose, 0));
    code.insert(code.begin() + 4, at(vm::Op::Spawn, 0, 1, 0));
    code.insert(code.begin() + 5, at(vm::Op::Yield));
    assert(validate(module));

    module = validModule();
    module.functions[0].code[0] = at(vm::Op::Spawn, 0, 7, 0);
    assert(!validate(module));

    module = validModule();
    module.functions[0].code[0] = at(vm::Op::ChanSend, 5, 0);
    assert(!validate(module));
}

void testLineTableValidation() {
    vm::BytecodeModule module = validModule();
    module.sourceFiles.push_back("main.vyx");
    module.functions[0].lines.push_back(vm::LineEntry{0, 0, 1, 1});
    module.functions[0].lines.push_back(vm::LineEntry{2, 0, 2, 5});
    assert(validate(module));

    module = validModule();
    module.sourceFiles.push_back("main.vyx");
    module.functions[0].lines.push_back(vm::LineEntry{0, 1, 1, 1});
    assert(!validate(module));

    module = validModule();
    module.sourceFiles.push_back("main.vyx");
    module.functions[0].lines.push_back(vm::LineEntry{0, 0, 0, 1});
    assert(!validate(module));

    module = validModule();
    module.sourceFiles.push_back("main.vyx");
    module.functions[0].lines.push_back(vm::LineEntry{99, 0, 1, 1});
    assert(!validate(module));

    module = validModule();
    module.sourceFiles.push_back("main.vyx");
    module.functions[0].lines.push_back(vm::LineEntry{2, 0, 1, 1});
    module.functions[0].lines.push_back(vm::LineEntry{2, 0, 2, 1});
    assert(!validate(module));
}

}  // namespace

void runValidateTests() {
    testAcceptsValidModule();
    testAcceptsEdgeTargets();
    testRejectsBadMainIndex();
    testRejectsNegativeFrameSize();
    testRejectsUnknownOpcode();
    testRejectsBadConstantIndex();
    testRejectsBadRegister();
    testRejectsBadSlot();
    testRejectsBadJumpTarget();
    testRejectsBadConditionalJump();
    testRejectsBadCallTarget();
    testRejectsNegativeFieldIndex();
    testRejectsBadArithmeticOperands();
    testAcceptsConcurrencyOpcodes();
    testLineTableValidation();
}
