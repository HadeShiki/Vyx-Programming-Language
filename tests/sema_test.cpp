#include "vyx/frontend/parser.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <cassert>
#include <iostream>
#include <string>

namespace {

vyx::ast::Module parseSource(const std::string& text, vyx::SourceBuffer& source,
                             vyx::DiagnosticEngine& diagnostics) {
    source = vyx::SourceBuffer("test.vyx", text);
    diagnostics = vyx::DiagnosticEngine(&source);
    vyx::Lexer lexer(source, diagnostics);
    vyx::Parser parser(lexer.scanAll(), diagnostics);
    return parser.parseModule();
}

bool hasErrorContaining(const vyx::DiagnosticEngine& d, const std::string& substr) {
    for (const auto& diag : d.diagnostics()) {
        if (diag.severity == vyx::Severity::Error &&
            diag.message.find(substr) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool hasAnyError(const vyx::DiagnosticEngine& d) { return d.hasErrors(); }

void testUndefinedVariable() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("print(foo);", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasAnyError(diagnostics));
    assert(hasErrorContaining(diagnostics, "foo"));
    std::cout << "  sema: undefined variable ok\n";
}

void testTypeMismatchAssignment() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let x: int = 1;\nx = \"hi\";", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasAnyError(diagnostics));
    std::cout << "  sema: type mismatch assignment ok\n";
}

void testDuplicateFunction() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("fn f() { }\nfn f() { }", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasAnyError(diagnostics));
    assert(hasErrorContaining(diagnostics, "f"));
    std::cout << "  sema: duplicate function ok\n";
}

void testCallArityMismatch() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("fn f(a: int, b: int) { }\nf(1);", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasAnyError(diagnostics));
    std::cout << "  sema: call arity mismatch ok\n";
}

void testAssignmentToConst() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("const x = 1;\nx = 2;", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasAnyError(diagnostics));
    assert(hasErrorContaining(diagnostics, "x"));
    std::cout << "  sema: assignment to const ok\n";
}

void testRedeclarationSameScope() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let x = 1;\nlet x = 2;", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasAnyError(diagnostics));
    assert(hasErrorContaining(diagnostics, "x"));
    std::cout << "  sema: redeclaration same scope ok\n";
}

void testUnknownTypeAnnotation() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let x: NoSuchType = 1;", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasAnyError(diagnostics));
    std::cout << "  sema: unknown type annotation ok\n";
}

void testAcceptedProgram() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let x = 1;\nlet y = x + 2;\nprint(y);", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(analyzer.analyze(module));
    assert(!diagnostics.hasErrors());
    std::cout << "  sema: accepted program ok\n";
}

}  // namespace

void runSemaTests() {
    std::cout << "running sema rejection tests\n";
    testUndefinedVariable();
    testTypeMismatchAssignment();
    testDuplicateFunction();
    testCallArityMismatch();
    testAssignmentToConst();
    testRedeclarationSameScope();
    testUnknownTypeAnnotation();
    testAcceptedProgram();
    std::cout << "sema: all tests passed\n";
}
