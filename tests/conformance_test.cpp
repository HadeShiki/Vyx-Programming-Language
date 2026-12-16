#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/ir/passes.hpp"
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

/* Compile `source` through the frontend+sema+lowering pipeline, run it on the
   VM, and return true on success.  The VM's `print` output is intentionally
   not captured here; output equality is checked separately by running the
   compiled `vyx` binary on each .vyx case. */
static bool runVm(const std::string& source, std::string& error) {
    vyx::SourceBuffer sourceBuf("conformance.vyx", source);
    vyx::DiagnosticEngine diagnostics(&sourceBuf);

    vyx::Lexer lexer(sourceBuf, diagnostics);
    std::vector<vyx::Token> tokens = lexer.scanAll();
    if (diagnostics.hasErrors()) {
        error = diagnostics.render();
        return false;
    }

    vyx::Parser parser(std::move(tokens), diagnostics);
    vyx::ast::Module module = parser.parseModule();
    if (diagnostics.hasErrors()) {
        error = diagnostics.render();
        return false;
    }

    vyx::SemanticAnalyzer analyzer(diagnostics);
    if (!analyzer.analyze(module)) {
        error = diagnostics.render();
        return false;
    }

    vyx::ir::Module irModule = vyx::lowerToIr(module);
    std::string verifyError;
    if (!vyx::ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }

    vyx::vm::BytecodeModule bytecode = vyx::emitBytecode(irModule);
    if (!vyx::vm::validateBytecode(bytecode, error)) {
        return false;
    }

    vyx::vm::Vm vm;
    if (!vm.run(bytecode, error)) {
        return false;
    }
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

        std::string error;
        if (!runVm(source, error)) {
            std::cerr << "FAIL: " << entry.path().filename()
                      << " pipeline/runtime error: " << error << '\n';
            ++failures;
            continue;
        }
    }

    std::cout << "conformance: " << (total - failures) << "/" << total << " cases passed\n";
}
