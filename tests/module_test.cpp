#include "backend/vm/bytecode.hpp"
#include "sema/module_resolver.hpp"

#include <cassert>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

using namespace vyx;

void testResolveAndLoad() {
    ModuleResolver resolver({"examples/"});
    resolver.addSearchPath("examples/");

    vm::BytecodeModule module;
    std::string error;
    assert(resolver.loadModule("examples/greet.vyx", module, error));
    assert(!module.functions.empty());
    assert(module.mainIndex >= 0);
    assert(module.mainIndex < static_cast<int>(module.functions.size()));
}

void testCacheCreated() {
    ModuleResolver resolver({"examples/"});
    vm::BytecodeModule module;
    std::string error;
    assert(resolver.loadModule("examples/greet.vyx", module, error));

    std::string cache = resolver.cachePathFor("examples/greet.vyx");
    assert(fs::exists(cache));
}

void testCacheReused() {
    ModuleResolver resolver({"examples/"});
    vm::BytecodeModule first;
    vm::BytecodeModule second;
    std::string error;
    assert(resolver.loadModule("examples/greet.vyx", first, error));
    assert(resolver.loadModule("examples/greet.vyx", second, error));
    assert(first.functions.size() == second.functions.size());
}

void testCircularImport() {
    ModuleResolver resolver({});
    vm::BytecodeModule module;
    std::string error;
    resolver.markLoading("examples/greet.vyx");
    assert(!resolver.loadModule("examples/greet.vyx", module, error));
    assert(resolver.hasCircularImport("examples/greet.vyx"));
    resolver.unmarkLoading("examples/greet.vyx");
    assert(!resolver.hasCircularImport("examples/greet.vyx"));
}

void runModuleTests() {
    testResolveAndLoad();
    testCacheCreated();
    testCacheReused();
    testCircularImport();
}
