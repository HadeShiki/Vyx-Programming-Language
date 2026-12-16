#include "vyx/frontend/lexer.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <cassert>
#include <string>
#include <vector>

namespace {

void testTokenKinds() {
    vyx::SourceBuffer source("t.vyx", "let x: i32 = 42 + 1;");
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    auto tokens = lexer.scanAll();
    assert(tokens[0].kind == vyx::TokenKind::Let);
    assert(tokens[1].kind == vyx::TokenKind::Identifier);
    assert(tokens[1].lexeme == "x");
    assert(tokens[2].kind == vyx::TokenKind::Colon);
    assert(tokens[3].kind == vyx::TokenKind::Identifier);
    assert(tokens[3].lexeme == "i32");
    assert(tokens[4].kind == vyx::TokenKind::Equal);
    assert(tokens[5].kind == vyx::TokenKind::IntLiteral);
    assert(tokens[5].lexeme == "42");
    assert(tokens[6].kind == vyx::TokenKind::Plus);
    assert(tokens[7].kind == vyx::TokenKind::IntLiteral);
    assert(tokens[7].lexeme == "1");
    assert(tokens[8].kind == vyx::TokenKind::Semi);
    assert(tokens[9].kind == vyx::TokenKind::End);
    assert(!diagnostics.hasErrors());
}

void testStringLiteral() {
    vyx::SourceBuffer source("t.vyx", "\"hello world\";");
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    auto tokens = lexer.scanAll();
    assert(tokens[0].kind == vyx::TokenKind::StringLiteral);
    std::string decoded = vyx::Lexer::decodeString(tokens[0].lexeme);
    assert(decoded == "hello world");
    assert(!diagnostics.hasErrors());
}

void testOperators() {
    vyx::SourceBuffer source("t.vyx", "== != <= >= && || ! -");
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    auto tokens = lexer.scanAll();
    assert(tokens[0].kind == vyx::TokenKind::EqualEqual);
    assert(tokens[1].kind == vyx::TokenKind::BangEqual);
    assert(tokens[2].kind == vyx::TokenKind::LtEqual);
    assert(tokens[3].kind == vyx::TokenKind::GtEqual);
    assert(tokens[4].kind == vyx::TokenKind::AndAnd);
    assert(tokens[5].kind == vyx::TokenKind::OrOr);
    assert(tokens[6].kind == vyx::TokenKind::Bang);
    assert(tokens[7].kind == vyx::TokenKind::Minus);
    assert(tokens[8].kind == vyx::TokenKind::End);
    assert(!diagnostics.hasErrors());
}

void testLoopKeywords() {
    vyx::SourceBuffer source("t.vyx", "while for break continue;");
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    auto tokens = lexer.scanAll();
    assert(tokens[0].kind == vyx::TokenKind::While);
    assert(tokens[1].kind == vyx::TokenKind::For);
    assert(tokens[2].kind == vyx::TokenKind::Break);
    assert(tokens[3].kind == vyx::TokenKind::Continue);
    assert(tokens[4].kind == vyx::TokenKind::Semi);
    assert(tokens[5].kind == vyx::TokenKind::End);
    assert(!diagnostics.hasErrors());
}

void testStructKeyword() {
    vyx::SourceBuffer source("t.vyx", "struct Point;");
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    auto tokens = lexer.scanAll();
    assert(tokens[0].kind == vyx::TokenKind::Struct);
    assert(tokens[1].kind == vyx::TokenKind::Identifier);
    assert(tokens[1].lexeme == "Point");
    assert(tokens[2].kind == vyx::TokenKind::Semi);
    assert(tokens[3].kind == vyx::TokenKind::End);
    assert(!diagnostics.hasErrors());
}

void testComments() {
    vyx::SourceBuffer source("t.vyx", "let x = 1; // line comment\nlet y = 2; /* block */;");
    vyx::DiagnosticEngine diagnostics(&source);
    vyx::Lexer lexer(source, diagnostics);
    auto tokens = lexer.scanAll();
    assert(tokens[0].kind == vyx::TokenKind::Let);
    assert(tokens[3].kind == vyx::TokenKind::IntLiteral);
    assert(tokens[4].kind == vyx::TokenKind::Semi);
    assert(tokens[5].kind == vyx::TokenKind::Let);
    assert(tokens.back().kind == vyx::TokenKind::End);
    assert(!diagnostics.hasErrors());
}

}

void runLexerTests() {
    testTokenKinds();
    testStringLiteral();
    testOperators();
    testLoopKeywords();
    testStructKeyword();
    testComments();
}
