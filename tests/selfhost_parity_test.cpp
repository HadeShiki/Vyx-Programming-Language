#include "vyx/vm/bundle.hpp"
#include "vyx/vm/vm.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace vyx;

#ifndef VYX_SOURCE_DIR
#define VYX_SOURCE_DIR "."
#endif
#ifndef VYX_STDLIB_DIR
#define VYX_STDLIB_DIR "."
#endif

namespace {

enum class Category { Match, CompileMissing, CompileExtra, RunDifferent };

std::string categoryName(Category category) {
    switch (category) {
        case Category::Match: return "match";
        case Category::CompileMissing: return "compile-missing";
        case Category::CompileExtra: return "compile-extra";
        case Category::RunDifferent: return "run-different";
    }
    return "unknown";
}

std::string firstLine(const std::string& text) {
    const std::size_t end = text.find_first_of("\r\n");
    return text.substr(0, end);
}

std::string stripRoot(std::string text, const std::filesystem::path& root) {
    const std::string prefix = root.generic_string() + "/";
    std::size_t pos = 0;
    while ((pos = text.find(prefix, pos)) != std::string::npos) text.erase(pos, prefix.size());
    return text;
}

std::string preview(const std::string& text) {
    std::string out;
    for (char ch : text) {
        if (out.size() >= 80) {
            out += "...";
            break;
        }
        if (ch == '\r' || ch == '\n') out += ' ';
        else out += ch;
    }
    return out;
}

std::string readBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string captureStdout(const std::function<void()>& action,
                          const std::filesystem::path& logPath) {
    std::fflush(stdout);
#ifdef _WIN32
    const int saved = _dup(1);
    const int fd = _open(logPath.generic_string().c_str(),
                         _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY,
                         _S_IREAD | _S_IWRITE);
    _dup2(fd, 1);
    _close(fd);
#else
    const int saved = dup(1);
    const int fd = open(logPath.generic_string().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    dup2(fd, 1);
    close(fd);
#endif
    action();
    std::fflush(stdout);
#ifdef _WIN32
    _dup2(saved, 1);
    _close(saved);
#else
    dup2(saved, 1);
    close(saved);
#endif
    return readBytes(logPath);
}

void registerNatives(ModuleResolver& resolver) {
    static const char* const natives[] = {
        "arg_at", "arg_count", "fs_exists", "fs_list_dir", "fs_read_file", "fs_remove",
        "fs_write_file", "gc_alloc_raw", "gc_collect", "gc_collect_force", "gc_free_raw",
        "gc_is_unlocked", "gc_lock", "gc_unlock", "gc_verify", "gfx_backend",
        "gfx_begin_frame", "gfx_camera", "gfx_camera_look_at", "gfx_circle", "gfx_clear",
        "gfx_create", "gfx_cube", "gfx_delta_time", "gfx_destroy", "gfx_draw", "gfx_elapsed",
        "gfx_end_frame", "gfx_height", "gfx_key_down", "gfx_key_pressed", "gfx_last_error",
        "gfx_line", "gfx_map", "gfx_material_destroy", "gfx_material_lit",
        "gfx_material_unlit", "gfx_mesh_create", "gfx_mesh_cube", "gfx_mesh_destroy",
        "gfx_mesh_quad", "gfx_mouse_delta_x", "gfx_mouse_delta_y", "gfx_mouse_x",
        "gfx_mouse_y", "gfx_poll", "gfx_rect", "gfx_ring", "gfx_save_bmp",
        "gfx_set_light_color", "gfx_set_light_direction", "gfx_shape", "gfx_should_close",
        "gfx_tri", "gfx_width", "math_abs", "math_ceil", "math_cos", "math_floor",
        "math_pow", "math_sin", "math_sqrt", "random_double", "random_int", "random_seed",
        "str_chr", "str_ord", "time_now", "time_sleep_ms",
    };
    for (const char* native : natives) resolver.registerNative(native);
}

struct CompileResult {
    bool ok = false;
    std::string error;
    vm::BytecodeModule module;
};

struct RunResult {
    bool ranOk = false;
    std::string runtimeError;
    int exitCode = 0;
    std::string output;
};

CompileResult compileHost(const std::filesystem::path& root,
                          const std::filesystem::path& file) {
    ModuleResolver resolver({root.generic_string()});
    resolver.addSearchPath(root.generic_string());
    resolver.addSearchPath(VYX_STDLIB_DIR);
    registerNatives(resolver);
    std::string error;
    CompileResult result;
    result.module = resolver.loadProgram(file.generic_string(), error);
    result.error = error;
    result.ok = error.empty() && !result.module.functions.empty();
    return result;
}

CompileResult compileSelfhost(const vm::BytecodeModule& compiler,
                              const std::filesystem::path& file,
                              const std::filesystem::path& outPath,
                              const std::filesystem::path& tempDir,
                              std::size_t index) {
    CompileResult result;
    std::error_code ec;
    std::filesystem::remove(outPath, ec);
    const std::filesystem::path compileLog = tempDir / ("compile_" + std::to_string(index) + ".log");
    vm::Vm runner;
    runner.setProgramArgs({file.generic_string(), outPath.generic_string()});
    std::string error;
    bool ran = false;
    const std::string output = captureStdout([&]() { ran = runner.run(compiler, error); }, compileLog);
    if (!ran) {
        result.error = error.empty() ? "compiler runtime error" : error;
        return result;
    }
    if (runner.exitCode() && *runner.exitCode() != 0) {
        result.error = firstLine(output);
        if (result.error.empty()) result.error = "compiler exited with error";
        return result;
    }
    if (!std::filesystem::is_regular_file(outPath)) {
        result.error = "compiler wrote no bundle";
        return result;
    }
    std::string loadError;
    if (!vm::loadBundle(outPath.generic_string(), result.module, loadError)) {
        result.error = "invalid bundle: " + loadError;
        return result;
    }
    result.ok = true;
    return result;
}

RunResult runCaptured(const vm::BytecodeModule& module,
                      const std::filesystem::path& logPath) {
    RunResult result;
    vm::Vm runner;
    std::string error;
    bool ran = false;
    result.output = captureStdout([&]() { ran = runner.run(module, error); }, logPath);
    result.ranOk = ran;
    result.runtimeError = error;
    result.exitCode = runner.exitCode().value_or(0);
    return result;
}

std::filesystem::path findRoot() {
    const std::vector<std::filesystem::path> candidates = {
        VYX_SOURCE_DIR, ".", "..", "../..", "../../..",
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::is_regular_file(candidate / "selfhost" / "vyxc.vyx"))
            return std::filesystem::weakly_canonical(candidate);
    }
    return std::filesystem::weakly_canonical(VYX_SOURCE_DIR);
}

std::vector<std::filesystem::path> collectPrograms(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> files;
    for (const char* dirName : {"examples", "tests"}) {
        const std::filesystem::path dir = root / dirName;
        if (!std::filesystem::is_directory(dir)) continue;
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied)) {
            if (!entry.is_regular_file()) continue;
            if (entry.path().extension() != ".vyx") continue;
            if (entry.path().parent_path().filename() == ".vyx-cache") continue;
            files.push_back(std::filesystem::weakly_canonical(entry.path()));
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

}

void runSelfhostParityTests() {
    const std::filesystem::path root = findRoot();
    const std::filesystem::path compilerPath = root / "selfhost" / "vyxc.vyx";
    std::error_code ec;
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path(ec) / "vyx-selfhost-parity";
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    ModuleResolver compilerResolver({root.generic_string()});
    compilerResolver.addSearchPath(root.generic_string());
    compilerResolver.addSearchPath(VYX_STDLIB_DIR);
    registerNatives(compilerResolver);
    std::string compilerError;
    vm::BytecodeModule compiler =
        compilerResolver.loadProgram(compilerPath.generic_string(), compilerError);
    if (compilerError.empty() == false || compiler.functions.empty()) {
        testutil::check(false, "selfhost parity: compiler failed to build: " + compilerError);
        std::filesystem::remove_all(tempDir, ec);
        return;
    }

    const std::vector<std::filesystem::path> files = collectPrograms(root);
    testutil::check(!files.empty(), "selfhost parity: program files found");

    const std::map<std::string, std::string> knownGaps = {
        {"examples/gfx_cube.vyx", "compile-missing"},
        {"examples/stdlib_demo.vyx", "compile-missing"},
        {"tests/integration/collections.vyx", "compile-missing"},
        {"tests/integration/stdlib.vyx", "compile-missing"},
        {"tests/integration/string_stdlib.vyx", "compile-missing"},
        {"tests/stdlib_depth_test.vyx", "compile-missing"},
    };

    std::size_t matches = 0;
    std::size_t gaps = 0;
    std::size_t compileMissing = 0;
    std::size_t compileExtra = 0;
    std::size_t runDifferent = 0;
    std::cout << "selfhost parity report\n";
    for (std::size_t i = 0; i < files.size(); ++i) {
        const std::string relative = files[i].lexically_relative(root).generic_string();
        const bool compileOnly = relative == "examples/gfx_cube.vyx";
        const std::filesystem::path outPath = tempDir / ("out_" + std::to_string(i) + ".vxx");

        CompileResult host = compileHost(root, files[i]);
        CompileResult self = compileSelfhost(compiler, files[i], outPath, tempDir, i);

        Category category = Category::Match;
        std::string detail;
        if (host.ok && !self.ok) {
            category = Category::CompileMissing;
            detail = stripRoot(self.error, root);
        } else if (!host.ok && self.ok) {
            category = Category::CompileExtra;
            detail = stripRoot(firstLine(host.error), root);
        } else if (host.ok && self.ok && !compileOnly) {
            const RunResult hostRun = runCaptured(host.module, tempDir / ("host_" + std::to_string(i) + ".log"));
            const RunResult selfRun = runCaptured(self.module, tempDir / ("self_" + std::to_string(i) + ".log"));
            if (hostRun.ranOk != selfRun.ranOk) {
                category = Category::RunDifferent;
                detail = std::string("host ") + (hostRun.ranOk ? "ran" : "runtime error") +
                         ", selfhost " + (selfRun.ranOk ? "ran" : "runtime error");
            } else if (hostRun.exitCode != selfRun.exitCode) {
                category = Category::RunDifferent;
                detail = "host exit=" + std::to_string(hostRun.exitCode) +
                         ", selfhost exit=" + std::to_string(selfRun.exitCode);
            } else if (hostRun.output != selfRun.output) {
                category = Category::RunDifferent;
                detail = "output differs: host=\"" + preview(hostRun.output) +
                         "\" selfhost=\"" + preview(selfRun.output) + "\"";
            }
        }

        if (category == Category::Match) {
            matches += 1;
            std::cout << "  ok              " << relative << '\n';
        } else {
            gaps += 1;
            if (category == Category::CompileMissing) compileMissing += 1;
            if (category == Category::CompileExtra) compileExtra += 1;
            if (category == Category::RunDifferent) runDifferent += 1;
            std::cout << "  " << categoryName(category) << "  " << relative << " -- "
                      << detail << '\n';
        }

        const auto known = knownGaps.find(relative);
        if (known != knownGaps.end()) {
            testutil::check(categoryName(category) == known->second,
                            "selfhost parity: known gap changed for " + relative + " (" +
                                known->second + " -> " + categoryName(category) + "); update knownGaps");
        } else {
            testutil::check(category == Category::Match,
                            "selfhost parity: " + relative + " [" + categoryName(category) +
                                "] " + detail);
        }
    }
    std::cout << "selfhost parity summary: " << files.size() << " files, " << matches
              << " match, " << gaps << " gaps (compile-missing " << compileMissing
              << ", compile-extra " << compileExtra << ", run-different " << runDifferent
              << ")\n";
    std::filesystem::remove_all(tempDir, ec);
}
