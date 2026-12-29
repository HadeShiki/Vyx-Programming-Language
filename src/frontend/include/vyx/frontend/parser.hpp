#pragma once

#include "vyx/frontend/ast.hpp"
#include "vyx/frontend/token.hpp"
#include "vyx/support/diagnostic.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vyx {

class Parser {
public:
    Parser(std::vector<Token> tokens, DiagnosticEngine& diagnostics);

    ast::Module parseModule();
    bool hasErrors() const { return hadError_; }

private:
    const Token& peek() const;
    const Token& previous() const;
    Token advance();
    bool check(TokenKind kind) const;
    bool match(TokenKind kind);
    Token matchOrError(TokenKind kind, const char* message);
    void synchronize();
    void errorAt(const Token& token, const std::string& message);
    std::unique_ptr<ast::LiteralExpr> fallbackLiteral();
    void skipToStatementEnd();

    std::unique_ptr<ast::BaseStmt> parseStatement();
    std::unique_ptr<ast::BaseStmt> parseLet(bool isConst = false);
    std::unique_ptr<ast::BaseStmt> parseImport();
    std::unique_ptr<ast::BaseStmt> parseReturn();
    std::unique_ptr<ast::BaseStmt> parseIf();
    std::unique_ptr<ast::BaseStmt> parseWhile();
    std::unique_ptr<ast::BaseStmt> parseTry();
    std::unique_ptr<ast::BaseStmt> parseDoWhile();
    std::unique_ptr<ast::BaseStmt> parseFor();
    std::unique_ptr<ast::BaseStmt> parseBreak();
    std::unique_ptr<ast::BaseStmt> parseContinue();
    std::unique_ptr<ast::BaseStmt> parseSpawn();
    std::unique_ptr<ast::BaseStmt> parseYield();
    std::unique_ptr<ast::BaseStmt> parseEnum();
    std::unique_ptr<ast::BaseStmt> parseStruct();
    std::unique_ptr<ast::BlockStmt> parseBlock();
    std::unique_ptr<ast::BlockStmt> parseBody();
    std::unique_ptr<ast::BlockStmt> parseBodyImpl();
    std::unique_ptr<ast::BaseExpr> parseExpression();
    std::unique_ptr<ast::BaseExpr> parseConditional();
    std::unique_ptr<ast::BaseExpr> parseConditionalImpl();
    std::unique_ptr<ast::BaseExpr> parseOr();
    std::unique_ptr<ast::BaseExpr> parseAnd();
    std::unique_ptr<ast::BaseExpr> parseEquality();
    std::unique_ptr<ast::BaseExpr> parseComparison();
    std::unique_ptr<ast::BaseExpr> parseTerm();
    std::unique_ptr<ast::BaseExpr> parseFactor();
    std::unique_ptr<ast::BaseExpr> parseUnary();
    std::unique_ptr<ast::BaseExpr> parseCall();
    std::unique_ptr<ast::BaseExpr> parsePrimary();
    ast::FunctionDecl parseFunction();
    ast::ExternLibDecl parseExternLib();
    std::string parseTypeName();
    std::optional<ast::Attribute> parseAttribute();

    std::vector<Token> tokens_;
    DiagnosticEngine& diagnostics_;
    std::size_t current_ = 0;
    bool hadError_ = false;
    bool depthFailure_ = false;
    int depth_ = 0;
};

}
