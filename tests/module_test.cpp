#include "vyx/vm/bytecode.hpp"
#include "vyx/sema/module_resolver.hpp"

#include "test_util.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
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

class TempProgram {
public:
    TempProgram() {
        static int counter = 0;
        directory_ = fs::temp_directory_path() / ("vyx_module_test_" + std::to_string(++counter));
        std::error_code ec;
        fs::remove_all(directory_, ec);
        fs::create_directories(directory_, ec);
    }

    ~TempProgram() {
        std::error_code ec;
        fs::remove_all(directory_, ec);
    }

    const fs::path& directory() const { return directory_; }

    fs::path write(const std::string& name, const std::string& contents) {
        const fs::path path = directory_ / name;
        std::ofstream out(path, std::ios::binary);
        out << contents;
        return path;
    }

private:
    fs::path directory_;
};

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

void testLoadIrProgramBundled() {
    TempProgram program;
    program.write("helper.vyx", "fn double(x: i32): i32 {\n    return x * 2;\n}\n");
    const fs::path mainPath =
        program.write("main.vyx", "import \"helper.vyx\";\nprint(double(21));\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(program.directory().string());

    ir::Module module;
    std::string error;
    testutil::check(resolver.loadIrProgram(mainPath.string(), module, error),
                    "bundled program compiles: " + error);
    if (!error.empty()) return;

    int doubleIndex = -1;
    for (int i = 0; i < static_cast<int>(module.functions.size()); ++i) {
        if (module.functions[i].name == "double") doubleIndex = i;
    }
    testutil::check(doubleIndex >= 0, "bundled module includes imported function");

    bool retargeted = false;
    for (const ir::Function& fn : module.functions) {
        for (const ir::Inst& inst : fn.code) {
            if (inst.opcode == ir::Opcode::Call && inst.name == "double") {
                retargeted = inst.imm == doubleIndex;
            }
        }
    }
    testutil::check(retargeted, "imported call retargeted to merged index");
}

void testLoadIrProgramMissingImport() {
    TempProgram program;
    const fs::path mainPath = program.write("main.vyx", "import \"missing.vyx\";\nprint(1);\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(program.directory().string());

    ir::Module module;
    std::string error;
    testutil::check(!resolver.loadIrProgram(mainPath.string(), module, error),
                    "missing import fails to compile");
    testutil::check(error.find("not found") != std::string::npos,
                    "missing import reports the module as not found: " + error);
}

void testLoadIrProgramCircular() {
    TempProgram program;
    program.write("a.vyx", "import \"b.vyx\";\n");
    program.write("b.vyx", "import \"a.vyx\";\n");
    const fs::path mainPath = program.write("main.vyx", "import \"a.vyx\";\nprint(1);\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(program.directory().string());

    ir::Module module;
    std::string error;
    testutil::check(!resolver.loadIrProgram(mainPath.string(), module, error),
                    "circular imports fail to compile");
    testutil::check(error.find("circular import detected") != std::string::npos,
                    "circular imports report a cycle: " + error);
}

void testLoadIrProgramDiamond() {
    TempProgram program;
    program.write("d.vyx", "fn deep(x: i32): i32 {\n    return x + 1;\n}\n");
    program.write("b.vyx", "import \"d.vyx\";\nfn b(x: i32): i32 {\n    return deep(x);\n}\n");
    program.write("c.vyx", "import \"d.vyx\";\nfn c(x: i32): i32 {\n    return deep(x);\n}\n");
    const fs::path mainPath = program.write(
        "main.vyx", "import \"b.vyx\";\nimport \"c.vyx\";\nprint(b(1) + c(2));\n");

    ModuleResolver resolver({});
    resolver.addSearchPath(program.directory().string());

    ir::Module module;
    std::string error;
    testutil::check(resolver.loadIrProgram(mainPath.string(), module, error),
                    "diamond imports compile without a false cycle: " + error);
}

void runModuleTests() {
    testResolveAndLoad();
    testCacheCreated();
    testCacheReused();
    testCircularImport();
    testLoadIrProgramBundled();
    testLoadIrProgramMissingImport();
    testLoadIrProgramCircular();
    testLoadIrProgramDiamond();
}
