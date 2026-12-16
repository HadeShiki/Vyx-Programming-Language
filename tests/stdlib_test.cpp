#include "vyx/vm/bytecode.hpp"
#include "vyx/sema/module_resolver.hpp"

#include <cassert>
#include <string>

using namespace vyx;

/* VYX_STDLIB_DIR is injected by CMake as an already-quoted absolute path. */
#ifndef VYX_STDLIB_DIR
#define VYX_STDLIB_DIR "."
#endif

void testStdlibCoreExports() {
    const std::string stdlibDir = VYX_STDLIB_DIR;
    ModuleResolver resolver({stdlibDir});
    resolver.addSearchPath(stdlibDir);

    vm::BytecodeModule module;
    std::string error;
    assert(resolver.loadModule(stdlibDir + "/core.vyx", module, error));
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
