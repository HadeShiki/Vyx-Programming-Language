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

void testWhile() {
    auto module = parseSource("while (true) { let x = 1; }");
    assert(module.statements.size() == 1);
    auto* whileStmt = dynamic_cast<vyx::ast::WhileStmt*>(module.statements[0].get());
    assert(whileStmt != nullptr);
    assert(whileStmt->body != nullptr);
    assert(whileStmt->body->statements.size() == 1);
}

void testFor() {
    auto module = parseSource("for (let i = 0; i < 10; i = i + 1) { let x = 1; }");
    assert(module.statements.size() == 1);
    auto* forStmt = dynamic_cast<vyx::ast::ForStmt*>(module.statements[0].get());
    assert(forStmt != nullptr);
    assert(forStmt->init != nullptr);
    assert(forStmt->condition != nullptr);
    assert(forStmt->update != nullptr);
    assert(forStmt->body != nullptr);
}

void testBreakContinue() {
    auto module = parseSource("while (true) { break; continue; }");
    assert(module.statements.size() == 1);
    auto* whileStmt = dynamic_cast<vyx::ast::WhileStmt*>(module.statements[0].get());
    assert(whileStmt != nullptr);
    assert(whileStmt->body->statements.size() == 2);
    assert(dynamic_cast<vyx::ast::BreakStmt*>(whileStmt->body->statements[0].get()) != nullptr);
    assert(dynamic_cast<vyx::ast::ContinueStmt*>(whileStmt->body->statements[1].get()) != nullptr);
}

void testStructDecl() {
    auto module = parseSource("struct Point { x: i32, y: i32 };");
    assert(module.statements.size() == 1);
    auto* structDecl = dynamic_cast<vyx::ast::StructDecl*>(module.statements[0].get());
    assert(structDecl != nullptr);
    assert(structDecl->name == "Point");
    assert(structDecl->fields.size() == 2);
    assert(structDecl->fields[0].name == "x");
    assert(structDecl->fields[1].name == "y");
}

void testFieldAccess() {
    auto module = parseSource("let p: Point; p.x = 10; print(p.x);");
    assert(module.statements.size() == 3);
    auto* fieldAssign = dynamic_cast<vyx::ast::FieldAssignStmt*>(module.statements[1].get());
    assert(fieldAssign != nullptr);
    assert(fieldAssign->field == "x");

    /* print(p.x) parses as an expression statement wrapping a call. */
    auto* exprStmt = dynamic_cast<vyx::ast::ExprStmt*>(module.statements[2].get());
    assert(exprStmt != nullptr);
    auto* call = dynamic_cast<vyx::ast::CallExpr*>(exprStmt->expression.get());
    assert(call != nullptr);
    assert(call->callee == "print");
    assert(call->arguments.size() == 1);
    auto* fieldAccess = dynamic_cast<vyx::ast::FieldAccessExpr*>(call->arguments[0].get());
    assert(fieldAccess != nullptr);
    assert(fieldAccess->field == "x");
}

}

void runParserTests() {
    testLetAndPrint();
    testFunction();
    testIfElse();
    testWhile();
    testFor();
    testBreakContinue();
    testStructDecl();
    testFieldAccess();
}
