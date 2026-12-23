#include "vyx/frontend/parser.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <cassert>
#include <cstdlib>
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

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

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

void testOptionalTypeAccepted() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource(
        "let x: int? = nil;\nlet y: int? = 5;\nfn f(flag: bool): int? { if (flag) { return 1; } return nil; }",
        source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(analyzer.analyze(module));
    assert(!diagnostics.hasErrors());
    std::cout << "  sema: optional type accepted ok\n";
}

void testOptionalTypeRejectsNarrowing() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let x: int? = nil;\nlet y: int = x;", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasErrorContaining(diagnostics, "int?"));
    std::cout << "  sema: optional narrowing rejected ok\n";
}

void testOptionalArgumentRejected() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource(
        "fn need(x: int) { }\nfn pass(x: int?) { need(x); }", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasErrorContaining(diagnostics, "int?"));
    std::cout << "  sema: optional argument rejected ok\n";
}

void testOptionalUnknownTypeRejected() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource("let x: Missing? = nil;", source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    assert(!analyzer.analyze(module));
    assert(hasErrorContaining(diagnostics, "Missing?"));
    std::cout << "  sema: optional unknown type rejected ok\n";
}

void testGenericFunctionAccepted() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource(
        "fn id<T>(x: T): T { return x; }\n"
        "let a: int = id(42);\n"
        "let b: string = id(\"hi\");\n",
        source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    check(analyzer.analyze(module), "generic function should analyze");
    check(!diagnostics.hasErrors(), "generic function should have no errors");
    check(module.functions.size() >= 3, "generic calls should create specializations");
    auto* letA = dynamic_cast<vyx::ast::LetStmt*>(module.statements[0].get());
    auto* callA = letA ? dynamic_cast<vyx::ast::CallExpr*>(letA->initializer.get()) : nullptr;
    check(callA && callA->resolvedFunction >= 0 &&
              callA->resolvedFunction < static_cast<int>(module.functions.size()),
          "generic call should resolve to a specialization");
    check(callA->resolvedName.find("id$") == 0,
          "generic call should reference the specialized name");
    std::cout << "  sema: generic function accepted ok\n";
}

void testGenericTypeMismatchRejected() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource(
        "fn same<T>(a: T, b: T): T { return a; }\n"
        "let x = same(1, \"two\");\n",
        source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    check(!analyzer.analyze(module), "generic type mismatch should fail");
    check(hasErrorContaining(diagnostics, "same"), "error should name the callee");
    std::cout << "  sema: generic type mismatch rejected ok\n";
}

void testGenericReturnTypeChecked() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource(
        "fn id<T>(x: T): T { return x; }\n"
        "let s: int = id(\"hi\");\n",
        source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    check(!analyzer.analyze(module), "generic return type mismatch should fail");
    check(hasErrorContaining(diagnostics, "string"), "error should mention string");
    std::cout << "  sema: generic return type checked ok\n";
}

void testGenericBodyErrorRejected() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource(
        "fn bad<T>(x: T): T { return \"oops\"; }\n"
        "let x = bad(1);\n",
        source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    check(!analyzer.analyze(module), "generic body error should fail");
    check(hasErrorContaining(diagnostics, "cannot return string"),
          "error should mention returning string");
    std::cout << "  sema: generic body error rejected ok\n";
}

void testGenericArityRejected() {
    vyx::SourceBuffer source("test.vyx", "");
    vyx::DiagnosticEngine diagnostics(&source);
    auto module = parseSource(
        "fn id<T>(x: T): T { return x; }\n"
        "let x = id(1, 2);\n",
        source, diagnostics);
    vyx::SemanticAnalyzer analyzer(diagnostics);
    check(!analyzer.analyze(module), "generic arity mismatch should fail");
    check(hasErrorContaining(diagnostics, "expects 1"), "error should mention arity");
    std::cout << "  sema: generic arity rejected ok\n";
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
    testOptionalTypeAccepted();
    testOptionalTypeRejectsNarrowing();
    testOptionalArgumentRejected();
    testOptionalUnknownTypeRejected();
    testGenericFunctionAccepted();
    testGenericTypeMismatchRejected();
    testGenericReturnTypeChecked();
    testGenericBodyErrorRejected();
    testGenericArityRejected();
    std::cout << "sema: all tests passed\n";
}
