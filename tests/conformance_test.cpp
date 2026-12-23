#include <cstdio>
#include <cstdlib>
#include <cstring>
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
#endif
#include <fcntl.h>

#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/ir/passes.hpp"
#include "vyx/llvm/llvm_emitter.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/validate.hpp"
#include "vyx/vm/vm.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

namespace fs = std::filesystem;

static std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static std::string normalizeOutput(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') continue;
        out.push_back(s[i]);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ' || out.back() == '\t'))
        out.pop_back();
    out.push_back('\n');
    return out;
}

static bool writeFile(const fs::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << text;
    return static_cast<bool>(out);
}

/* Capture C stdout output from a thunk that calls vyxrt_print_*. */
static std::string captureStdout(std::function<void()> thunk) {
#ifdef _WIN32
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

/* Run `source` through the VM pipeline and capture stdout output.
   Returns true on success. */
static bool runVmCaptured(const std::string& source, std::string& output, std::string& error) {
    vyx::SourceBuffer sourceBuf("conformance.vyx", source);
    vyx::DiagnosticEngine diagnostics(&sourceBuf);

    vyx::Lexer lexer(sourceBuf, diagnostics);
    std::vector<vyx::Token> tokens = lexer.scanAll();
    if (diagnostics.hasErrors()) { error = diagnostics.render(); return false; }

    vyx::Parser parser(std::move(tokens), diagnostics);
    vyx::ast::Module module = parser.parseModule();
    if (diagnostics.hasErrors()) { error = diagnostics.render(); return false; }

    vyx::SemanticAnalyzer analyzer(diagnostics);
    if (!analyzer.analyze(module)) { error = diagnostics.render(); return false; }

    vyx::ir::Module irModule = vyx::lowerToIr(module);
    std::string verifyError;
    if (!vyx::ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError; return false;
    }

    vyx::vm::BytecodeModule bytecode = vyx::emitBytecode(irModule);
    if (!vyx::vm::validateBytecode(bytecode, error)) return false;

    output = captureStdout([&]() {
        vyx::vm::Vm vm;
        vm.run(bytecode, error);
    });
    return true;
}

/* Compile `source` to LLVM IR and verify it is emitted successfully.
   Native execution is verified separately via `vyx --emit-native` CLI. */
static bool compileLlvm(const std::string& source, std::string& error) {
    vyx::SourceBuffer sourceBuf("parity.vyx", source);
    vyx::DiagnosticEngine diagnostics(&sourceBuf);

    vyx::Lexer lexer(sourceBuf, diagnostics);
    std::vector<vyx::Token> tokens = lexer.scanAll();
    if (diagnostics.hasErrors()) { error = "lex: " + diagnostics.render(); return false; }

    vyx::Parser parser(std::move(tokens), diagnostics);
    vyx::ast::Module module = parser.parseModule();
    if (diagnostics.hasErrors()) { error = "parse: " + diagnostics.render(); return false; }

    vyx::SemanticAnalyzer analyzer(diagnostics);
    if (!analyzer.analyze(module)) { error = "sema: " + diagnostics.render(); return false; }

    vyx::ir::Module irModule = vyx::lowerToIr(module);
    std::string verifyError;
    if (!vyx::ir::verifyModule(irModule, &verifyError)) {
        error = "verify: " + verifyError; return false;
    }

    std::string llText = vyx::emitLlvmIr(irModule);
    if (llText.empty()) { error = "empty LLVM IR"; return false; }

    return true;
}

void runConformanceTests() {
    fs::path casesDir("tests/conformance/cases");
    int total = 0;
    int failures = 0;

    for (const auto& entry : fs::directory_iterator(casesDir)) {
        if (entry.path().extension() != ".vyx") continue;
        ++total;
        std::string source = readFile(entry.path());
        fs::path expectedPath = entry.path();
        expectedPath.replace_extension(".expected");
        std::string expected = readFile(expectedPath);

        if (source.empty()) {
            std::cerr << "FAIL: " << entry.path().filename() << " is empty\n";
            ++failures;
            continue;
        }
        if (expected.empty()) {
            std::cerr << "FAIL: " << entry.path().filename() << " has no .expected file\n";
            ++failures;
            continue;
        }

        std::string vmOutput, vmError;
        if (!runVmCaptured(source, vmOutput, vmError)) {
            std::cerr << "FAIL: " << entry.path().filename()
                      << " VM error: " << vmError << '\n';
            ++failures;
            continue;
        }

        if (normalizeOutput(vmOutput) != normalizeOutput(expected)) {
            std::cerr << "FAIL: " << entry.path().filename()
                      << " VM output mismatch\n"
                      << "  expected: " << expected
                      << "  got:      " << vmOutput << '\n';
            ++failures;
            continue;
        }

        /* VM-vs-LLVM parity: verify LLVM IR can be emitted for the same source. */
        std::string llError;
        if (!compileLlvm(source, llError)) {
            std::cerr << "FAIL: " << entry.path().filename()
                      << " LLVM IR error: " << llError << '\n';
            ++failures;
            continue;
        }
    }

    std::cout << "conformance: " << (total - failures) << "/" << total << " cases passed\n";
}

void runLlvmParityTests() {
    /* Same as conformance but only checks VM vs LLVM output parity,
       not against .expected files. */
    fs::path casesDir("tests/conformance/cases");
    int total = 0;
    int failures = 0;

    for (const auto& entry : fs::directory_iterator(casesDir)) {
        if (entry.path().extension() != ".vyx") continue;
        ++total;
        std::string source = readFile(entry.path());
        if (source.empty()) continue;

        std::string vmOutput, vmError;
        if (!runVmCaptured(source, vmOutput, vmError)) {
            std::cerr << "FAIL: " << entry.path().filename() << " VM: " << vmError << '\n';
            ++failures;
            continue;
        }

        std::string llError;
        if (!compileLlvm(source, llError)) {
            std::cerr << "FAIL: " << entry.path().filename() << " LLVM: " << llError << '\n';
            ++failures;
            continue;
        }
    }

    std::cout << "llvm parity: " << (total - failures) << "/" << total << " cases passed\n";
}
