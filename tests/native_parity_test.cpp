#include "vyx/llvm/llvm_emitter.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/validate.hpp"
#include "vyx/vm/vm.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#define _getpid getpid
#define _popen popen
#define _pclose pclose
#endif
#include <fcntl.h>
#ifdef _WIN32
#include <process.h>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

#ifndef VYX_SOURCE_DIR
#define VYX_SOURCE_DIR "."
#endif

namespace {

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool writeFile(const fs::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << text;
    return static_cast<bool>(out);
}

std::string captureStdout(std::function<void()> thunk) {
#ifdef _WIN32
    std::cout.flush();
    fflush(stdout);
    int pipefd[2] = {-1, -1};
    if (_pipe(pipefd, 4096, _O_TEXT) != 0) return "";
    int savedStdout = _dup(_fileno(stdout));
    if (savedStdout < 0) { _close(pipefd[0]); _close(pipefd[1]); return ""; }
    _dup2(pipefd[1], _fileno(stdout));
    fflush(stdout);
    thunk();
    fflush(stdout);
    _dup2(savedStdout, _fileno(stdout));
    _close(savedStdout);
    _close(pipefd[1]);

    std::string output;
    char buffer[4096];
    int bytes = 0;
    while ((bytes = _read(pipefd[0], buffer, static_cast<unsigned>(sizeof(buffer) - 1))) > 0) {
        buffer[bytes] = '\0';
        output += buffer;
    }
    _close(pipefd[0]);
    return output;
#else
    std::cout.flush();
    fflush(stdout);
    int pipefd[2] = {-1, -1};
    if (pipe(pipefd) != 0) return "";
    int savedStdout = dup(fileno(stdout));
    if (savedStdout < 0) { close(pipefd[0]); close(pipefd[1]); return ""; }
    dup2(pipefd[1], fileno(stdout));
    fflush(stdout);
    thunk();
    fflush(stdout);
    dup2(savedStdout, fileno(stdout));
    close(savedStdout);
    close(pipefd[1]);

    std::string output;
    char buffer[4096];
    ssize_t bytes = 0;
    while ((bytes = read(pipefd[0], buffer, sizeof(buffer) - 1)) > 0) {
        buffer[bytes] = '\0';
        output += buffer;
    }
    close(pipefd[0]);
    return output;
#endif
}

vyx::ModuleResolver makeResolver() {
    vyx::ModuleResolver resolver({"."});
    resolver.addSearchPath(".");
    resolver.addSearchPath((fs::path(VYX_SOURCE_DIR) / "stdlib").string());
    resolver.registerNative("math_sqrt");
    resolver.registerNative("math_sin");
    resolver.registerNative("math_cos");
    resolver.registerNative("math_pow");
    resolver.registerNative("math_floor");
    resolver.registerNative("math_ceil");
    resolver.registerNative("math_abs");
    resolver.registerNative("time_now");
    resolver.registerNative("time_sleep_ms");
    resolver.registerNative("random_seed");
    resolver.registerNative("random_int");
    resolver.registerNative("random_double");
    resolver.registerNative("fs_exists");
    resolver.registerNative("fs_list_dir");
    resolver.registerNative("fs_read_file");
    resolver.registerNative("fs_write_file");
    resolver.registerNative("fs_remove");
    return resolver;
}

struct Compiled {
    std::string vmOutput;
    std::string ir;
};

bool compileWithNatives(const fs::path& sourcePath, Compiled& out, std::string& error) {
    vyx::ModuleResolver resolver = makeResolver();

    vyx::ir::Module irModule;
    if (!resolver.loadIrProgram(sourcePath.string(), irModule, error)) return false;

    vyx::vm::BytecodeModule bytecode = vyx::emitBytecode(irModule);
    if (!vyx::vm::validateBytecode(bytecode, error)) return false;
    out.vmOutput = captureStdout([&]() {
        vyx::vm::Vm vm;
        vm.run(bytecode, error);
    });
    if (!error.empty()) return false;

    out.ir = vyx::emitLlvmIr(irModule);
    return !out.ir.empty();
}

std::string findClangPlusPlus() {
    const std::vector<std::string> candidates = {
        "C:/msys64/ucrt64/bin/clang++",
        "clang++",
    };
    for (const auto& candidate : candidates) {
        std::string probe = candidate + " --version >nul 2>&1";
        if (std::system(probe.c_str()) == 0) return candidate;
    }
    return "";
}

#ifdef _WIN32
std::string shellFreeCommand(const std::string& program, const std::vector<std::string>& args) {
    std::string executable = program;
    if (executable.find('/') != std::string::npos) {
        for (char& c : executable) if (c == '/') c = '\\';
    }
    std::string command = "\"" + executable + "\"";
    for (const auto& arg : args) command += " \"" + arg + "\"";
    return command;
}

int runProcessNoShell(const std::string& program, const std::vector<std::string>& args,
                      const std::string& logPath) {
    std::string command = shellFreeCommand(program, args);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE log = CreateFileA(logPath.c_str(), GENERIC_WRITE, 0, &sa, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE) return -1;

    STARTUPINFOA info{};
    info.cb = sizeof(info);
    info.dwFlags = STARTF_USESTDHANDLES;
    info.hStdOutput = log;
    info.hStdError = log;
    info.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION process{};
    BOOL started = CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &info, &process);
    CloseHandle(log);
    if (!started) return -1;

    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
}

bool runProcessCapture(const std::string& program, const std::vector<std::string>& args,
                       std::string& output) {
    std::string command = shellFreeCommand(program, args);

    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &security, 0)) return false;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA info{};
    info.cb = sizeof(info);
    info.dwFlags = STARTF_USESTDHANDLES;
    info.hStdOutput = writePipe;
    info.hStdError = writePipe;
    info.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION process{};
    BOOL started = CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0,
                                 nullptr, nullptr, &info, &process);
    CloseHandle(writePipe);
    if (!started) {
        CloseHandle(readPipe);
        return false;
    }

    output.clear();
    char buffer[4096];
    DWORD count = 0;
    while (ReadFile(readPipe, buffer, sizeof(buffer), &count, nullptr) && count > 0)
        output.append(buffer, count);
    CloseHandle(readPipe);

    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code == 0;
}
#endif

bool buildAndRunNative(const std::string& ir, const std::string& compiler,
                       const fs::path& runtimeDir, std::string& output, std::string& error) {
    fs::path tmp = fs::temp_directory_path() /
                   ("vyx_parity_" + std::to_string(static_cast<unsigned long>(_getpid())));
    fs::create_directories(tmp);
    fs::path ll = tmp / "p.ll";
    fs::path exe = tmp / "p.exe";
    fs::path buildLog = tmp / "build.log";

    if (!writeFile(ll, ir)) { error = "cannot write " + ll.string(); fs::remove_all(tmp); return false; }

#ifdef _WIN32
    const std::vector<std::string> linkArgs = {
        ll.string(), "-x", "c", "-I" + (runtimeDir / "include").string(),
        (runtimeDir / "src" / "os.c").string(),
        (runtimeDir / "src" / "runtime.c").string(),
        (runtimeDir / "src" / "llvm_helpers.c").string(),
#ifdef _WIN32
        "-static",
#endif
        "-o", exe.string()};
    if (runProcessNoShell(compiler, linkArgs, buildLog.string()) != 0) {
        std::string buildOutput = readFile(buildLog);
        std::cerr << "native build failed (exit != 0)\n"
                  << "  command: " << compiler << " " << ll.string() << " ...\n"
                  << "  output:  " << buildOutput << "\n";
        error = "native build failed: " + buildOutput;
        fs::remove_all(tmp);
        return false;
    }
    if (!runProcessCapture(exe.string(), {}, output)) {
        error = "native executable failed to run";
        fs::remove_all(tmp);
        return false;
    }
#else
    std::string cmd = "\"" + compiler + "\" \"" + ll.string() + "\" -x c -I\"" +
                      (runtimeDir / "include").string() + "\" \"" +
                      (runtimeDir / "src" / "os.c").string() + "\" \"" +
                      (runtimeDir / "src" / "runtime.c").string() + "\" \"" +
                      (runtimeDir / "src" / "llvm_helpers.c").string() +
#ifdef __APPLE__
                      "\" -o \"" + exe.string() + "\" 2> \"" + buildLog.string() + "\"";
#else
                      "\" -static -o \"" + exe.string() + "\" 2> \"" + buildLog.string() + "\"";
#endif
    if (std::system(cmd.c_str()) != 0) {
        std::string buildOutput = readFile(buildLog);
        std::cerr << "native build failed (exit != 0)\n"
                  << "  command: " << cmd << "\n"
                  << "  output:  " << buildOutput << "\n";
        error = "native build failed: " + buildOutput;
        fs::remove_all(tmp);
        return false;
    }

    FILE* pipe = _popen(exe.string().c_str(), "r");
    if (!pipe) {
        error = "failed to run native executable";
        fs::remove_all(tmp);
        return false;
    }
    output.clear();
    char buffer[4096];
    std::size_t n = 0;
    while ((n = std::fread(buffer, 1, sizeof(buffer), pipe)) > 0) output.append(buffer, n);
    _pclose(pipe);
#endif

    fs::remove_all(tmp);
    return true;
}

std::string normalizeEol(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) if (c != '\r') out.push_back(c);
    return out;
}

void runNativeParityCase(const fs::path& sourcePath, const std::string& compiler,
                         const fs::path& runtimeDir, int& failures) {
    Compiled compiled;
    std::string error;
    if (!compileWithNatives(sourcePath, compiled, error)) {
        std::cerr << "FAIL: " << sourcePath.filename() << " compile error: " << error << "\n";
        ++failures;
        return;
    }

    std::string nativeOutput;
    if (!buildAndRunNative(compiled.ir, compiler, runtimeDir, nativeOutput, error)) {
        std::cerr << "FAIL: " << sourcePath.filename() << " native error: " << error << "\n";
        ++failures;
        return;
    }

    if (normalizeEol(nativeOutput) != normalizeEol(compiled.vmOutput)) {
        std::cerr << "FAIL: " << sourcePath.filename() << " VM/native mismatch\n"
                  << "  VM:     [" << compiled.vmOutput << "]\n"
                  << "  native: [" << nativeOutput << "]\n";
        ++failures;
        return;
    }

    std::cout << "  ok: " << sourcePath.filename() << "\n";
}

const char* kNativeMathSource =
    "print(math_sqrt(16));\n"
    "print(math_pow(2, 10));\n"
    "print(math_sin(0));\n"
    "print(math_cos(0));\n"
    "print(math_abs(-7));\n"
    "print(math_floor(3.7));\n"
    "print(math_ceil(3.2));\n";

const char* kNativeDictSource =
    "let d = {\"x\": 7, \"y\": 2};\n"
    "print(d);\n"
    "print(d[\"x\"]);\n"
    "d[\"z\"] = 9;\n"
    "print(d);\n"
    "print(len(d));\n"
    "let m = {1: 10, 2: 20};\n"
    "print(m[2]);\n";

std::string forwardSlashes(const fs::path& path) {
    std::string text = path.string();
    for (char& c : text) if (c == '\\') c = '/';
    return text;
}

std::string nativeMoreSource() {
    const std::string existing = forwardSlashes(fs::path(VYX_SOURCE_DIR) / "src" / "runtime" / "src" / "os.c");
    return "random_seed(12345);\n"
           "print(random_int(1, 100));\n"
           "print(random_int(1, 100));\n"
           "print(random_double() >= 0);\n"
           "print(fs_exists(\"" +
           existing +
           "\"));\n"
           "print(fs_exists(\"tests/native_parity/definitely_missing.vyx\"));\n";
}

int runFsListDirTest(const std::string& compiler, const fs::path& runtimeDir) {
    const fs::path base =
        fs::temp_directory_path() / ("vyx_fsdir_" + std::to_string(static_cast<unsigned long>(_getpid())));
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);
    if (ec) {
        std::cerr << "FAIL: cannot create temp directory for fs_list_dir test\n";
        return 1;
    }

    for (const auto& name : {"alpha.txt", "beta.txt", "gamma file.txt"}) writeFile(base / name, "x");
    fs::create_directory(base / "subdir");

    const std::string expected =
        "[\"alpha.txt\",\"beta.txt\",\"gamma file.txt\",\"subdir\"]\n";
    const fs::path casePath = fs::path(
        "vyx_fsdir_case_" + std::to_string(static_cast<unsigned long>(_getpid())) + ".vyx");
    if (!writeFile(casePath, "print(fs_list_dir(\"" + forwardSlashes(base) + "\"));\n")) {
        std::cerr << "FAIL: cannot write fs_list_dir test case\n";
        fs::remove_all(base, ec);
        return 1;
    }

    Compiled compiled;
    std::string error;
    int failures = 0;
    if (!compileWithNatives(casePath, compiled, error)) {
        std::cerr << "FAIL: fs_list_dir compile error: " << error << "\n";
        failures = 1;
    } else {
        std::string nativeOutput;
        if (!buildAndRunNative(compiled.ir, compiler, runtimeDir, nativeOutput, error)) {
            std::cerr << "FAIL: fs_list_dir native build/run: " << error << "\n";
            failures = 1;
        } else if (normalizeEol(compiled.vmOutput) != expected ||
                   normalizeEol(nativeOutput) != expected) {
            std::cerr << "FAIL: fs_list_dir listing mismatch\n"
                      << "  expected: [" << expected << "]\n"
                      << "  VM:       [" << compiled.vmOutput << "]\n"
                      << "  native:   [" << nativeOutput << "]\n";
            failures = 1;
        }
    }

    fs::remove_all(base, ec);
    fs::remove(casePath, ec);
    if (failures == 0) std::cout << "  ok: fs_list_dir listing\n";
    return failures;
}

}  // namespace

void runNativeParityConformanceTests() {
    const std::string compiler = findClangPlusPlus();
    if (compiler.empty()) {
        std::cout << "native parity conformance: skipped (no clang++ found)\n";
        return;
    }

    const fs::path runtimeDir = fs::path(VYX_SOURCE_DIR) / "src" / "runtime";
    const fs::path casesDir = fs::path(VYX_SOURCE_DIR) / "tests" / "conformance" / "cases";

    std::vector<fs::path> cases;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(casesDir, ec)) {
        if (ec) break;
        if (entry.path().extension() == ".vyx") cases.push_back(entry.path());
    }
    std::sort(cases.begin(), cases.end());

    int failures = 0;
    for (const auto& casePath : cases) {
        Compiled compiled;
        std::string error;
        if (!compileWithNatives(casePath, compiled, error)) {
            std::cerr << "FAIL: " << casePath.filename() << " compile error: " << error << "\n";
            ++failures;
            continue;
        }

        std::string nativeOutput;
        if (!buildAndRunNative(compiled.ir, compiler, runtimeDir, nativeOutput, error)) {
            std::cerr << "FAIL: " << casePath.filename() << " native error: " << error << "\n";
            ++failures;
            continue;
        }

        if (normalizeEol(nativeOutput) != normalizeEol(compiled.vmOutput)) {
            std::cerr << "FAIL: " << casePath.filename() << " VM/native mismatch\n"
                      << "  VM:     [" << compiled.vmOutput << "]\n"
                      << "  native: [" << nativeOutput << "]\n";
            ++failures;
            continue;
        }

        std::cout << "  ok: " << casePath.filename() << "\n";
    }

    if (failures != 0) {
        std::cerr << failures << " native parity conformance case(s) failed\n";
        std::exit(1);
    }
    std::cout << "native parity conformance: " << cases.size() << "/" << cases.size()
              << " cases passed\n";
}

void runNativeParityTests() {
    const std::string compiler = findClangPlusPlus();
    if (compiler.empty()) {
        std::cout << "native parity: skipped (no clang++ found to execute LLVM IR)\n";
        return;
    }

    const fs::path runtimeDir = fs::path(VYX_SOURCE_DIR) / "src" / "runtime";
    const std::vector<std::string> sources = {kNativeMathSource, nativeMoreSource(),
                                               kNativeDictSource};

    int failures = 0;
    for (const auto& source : sources) {
        fs::path casePath = fs::path("vyx_parity_case_" +
                                     std::to_string(static_cast<unsigned long>(_getpid())) + ".vyx");
        if (!writeFile(casePath, source)) {
            std::cerr << "FAIL: cannot write temp case\n";
            ++failures;
            continue;
        }
        runNativeParityCase(casePath, compiler, runtimeDir, failures);
        fs::remove(casePath);
    }

    failures += runFsListDirTest(compiler, runtimeDir);

    if (failures != 0) {
        std::cerr << failures << " native parity case(s) failed\n";
        std::exit(1);
    }
    std::cout << "native parity: " << (sources.size() + 1) << "/" << (sources.size() + 1)
              << " cases passed\n";
}

void runNativeModuleTest() {
    const std::string compiler = findClangPlusPlus();
    if (compiler.empty()) {
        std::cout << "native module: skipped (no clang++ found)\n";
        return;
    }

    const fs::path moduleSrc =
        fs::path(VYX_SOURCE_DIR) / "tests" / "native_modules" / "test_module.c";
    if (!fs::exists(moduleSrc)) {
        std::cerr << "FAIL: native module source not found: " << moduleSrc << "\n";
        std::exit(1);
    }

    fs::path tmp = fs::temp_directory_path() /
                   ("vyx_native_mod_" + std::to_string(static_cast<unsigned long>(_getpid())));
    fs::create_directories(tmp);
    fs::path dllPath = tmp / "test_module";
#if defined(_WIN32)
    dllPath += ".dll";
#else
    dllPath += ".so";
#endif

    /* Compile the C source into a shared library. */
    bool buildOk = false;
#if defined(_WIN32)
    /* Write a batch file to avoid cmd.exe quoting pitfalls. */
    fs::path buildBat = tmp / "build.bat";
    std::string batCmd = "@echo off\r\n" + compiler + " -shared -O2 -x c -I\"" +
        fs::path(VYX_SOURCE_DIR).string() + "/src/runtime/include\" \"" +
        moduleSrc.string() + "\" -o \"" + dllPath.string() + "\"\r\n";
    if (writeFile(buildBat, batCmd)) {
        buildOk = (std::system(buildBat.string().c_str()) == 0);
        if (!buildOk) {
            std::cerr << "FAIL: cannot build native module\n";
        }
    }
#else
    std::string buildCmd =
        "\"" + compiler + "\" -shared -fPIC -O2 -x c -I\"" +
        fs::path(VYX_SOURCE_DIR).string() + "/src/runtime/include\" \"" +
        moduleSrc.string() + "\" -o \"" + dllPath.string() + "\"";
    buildOk = (std::system(buildCmd.c_str()) == 0);
#endif
    if (!buildOk) {
        std::string buildLog = readFile(tmp / "build.log");
        std::cerr << "FAIL: cannot build native module: " << buildLog << "\n";
        fs::remove_all(tmp);
        std::exit(1);
    }

    /* Load the module and register its natives, run a call, then destroy
       the Vm (freeing the DLL) before cleaning up the temp directory. */
    {
        vyx::vm::Vm vm;
        std::string error;
        if (!vm.loadNativeModule(dllPath.string(), error)) {
            std::cerr << "FAIL: cannot load native module: " << error << "\n";
            fs::remove_all(tmp);
            std::exit(1);
        }

        /* Call native_add(21, 21) via Vyx bytecode. */
        const std::string source = "print(native_add(21, 21));\n";
        vyx::SourceBuffer buf("native_module_test.vyx", source);
        vyx::DiagnosticEngine diagnostics(&buf);
        vyx::Lexer lexer(buf, diagnostics);
        vyx::Parser parser(lexer.scanAll(), diagnostics);
        auto module = parser.parseModule();
        vyx::SemanticAnalyzer analyzer(diagnostics);
        analyzer.registerExternalFunction("native_add", 0);
        if (!analyzer.analyze(module)) {
            std::cerr << "FAIL: semantic analysis: " << source << "\n";
            fs::remove_all(tmp);
            std::exit(1);
        }
        auto irModule = vyx::lowerToIr(module, {"native_add"});
        auto bytecode = vyx::emitBytecode(irModule);
        std::string runError;
        std::string output = captureStdout([&]() {
            if (!vm.run(bytecode, runError)) {
                std::cerr << "FAIL: VM run error: " << runError << "\n";
                std::exit(1);
            }
        });

        if (output.find("42") == std::string::npos) {
            std::cerr << "FAIL: native_add(21, 21) expected 42, got [" << output << "]\n";
            fs::remove_all(tmp);
            std::exit(1);
        }
    }

    fs::remove_all(tmp);
    std::cout << "  ok: native module loaded and native_add(21, 21) = 42\n";
}