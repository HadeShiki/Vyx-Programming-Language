#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <cassert>
#include <string>

namespace {

vyx::ast::Module parseSource(const std::string& text) {
    vyx::SourceBuffer source("t.vyx", text);
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    vyx::Parser parser(lexer.scanAll(), diagnostics);
    return parser.parseModule();
}

void testLetAndPrint() {
    auto module = parseSource("let answer: i32 = 40 + 2;\nprint(answer);");
    assert(module.statements.size() == 2);
    assert(module.functions.empty());
}

void testFunction() {
    auto module = parseSource("fn twice(x: i32): i32 { return x * 2; }");
    assert(module.functions.size() == 1);
    assert(module.functions[0].name == "twice");
    assert(module.functions[0].parameters.size() == 1);
    assert(module.functions[0].parameters[0].name == "x");
}

void testIfElse() {
    auto module = parseSource("if (true) { let a = 1; } else { let b = 2; }");
    assert(module.statements.size() == 1);
}

}

void runParserTests() {
    testLetAndPrint();
    testFunction();
    testIfElse();
}
