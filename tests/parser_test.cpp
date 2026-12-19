#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include "test_util.hpp"

#include <cassert>
#include <random>
#include <string>
#include <vector>

namespace {

vyx::ast::Module parseSource(const std::string& text) {
    vyx::SourceBuffer source("t.vyx", text);
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    vyx::Parser parser(lexer.scanAll(), diagnostics);
    return parser.parseModule();
}

struct Parsed {
    vyx::ast::Module module;
    bool hasErrors = false;
    std::string rendered;
};

Parsed parseSourceChecked(const std::string& text) {
    vyx::SourceBuffer source("t.vyx", text);
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    vyx::Parser parser(lexer.scanAll(), diagnostics);
    Parsed result;
    result.module = parser.parseModule();
    result.hasErrors = diagnostics.hasErrors();
    result.rendered = diagnostics.render();
    return result;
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

void testDeepUnaryNestingReportsCleanly() {
    const std::string source = std::string(100000, '!') + "true;";
    const Parsed parsed = parseSourceChecked(source);
    testutil::check(parsed.hasErrors, "deep unary chain reports an error");
    testutil::check(parsed.rendered.find("expression nesting too deep") != std::string::npos,
                    "deep unary chain reports an expression nesting error");
    testutil::check(parsed.module.statements.size() == 1, "deep unary chain yields one statement");
}

void testDeepParenNestingReportsCleanly() {
    const std::string source = "let x = " + std::string(100000, '(') + "1" +
                              std::string(100000, ')') + ";";
    const Parsed parsed = parseSourceChecked(source);
    testutil::check(parsed.hasErrors, "deep paren chain reports an error");
    testutil::check(parsed.rendered.find("expression nesting too deep") != std::string::npos,
                    "deep paren chain reports an expression nesting error");
    testutil::check(parsed.module.statements.size() == 1, "deep paren chain yields one statement");
}

void testModerateNestingParses() {
    std::string expression = "1";
    for (int i = 0; i < 400; ++i) expression = "(" + expression + ")";
    const Parsed parsed = parseSourceChecked("let x = " + expression + ";\nprint(x);");
    testutil::check(!parsed.hasErrors, "moderate nesting parses without errors");
    testutil::check(parsed.module.statements.size() == 2, "moderate nesting yields two statements");
}

void testSyntaxErrorRecoversCleanly() {
    const Parsed parsed = parseSourceChecked("let x = ;\nprint(2);");
    testutil::check(parsed.hasErrors, "syntax error reports an error");
    testutil::check(parsed.rendered.find("expected an expression") != std::string::npos,
                    "syntax error reports a precise message");
    testutil::check(parsed.module.statements.size() == 1,
                    "parser recovers and terminates without a cascade");
}

void testFuzzParsing() {
    std::mt19937 rng(0x5EED1234u);
    const std::vector<std::string> tokens = {
        "fn", "let", "if", "else", "while", "for", "return", "print", "struct",
        "(", ")", "{", "}", ";", ",", ":", "+", "-", "*", "/", "%",
        "=", "==", "!=", "<", ">", "<=", ">=", "!", "&", "|", "&&", "||",
        "i32", "string", "bool", "true", "false", "x", "y", "1", "0", "2",
        "import", "\"s\""};

    for (int iteration = 0; iteration < 300; ++iteration) {
        const int length = static_cast<int>(rng() % 80);
        std::string input;
        input.reserve(static_cast<std::size_t>(length) + 2004);
        for (int i = 0; i < length; ++i) input += tokens[rng() % tokens.size()];
        if (iteration % 25 == 0) input.append(2000, '!');
        if (iteration % 37 == 0) input.append(2000, '(');

        const Parsed parsed = parseSourceChecked(input);
        if (parsed.hasErrors) (void)parsed.rendered;
    }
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
    testDeepUnaryNestingReportsCleanly();
    testDeepParenNestingReportsCleanly();
    testModerateNestingParses();
    testSyntaxErrorRecoversCleanly();
    testFuzzParsing();
}
