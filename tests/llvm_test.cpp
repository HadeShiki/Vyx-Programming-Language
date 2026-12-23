#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/ir/passes.hpp"
#include "vyx/llvm/llvm_emitter.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <cassert>
#include <set>
#include <string>

namespace {

using namespace vyx;

/* Full front-to-back pipeline, exactly as the driver runs it. */
std::string compileToLlvm(const std::string& text) {
    SourceBuffer source("test.vyx", text);
    DiagnosticEngine diagnostics(&source);
    Lexer lexer(source, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    ast::Module module = parser.parseModule();
    assert(!diagnostics.hasErrors());

    SemanticAnalyzer analyzer(diagnostics);
    assert(analyzer.analyze(module));
    assert(!diagnostics.hasErrors());

    ir::Module irModule = lowerToIr(module);
    ir::optimizeModule(irModule);

    std::string verifyError;
    assert(ir::verifyModule(irModule, &verifyError));
    return emitLlvmIr(irModule);
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

/* Every SSA name must be assigned exactly once per function. Re-assigning one
   is the fastest way to emit IR that clang rejects, so it is checked here
   rather than only by an external tool. */
void assertSingleDefinitionPerFunction(const std::string& text) {
    std::size_t cursor = 0;
    while ((cursor = text.find("define ", cursor)) != std::string::npos) {
        const std::size_t open = text.find('{', cursor);
        assert(open != std::string::npos);
        const std::size_t close = text.find("\n}", open);
        assert(close != std::string::npos);

        std::set<std::string> defined;
        std::size_t lineStart = open;
        while (lineStart < close) {
            std::size_t lineEnd = text.find('\n', lineStart);
            if (lineEnd == std::string::npos || lineEnd > close) lineEnd = close;
            std::string line = text.substr(lineStart, lineEnd - lineStart);

            const std::size_t first = line.find_first_not_of(" \t");
            if (first != std::string::npos && line[first] == '%') {
                const std::size_t equals = line.find(" = ", first);
                if (equals != std::string::npos) {
                    const std::string name = line.substr(first, equals - first);
                    assert(defined.insert(name).second && "SSA name assigned twice");
                }
            }
            lineStart = lineEnd + 1;
        }
        cursor = close;
    }
}

void testArithmeticFunction() {
    const std::string llvm = compileToLlvm(
        "fn add(a: i32, b: i32): i32 { return a + b; }\nprint(add(2, 3));");
    assert(contains(llvm, "define i64 @add(i64 %arg0, i64 %arg1)"));
    assert(contains(llvm, "ret i64"));
    assert(contains(llvm, "call i64 @add("));
    assert(contains(llvm, "declare void @vyxrt_print_int(i64)"));
    assertSingleDefinitionPerFunction(llvm);
}

void testControlFlowEmitsBlocks() {
    const std::string llvm = compileToLlvm(
        "fn sign(x: i32): i32 {\n"
        "    if (x > 0) { return 1; }\n"
        "    if (x < 0) { return -1; }\n"
        "    return 0;\n"
        "}\n"
        "print(sign(-5));");
    assert(contains(llvm, "br i1"));
    assert(contains(llvm, "icmp sgt i64"));
    assert(contains(llvm, "icmp slt i64"));
    assert(contains(llvm, "br i1 %r"));
    assertSingleDefinitionPerFunction(llvm);
}

void testLoopEmitsBackEdge() {
    const std::string llvm = compileToLlvm(
        "let i = 0;\nwhile (i < 5) { i = i + 1; }\nprint(i);");
    assert(contains(llvm, "br label %"));
    assert(contains(llvm, "alloca i64"));
    assert(contains(llvm, "store i64"));
    assertSingleDefinitionPerFunction(llvm);
}

/* Adjacent literals fold at compile time, so only the joined string is
   emitted: one global, no runtime concat. */
void testLiteralConcatenationFoldsAway() {
    const std::string llvm = compileToLlvm(
        "let name = \"Vyx\";\nprint(\"Hello, \" + name);");
    assert(contains(llvm, "= private unnamed_addr constant [4 x i8] c\"Vyx\\00\""));
    assert(contains(llvm, "= private unnamed_addr constant [11 x i8] c\"Hello, Vyx\\00\""));
    assert(!contains(llvm, "call ptr @vyxrt_concat(ptr"));
    assert(contains(llvm, "call void @vyxrt_print_str(ptr"));
    assertSingleDefinitionPerFunction(llvm);
}

/* A non-constant operand forces the runtime path: the literal stays a global
   and the call goes through vyxrt_concat. */
void testRuntimeConcatUsesGlobals() {
    const std::string llvm = compileToLlvm(
        "fn greet(name: string): string { return \"Hello, \" + name; }\n"
        "print(greet(\"Vyx\"));");
    assert(contains(llvm, "= private unnamed_addr constant [8 x i8] c\"Hello, \\00\""));
    assert(contains(llvm, "= private unnamed_addr constant [4 x i8] c\"Vyx\\00\""));
    assert(contains(llvm, "getelementptr inbounds [8 x i8]"));
    assert(contains(llvm, "call ptr @vyxrt_concat(ptr"));
    assert(contains(llvm, "call void @vyxrt_print_str(ptr"));
    assertSingleDefinitionPerFunction(llvm);
}

void testDoublesUseBitPatterns() {
    const std::string llvm = compileToLlvm("let x: f64 = 3.5;\nprint(x);");
    /* 3.5 is 0x400C000000000000 in IEEE-754. LLVM IR spells doubles as the raw
       bit pattern, not as a C99 hex float. */
    assert(contains(llvm, "0x400C000000000000"));
    assert(contains(llvm, "call void @vyxrt_print_cell_double(double"));
    assertSingleDefinitionPerFunction(llvm);
}

void testDirectNilPrintUsesNilAwareRuntime() {
    const std::string llvm = compileToLlvm("print(nil);\n");
    assert(contains(llvm, "declare void @vyxrt_print_cell_int(i64)"));
    assert(contains(llvm, "call void @vyxrt_print_cell_int(i64"));
    assert(contains(llvm, "-9223372036854775808"));
    assertSingleDefinitionPerFunction(llvm);
}

void testRecursionResolves() {
    const std::string llvm = compileToLlvm(
        "fn fib(n: i32): i32 {\n"
        "    if (n < 2) { return n; }\n"
        "    return fib(n - 1) + fib(n - 2);\n"
        "}\n"
        "print(fib(10));");
    assert(contains(llvm, "define i64 @fib(i64 %arg0)"));
    /* A self-call must target the same signature it was given. */
    assert(contains(llvm, "call i64 @fib(i64"));
    assertSingleDefinitionPerFunction(llvm);
}

void testEveryFunctionIsEmitted() {
    const std::string llvm = compileToLlvm(
        "fn one(): i32 { return 1; }\n"
        "fn two(): i32 { return one() + one(); }\n"
        "print(two());");
    assert(contains(llvm, "define i64 @one()"));
    assert(contains(llvm, "define i64 @two()"));
    assert(contains(llvm, "call i64 @one()"));
}

}  // namespace

void runLlvmTests() {
    testArithmeticFunction();
    testControlFlowEmitsBlocks();
    testLoopEmitsBackEdge();
    testLiteralConcatenationFoldsAway();
    testRuntimeConcatUsesGlobals();
    testDoublesUseBitPatterns();
    testDirectNilPrintUsesNilAwareRuntime();
    testRecursionResolves();
    testEveryFunctionIsEmitted();
}
