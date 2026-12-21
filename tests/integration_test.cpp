#include "vyx/vm/vm.hpp"
#include "vyx/sema/module_resolver.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace vyx;

#ifndef VYX_STDLIB_DIR
#define VYX_STDLIB_DIR "."
#endif

namespace {

std::filesystem::path findIntegrationDir() {
    const std::vector<std::filesystem::path> candidates = {
        "tests/integration",
        "../tests/integration",
        "../../tests/integration",
        "../../../tests/integration",
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::is_directory(candidate)) return candidate;
    }
    return "tests/integration";
}

void runOneIntegration(const std::filesystem::path& path) {
    const std::string fileName = path.filename().string();
    const bool expectFailure = fileName.find("_err") != std::string::npos;

    ModuleResolver resolver({"."});
    resolver.addSearchPath(".");
    resolver.addSearchPath(VYX_STDLIB_DIR);
    resolver.addSearchPath(path.parent_path().generic_string());
    static const char* const natives[] = {
        "math_sqrt", "math_sin", "math_cos", "math_pow",
        "math_floor", "math_ceil", "math_abs",
        "time_now", "time_sleep_ms",
        "random_seed", "random_int", "random_double",
        "fs_exists", "fs_list_dir", "fs_read_file", "fs_write_file", "fs_remove",
    };
    for (const char* native : natives) resolver.registerNative(native);

    std::string error;
    const std::string absPath = std::filesystem::absolute(path).generic_string();
    vm::BytecodeModule module = resolver.loadProgram(absPath, error);
    vm::Vm vm;
    bool ranOk = false;
    if (!module.functions.empty() || error.empty()) {
        ranOk = vm.run(module, error);
    }

    const bool passed = expectFailure
                            ? (!ranOk || (vm.exitCode() && *vm.exitCode() != 0))
                            : (ranOk && (!vm.exitCode() || *vm.exitCode() == 0));
    if (!passed) {
        std::cerr << "integration FAILED: " << fileName << " error=" << error << '\n';
        std::abort();
    }
}

}  // namespace

void runIntegrationTests() {
    const std::filesystem::path dir = findIntegrationDir();
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().extension() == ".vyx") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        std::cerr << "integration FAILED: no programs found in " << dir.generic_string() << '\n';
        std::abort();
    }
    for (const auto& file : files) runOneIntegration(file);
    std::cout << "integration: " << files.size() << " programs ok\n";
}
