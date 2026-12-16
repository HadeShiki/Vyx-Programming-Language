#include "vyx/vm/bytecode.hpp"
#include "vyx/sema/module_resolver.hpp"

#include <cassert>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

using namespace vyx;

#ifndef VYX_SOURCE_DIR
#define VYX_SOURCE_DIR "."
#endif

namespace {

/* Tests are run from the build tree by ctest, so resolve fixtures against the
   repository root captured at configure time. */
std::string fixture(const std::string& relative) {
    return std::string(VYX_SOURCE_DIR) + "/" + relative;
}

}  // namespace

void testResolveAndLoad() {
    const std::string path = fixture("examples/greet.vyx");
    ModuleResolver resolver({});
    resolver.addSearchPath(fixture("examples"));

    vm::BytecodeModule module;
    std::string error;
    assert(resolver.loadModule(path, module, error));
    assert(!module.functions.empty());
    assert(module.mainIndex >= 0);
    assert(module.mainIndex < static_cast<int>(module.functions.size()));
}

void testCacheCreated() {
    const std::string path = fixture("examples/greet.vyx");
    ModuleResolver resolver({});
    vm::BytecodeModule module;
    std::string error;
    assert(resolver.loadModule(path, module, error));

    const std::string cache = resolver.cachePathFor(path);
    assert(fs::exists(cache));
}

void testCacheReused() {
    const std::string path = fixture("examples/greet.vyx");
    ModuleResolver resolver({});
    vm::BytecodeModule first;
    vm::BytecodeModule second;
    std::string error;
    assert(resolver.loadModule(path, first, error));
    assert(resolver.loadModule(path, second, error));
    assert(first.functions.size() == second.functions.size());
}

void testCircularImport() {
    const std::string path = fixture("examples/greet.vyx");
    ModuleResolver resolver({});
    vm::BytecodeModule module;
    std::string error;
    resolver.markLoading(path);
    assert(!resolver.loadModule(path, module, error));
    assert(resolver.hasCircularImport(path));
    resolver.unmarkLoading(path);
    assert(!resolver.hasCircularImport(path));
}

void runModuleTests() {
    testResolveAndLoad();
    testCacheCreated();
    testCacheReused();
    testCircularImport();
}
