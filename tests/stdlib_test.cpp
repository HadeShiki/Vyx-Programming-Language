#include "vyx/vm/bytecode.hpp"
#include "vyx/sema/module_resolver.hpp"

#include <cassert>
#include <string>

#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)

using namespace vyx;

void testStdlibCoreExports() {
    ModuleResolver resolver({STRINGIFY(VYX_STDLIB_DIR)});
    resolver.addSearchPath(STRINGIFY(VYX_STDLIB_DIR));

    vm::BytecodeModule module;
    std::string error;
    assert(resolver.loadModule("core.vyx", module, error));
    assert(!module.functions.empty());

    bool hasMax = false, hasMin = false, hasAbs = false, hasSign = false;
    for (const auto& fn : module.functions) {
        if (fn.name == "max") hasMax = true;
        if (fn.name == "min") hasMin = true;
        if (fn.name == "abs") hasAbs = true;
        if (fn.name == "sign") hasSign = true;
    }
    assert(hasMax);
    assert(hasMin);
    assert(hasAbs);
    assert(hasSign);
}

void runStdlibTests() {
    testStdlibCoreExports();
}
