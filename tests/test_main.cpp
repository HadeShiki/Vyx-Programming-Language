#include "backend/vm/bytecode_emitter.hpp"
#include "backend/vm/bundle.hpp"
#include "backend/vm/vm.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "ir/lowering.hpp"
#include "sema/semantic.hpp"
#include "support/diagnostic.hpp"
#include "support/source.hpp"

#include <cassert>
#include <iostream>
#include <string>

namespace {

vyx::ast::Module parseSource(const std::string& text, vyx::SourceBuffer& source, vyx::DiagnosticEngine& diagnostics) {
    source = vyx::SourceBuffer("test.vyx", text);
    diagnostics = vyx::DiagnosticEngine(&source);
    vyx::Lexer lexer(source, diagnostics);
    vyx::Parser parser(lexer.scanAll(), diagnostics);
    return parser.parseModule();
}

void testLexer() {
    vyx::SourceBuffer source("t.vyx", "let answer: i32 = 40 + 2;");
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    auto tokens = lexer.scanAll();
    assert(!diagnostics.hasErrors());
    assert(tokens.size() >= 5);
    assert(tokens[0].kind == vyx::TokenKind::Let);
    assert(tokens[1].kind == vyx::TokenKind::Identifier);
}

void testParseAndSema() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let answer: i32 = 40 + 2;\nprint(answer);", source, diagnostics);
    assert(!diagnostics.hasErrors());
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(analyzer.analyze(module));
    assert(module.maxSlots >= 1);
}

void testTypeError() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let bad: string = 42;", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(diagnostics.hasErrors());
}

void testVmRun() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("fn twice(x: i32): i32 { return x * 2; }\nprint(twice(21));", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(analyzer.analyze(module));
    auto irModule = vyx::lowerToIr(module);
    auto bytecode = vyx::emitBytecode(irModule);
    vyx::vm::Vm vm;
    std::string error;
    assert(vm.run(bytecode, error));
}

void testBundleRoundTrip() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("print(\"hi\");", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(analyzer.analyze(module));
    auto bytecode = vyx::emitBytecode(vyx::lowerToIr(module));
    std::string error;
    const std::string path = "test_bundle.vxx";
    assert(vyx::vm::saveBundle(bytecode, path, error));
    vyx::vm::BytecodeModule loaded;
    assert(vyx::vm::loadBundle(path, loaded, error));
    assert(loaded.functions.size() == bytecode.functions.size());
}

}

int main() {
    testLexer();
    testParseAndSema();
    testTypeError();
    testVmRun();
    testBundleRoundTrip();
    std::cout << "all tests passed\n";
    return 0;
}
