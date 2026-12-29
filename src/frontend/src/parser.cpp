#include "vyx/frontend/parser.hpp"
#include "vyx/frontend/lexer.hpp"

#include <charconv>
#include <cstdlib>
#include <limits>
#include <system_error>

namespace vyx {

Parser::Parser(std::vector<Token> tokens, DiagnosticEngine& diagnostics)
    : tokens_(std::move(tokens)), diagnostics_(diagnostics) {}

const Token& Parser::peek() const {
    return tokens_[current_];
}

const Token& Parser::previous() const {
    return tokens_[current_ - 1];
}

Token Parser::advance() {
    Token token = tokens_[current_];
    if (current_ + 1 < tokens_.size()) ++current_;
    return token;
}

bool Parser::check(TokenKind kind) const {
    return peek().kind == kind;
}

bool Parser::match(TokenKind kind) {
    if (!check(kind)) return false;
    advance();
    return true;
}

Token Parser::matchOrError(TokenKind kind, const char* message) {
    if (check(kind)) return advance();
    errorAt(peek(), message);
    return peek();
}

void Parser::synchronize() {
    advance();
    while (!check(TokenKind::End)) {
        if (previous().kind == TokenKind::Semi) return;
        switch (peek().kind) {
        case TokenKind::Let:
        case TokenKind::Fn:
        case TokenKind::Return:
        case TokenKind::If:
            return;
        default:
            break;
        }
        advance();
    }
}

void Parser::errorAt(const Token& token, const std::string& message) {
    if (depthFailure_) return;
    hadError_ = true;
    diagnostics_.error(token.location, message);
}

std::unique_ptr<ast::LiteralExpr> Parser::fallbackLiteral() {
    auto literal = std::make_unique<ast::LiteralExpr>();
    literal->location = peek().location;
    literal->value = std::monostate{};
    return literal;
}

void Parser::skipToStatementEnd() {
    while (!check(TokenKind::End)) {
        if (peek().kind == TokenKind::Semi || peek().kind == TokenKind::RBrace) return;
        advance();
    }
}

ast::Module Parser::parseModule() {
    ast::Module module;

    /* Top-of-file attributes: ![name(args)] ... stacked before any code. */
    while (check(TokenKind::Bang)) {
        auto attr = parseAttribute();
        if (attr.has_value()) module.attributes.push_back(std::move(attr.value()));
        if (hadError_) break;
    }

    while (!check(TokenKind::End)) {
        depthFailure_ = false;
        if (check(TokenKind::Extern)) {
            auto lib = parseExternLib();
            module.externLibs.push_back(std::move(lib));
        } else if (check(TokenKind::Fn)) {
            /* Function-level attributes #[attr] ... stacked before fn. */
            std::vector<ast::Attribute> fnAttrs;
            while (check(TokenKind::Bang)) {
                auto attr = parseAttribute();
                if (attr.has_value()) fnAttrs.push_back(std::move(attr.value()));
                if (hadError_) break;
            }
            auto fn = parseFunction();
            fn.attributes = std::move(fnAttrs);
            module.functions.push_back(std::move(fn));
        } else {
            auto stmt = parseStatement();
            if (stmt) module.statements.push_back(std::move(stmt));
        }
        if (hadError_) synchronize();
    }
    return module;
}

std::string Parser::parseTypeName() {
    Token token = matchOrError(TokenKind::Identifier, "expected a type name");
    std::string name(token.lexeme);
    if (match(TokenKind::Lt)) {
        name += '<';
        if (!check(TokenKind::Gt)) {
            while (true) {
                name += parseTypeName();
                if (!match(TokenKind::Comma)) break;
                name += ',';
            }
        }
        matchOrError(TokenKind::Gt, "expected '>' after type arguments");
        name += '>';
    }
    while (match(TokenKind::Question)) name += '?';
    return name;
}

ast::FunctionDecl Parser::parseFunction() {
    Token keyword = advance();
    ast::FunctionDecl fn;
    fn.location = keyword.location;
    Token name = matchOrError(TokenKind::Identifier, "expected a function name");
    fn.name = std::string(name.lexeme);
    fn.location = name.location;
    if (match(TokenKind::Lt)) {
        if (!check(TokenKind::Gt)) {
            while (true) {
                Token typeParam = matchOrError(TokenKind::Identifier, "expected a type parameter name");
                if (typeParam.kind == TokenKind::Identifier)
                    fn.typeParameters.push_back(std::string(typeParam.lexeme));
                if (!match(TokenKind::Comma)) break;
            }
        }
        matchOrError(TokenKind::Gt, "expected '>' after type parameters");
    }
    matchOrError(TokenKind::LParen, "expected '(' after function name");
    if (!check(TokenKind::RParen)) {
        while (true) {
            Token paramName = matchOrError(TokenKind::Identifier, "expected a parameter name");
            ast::Parameter parameter;
            parameter.name = std::string(paramName.lexeme);
            parameter.location = paramName.location;
            if (match(TokenKind::Colon)) {
                parameter.annotation = parseTypeName();
            }
            fn.parameters.push_back(std::move(parameter));
            if (!match(TokenKind::Comma)) break;
        }
    }
    matchOrError(TokenKind::RParen, "expected ')' after parameters");
    if (match(TokenKind::Colon)) {
        fn.returnAnnotation = parseTypeName();
    }
    fn.body = parseBlock();
    return fn;
}

/* extern lib "path" { fn name(params) -> ret; ... }
   Binds a shared library and declares the C functions it exports. Each fn
   name is the C symbol; the Vyx signature drives argument/result
   marshalling at the call. */
ast::ExternLibDecl Parser::parseExternLib() {
    ast::ExternLibDecl lib;
    lib.location = peek().location;
    matchOrError(TokenKind::Extern, "expected 'extern'");
    if (!match(TokenKind::Lib)) {
        diagnostics_.error(peek().location, "expected 'lib' after 'extern'");
        return lib;
    }
    Token pathToken = matchOrError(TokenKind::StringLiteral, "expected a library path string");
    std::string path = std::string(pathToken.lexeme);
    // Strip surrounding quotes if the lexer keeps them in the lexeme.
    if (path.size() >= 2 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
    lib.path = path;
    lib.location = pathToken.location;
    matchOrError(TokenKind::LBrace, "expected '{' before the function list");
    while (!check(TokenKind::RBrace) && !check(TokenKind::End)) {
        depthFailure_ = false;
        if (check(TokenKind::Fn)) {
            ast::ExternFnDecl fn;
            fn.location = peek().location;
            matchOrError(TokenKind::Fn, "expected 'fn'");
            Token name = matchOrError(TokenKind::Identifier, "expected an extern function name");
            fn.name = std::string(name.lexeme);
            fn.location = name.location;
            matchOrError(TokenKind::LParen, "expected '(' after extern function name");
            if (!check(TokenKind::RParen)) {
                while (true) {
                    Token paramName = matchOrError(TokenKind::Identifier, "expected a parameter name");
                    ast::Parameter parameter;
                    parameter.name = std::string(paramName.lexeme);
                    parameter.location = paramName.location;
                    if (match(TokenKind::Colon)) parameter.annotation = parseTypeName();
                    fn.parameters.push_back(std::move(parameter));
                    if (!match(TokenKind::Comma)) break;
                }
            }
            matchOrError(TokenKind::RParen, "expected ')' after extern parameters");
            /* Return type: accept both the language's `:` and a `->` arrow. */
            if (match(TokenKind::Colon) || (match(TokenKind::Minus) && match(TokenKind::Gt))) {
                fn.returnAnnotation = parseTypeName();
            }
            lib.functions.push_back(std::move(fn));
            if (!match(TokenKind::Semi)) synchronize();
        } else {
            diagnostics_.error(peek().location, "expected 'fn' in extern lib block");
            synchronize();
        }
        if (hadError_) break;
    }
    matchOrError(TokenKind::RBrace, "expected '}' to close extern lib");
    return lib;
}

std::unique_ptr<ast::BlockStmt> Parser::parseBlock() {
    Token open = matchOrError(TokenKind::LBrace, "expected '{'");
    auto block = std::make_unique<ast::BlockStmt>();
    block->location = open.location;
    while (!check(TokenKind::RBrace) && !check(TokenKind::End)) {
        depthFailure_ = false;
        auto stmt = parseStatement();
        if (stmt) block->statements.push_back(std::move(stmt));
        if (hadError_) synchronize();
    }
    matchOrError(TokenKind::RBrace, "expected '}'");
    return block;
}

std::unique_ptr<ast::BlockStmt> Parser::parseBody() {
    if (++depth_ > 512) {
        diagnostics_.error(peek().location, "statement nesting too deep");
        --depth_;
        int seen = 0;
        do {
            Token t = advance();
            if (t.kind == TokenKind::LBrace) ++seen;
            else if (t.kind == TokenKind::RBrace) --seen;
        } while (seen > 0 && !check(TokenKind::End));
        return std::make_unique<ast::BlockStmt>();
    }
    auto result = parseBodyImpl();
    --depth_;
    return result;
}

std::unique_ptr<ast::BlockStmt> Parser::parseBodyImpl() {
    if (check(TokenKind::LBrace)) return parseBlock();
    auto block = std::make_unique<ast::BlockStmt>();
    block->location = peek().location;
    if (auto stmt = parseStatement()) block->statements.push_back(std::move(stmt));
    return block;
}

std::unique_ptr<ast::BaseStmt> Parser::parseLet(bool isConst) {
    Token keyword = advance();
    Token nameTok = matchOrError(TokenKind::Identifier, "expected a variable name after 'let'");
    auto stmt = std::make_unique<ast::LetStmt>();
    stmt->location = keyword.location;
    stmt->name = std::string(nameTok.lexeme);
    stmt->nameLocation = nameTok.location;
    stmt->isConst = isConst;
    if (match(TokenKind::Colon)) {
        stmt->annotation = parseTypeName();
    }
    if (match(TokenKind::Equal)) {
        stmt->initializer = parseExpression();
    }
    match(TokenKind::Semi);
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseImport() {
    Token keyword = advance();
    Token pathTok = matchOrError(TokenKind::StringLiteral, "expected a string literal after 'import'");
    auto stmt = std::make_unique<ast::ImportStmt>();
    stmt->location = keyword.location;
    stmt->path = vyx::Lexer::decodeString(pathTok.lexeme);
    stmt->pathLocation = pathTok.location;
    matchOrError(TokenKind::Semi, "expected ';' after import path");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseReturn() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::ReturnStmt>();
    stmt->location = keyword.location;
    if (!check(TokenKind::Semi)) {
        stmt->value = parseExpression();
    }
    match(TokenKind::Semi);
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseIf() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::IfStmt>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::LParen, "expected '(' after 'if'");
    stmt->condition = parseExpression();
    matchOrError(TokenKind::RParen, "expected ')' after if condition");
    stmt->thenBranch = parseBody();
    if (match(TokenKind::Else)) {
        stmt->elseBranch = parseBody();
    }
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseWhile() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::WhileStmt>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::LParen, "expected '(' after 'while'");
    stmt->condition = parseExpression();
    matchOrError(TokenKind::RParen, "expected ')' after while condition");
    stmt->body = parseBody();
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseTry() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::TryStmt>();
    stmt->location = keyword.location;
    stmt->tryBody = parseBlock();
    matchOrError(TokenKind::Catch, "expected 'catch' after try block");
    stmt->catchBody = parseBlock();
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseDoWhile() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::DoWhileStmt>();
    stmt->location = keyword.location;
    stmt->body = parseBody();
    matchOrError(TokenKind::While, "expected 'while' after do-while body");
    matchOrError(TokenKind::LParen, "expected '(' after 'while'");
    stmt->condition = parseExpression();
    matchOrError(TokenKind::RParen, "expected ')' after do-while condition");
    matchOrError(TokenKind::Semi, "expected ';' after do-while");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseFor() {
    Token keyword = advance();
    if (check(TokenKind::Identifier) && current_ + 1 < tokens_.size() &&
        tokens_[current_ + 1].kind == TokenKind::In) {
        Token varTok = advance();
        advance();
        auto stmt = std::make_unique<ast::ForInStmt>();
        stmt->location = keyword.location;
        stmt->varName = std::string(varTok.lexeme);
        stmt->varLocation = varTok.location;
        stmt->iterable = parseExpression();
        stmt->body = parseBody();
        return stmt;
    }
    auto stmt = std::make_unique<ast::ForStmt>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::LParen, "expected '(' after 'for'");
    if (!check(TokenKind::Semi)) {
        stmt->init = parseStatement();
        if (check(TokenKind::Semi)) advance();
    } else {
        advance();
    }
    if (!check(TokenKind::Semi)) {
        stmt->condition = parseExpression();
    }
    matchOrError(TokenKind::Semi, "expected ';' after for condition");
    if (!check(TokenKind::RParen)) {
        stmt->update = parseStatement();
    }
    matchOrError(TokenKind::RParen, "expected ')' after for clauses");
    stmt->body = parseBody();
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseBreak() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::BreakStmt>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::Semi, "expected ';' after 'break'");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseContinue() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::ContinueStmt>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::Semi, "expected ';' after 'continue'");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseSpawn() {
    Token keyword = advance();
    /* spawn <call>; the spawned expression should be a function call. */
    auto call = parseExpression();
    auto stmt = std::make_unique<ast::SpawnStmt>();
    stmt->location = keyword.location;
    stmt->call = std::move(call);
    matchOrError(TokenKind::Semi, "expected ';' after 'spawn'");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseYield() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::YieldStmt>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::Semi, "expected ';' after 'yield'");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseStruct() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::StructDecl>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::Identifier, "expected struct name after 'struct'");
    stmt->name = std::string(previous().lexeme);
    if (match(TokenKind::Lt)) {
        if (!check(TokenKind::Gt)) {
            while (true) {
                Token typeParam = matchOrError(TokenKind::Identifier, "expected a type parameter name");
                if (typeParam.kind == TokenKind::Identifier)
                    stmt->typeParameters.push_back(std::string(typeParam.lexeme));
                if (!match(TokenKind::Comma)) break;
            }
        }
        matchOrError(TokenKind::Gt, "expected '>' after type parameters");
    }
    matchOrError(TokenKind::LBrace, "expected '{' after struct name");
    while (!check(TokenKind::RBrace) && !check(TokenKind::End)) {
        ast::StructField field;
        matchOrError(TokenKind::Identifier, "expected field name");
        field.name = std::string(previous().lexeme);
        field.location = previous().location;
        matchOrError(TokenKind::Colon, "expected ':' after field name");
        field.annotation = parseTypeName();
        stmt->fields.push_back(std::move(field));
        if (!match(TokenKind::Comma)) break;
    }
    matchOrError(TokenKind::RBrace, "expected '}' to close struct");
    matchOrError(TokenKind::Semi, "expected ';' after struct");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseEnum() {
    Token keyword = advance();
    auto stmt = std::make_unique<ast::EnumDecl>();
    stmt->location = keyword.location;
    matchOrError(TokenKind::Identifier, "expected enum name after 'enum'");
    stmt->name = std::string(previous().lexeme);
    if (match(TokenKind::Lt)) {
        if (!check(TokenKind::Gt)) {
            while (true) {
                Token typeParam = matchOrError(TokenKind::Identifier, "expected a type parameter name");
                if (typeParam.kind == TokenKind::Identifier)
                    stmt->typeParameters.push_back(std::string(typeParam.lexeme));
                if (!match(TokenKind::Comma)) break;
            }
        }
        matchOrError(TokenKind::Gt, "expected '>' after type parameters");
    }
    matchOrError(TokenKind::LBrace, "expected '{' after enum name");
    while (!check(TokenKind::RBrace) && !check(TokenKind::End)) {
        ast::EnumVariant variant;
        matchOrError(TokenKind::Identifier, "expected variant name");
        variant.name = std::string(previous().lexeme);
        stmt->variants.push_back(std::move(variant));
        if (!match(TokenKind::Comma)) break;
    }
    matchOrError(TokenKind::RBrace, "expected '}' to close enum");
    matchOrError(TokenKind::Semi, "expected ';' after enum");
    return stmt;
}

std::unique_ptr<ast::BaseStmt> Parser::parseStatement() {
    if (check(TokenKind::Let)) return parseLet(false);
    if (check(TokenKind::Const)) return parseLet(true);
    if (check(TokenKind::Import)) return parseImport();
    if (check(TokenKind::Return)) return parseReturn();
    if (check(TokenKind::If)) return parseIf();
    if (check(TokenKind::While)) return parseWhile();
    if (check(TokenKind::Try)) return parseTry();
    if (check(TokenKind::Do)) return parseDoWhile();
    if (check(TokenKind::For)) return parseFor();
    if (check(TokenKind::Break)) return parseBreak();
    if (check(TokenKind::Continue)) return parseContinue();
    if (check(TokenKind::Spawn)) return parseSpawn();
    if (check(TokenKind::Yield)) return parseYield();
    if (check(TokenKind::Enum)) return parseEnum();
    if (check(TokenKind::Struct)) return parseStruct();
    if (check(TokenKind::LBrace)) return parseBlock();
    if (check(TokenKind::Identifier) && current_ + 1 < tokens_.size() && tokens_[current_ + 1].kind == TokenKind::Equal) {
        Token nameTok = advance();
        advance();
        auto stmt = std::make_unique<ast::AssignStmt>();
        stmt->location = nameTok.location;
        stmt->name = std::string(nameTok.lexeme);
        stmt->nameLocation = nameTok.location;
        stmt->value = parseExpression();
        match(TokenKind::Semi);
        return stmt;
    }
    // Field assignment: obj.field = value;
    if (check(TokenKind::Identifier) && current_ + 3 < tokens_.size() &&
        tokens_[current_ + 1].kind == TokenKind::Dot &&
        tokens_[current_ + 2].kind == TokenKind::Identifier &&
        tokens_[current_ + 3].kind == TokenKind::Equal) {
        Token objTok = advance();
        advance();  // dot
        Token fieldTok = advance();
        advance();  // =
        auto stmt = std::make_unique<ast::FieldAssignStmt>();
        stmt->location = objTok.location;
        auto objExpr = std::make_unique<ast::IdentifierExpr>();
        objExpr->location = objTok.location;
        objExpr->name = std::string(objTok.lexeme);
        stmt->object = std::move(objExpr);
        stmt->field = std::string(fieldTok.lexeme);
        stmt->fieldLocation = fieldTok.location;
        stmt->value = parseExpression();
        match(TokenKind::Semi);
        return stmt;
    }
    if (check(TokenKind::Identifier)) {
        const std::size_t targetStart = current_;
        auto target = parseExpression();
        const SourceLocation targetLocation = target->location;
        const char* compoundOp = nullptr;
        switch (peek().kind) {
        case TokenKind::PlusEqual: compoundOp = "+"; break;
        case TokenKind::MinusEqual: compoundOp = "-"; break;
        case TokenKind::StarEqual: compoundOp = "*"; break;
        case TokenKind::SlashEqual: compoundOp = "/"; break;
        case TokenKind::PercentEqual: compoundOp = "%"; break;
        default: break;
        }
        if (match(TokenKind::Equal) || compoundOp) {
            std::unique_ptr<ast::BaseExpr> value;
            if (compoundOp) {
                current_ = targetStart;
                auto readTarget = parseExpression();
                advance();
                auto combined = std::make_unique<ast::BinaryExpr>();
                combined->location = targetLocation;
                combined->op = compoundOp;
                combined->left = std::move(readTarget);
                combined->right = parseExpression();
                value = std::move(combined);
            } else {
                value = parseExpression();
            }
            match(TokenKind::Semi);
            if (auto* ident = dynamic_cast<ast::IdentifierExpr*>(target.get())) {
                auto stmt = std::make_unique<ast::AssignStmt>();
                stmt->location = targetLocation;
                stmt->name = ident->name;
                stmt->nameLocation = ident->location;
                stmt->value = std::move(value);
                return stmt;
            }
            if (auto* index = dynamic_cast<ast::ArrayIndexExpr*>(target.get())) {
                auto stmt = std::make_unique<ast::ArrayAssignStmt>();
                stmt->location = targetLocation;
                stmt->object = std::move(index->object);
                stmt->index = std::move(index->index);
                stmt->value = std::move(value);
                return stmt;
            }
            if (auto* field = dynamic_cast<ast::FieldAccessExpr*>(target.get())) {
                auto stmt = std::make_unique<ast::FieldAssignStmt>();
                stmt->location = targetLocation;
                stmt->object = std::move(field->object);
                stmt->field = field->field;
                stmt->fieldLocation = field->fieldLocation;
                stmt->value = std::move(value);
                return stmt;
            }
            diagnostics_.error(targetLocation, "invalid assignment target");
            auto stmt = std::make_unique<ast::ExprStmt>();
            stmt->location = targetLocation;
            stmt->expression = std::move(value);
            return stmt;
        }
        auto stmt = std::make_unique<ast::ExprStmt>();
        stmt->location = targetLocation;
        stmt->expression = std::move(target);
        match(TokenKind::Semi);
        return stmt;
    }
    auto stmt = std::make_unique<ast::ExprStmt>();
    stmt->location = peek().location;
    stmt->expression = parseExpression();
    match(TokenKind::Semi);
    return stmt;
}

std::unique_ptr<ast::BaseExpr> Parser::parseExpression() {
    return parseConditional();
}

std::unique_ptr<ast::BaseExpr> Parser::parseConditional() {
    if (depthFailure_) { skipToStatementEnd(); return fallbackLiteral(); }
    if (++depth_ > 512) {
        diagnostics_.error(peek().location, "expression nesting too deep");
        depthFailure_ = true;
        --depth_;
        skipToStatementEnd();
        return fallbackLiteral();
    }
    auto result = parseConditionalImpl();
    --depth_;
    return result;
}

std::unique_ptr<ast::BaseExpr> Parser::parseConditionalImpl() {
    auto condition = parseOr();
    if (!match(TokenKind::Question)) return condition;
    Token question = previous();
    auto expr = std::make_unique<ast::ConditionalExpr>();
    expr->location = question.location;
    expr->condition = std::move(condition);
    expr->thenExpr = parseExpression();
    matchOrError(TokenKind::Colon, "expected ':' in conditional expression");
    expr->elseExpr = parseConditional();
    return expr;
}

std::unique_ptr<ast::BaseExpr> Parser::parseOr() {
    auto left = parseAnd();
    while (match(TokenKind::OrOr)) {
        Token op = previous();
        auto expr = std::make_unique<ast::BinaryExpr>();
        expr->location = op.location;
        expr->op = std::string(op.lexeme);
        expr->left = std::move(left);
        expr->right = parseAnd();
        left = std::move(expr);
    }
    return left;
}

std::unique_ptr<ast::BaseExpr> Parser::parseAnd() {
    auto left = parseEquality();
    while (match(TokenKind::AndAnd)) {
        Token op = previous();
        auto expr = std::make_unique<ast::BinaryExpr>();
        expr->location = op.location;
        expr->op = std::string(op.lexeme);
        expr->left = std::move(left);
        expr->right = parseEquality();
        left = std::move(expr);
    }
    return left;
}

std::unique_ptr<ast::BaseExpr> Parser::parseEquality() {
    auto left = parseComparison();
    while (check(TokenKind::EqualEqual) || check(TokenKind::BangEqual)) {
        Token op = advance();
        auto expr = std::make_unique<ast::BinaryExpr>();
        expr->location = op.location;
        expr->op = std::string(op.lexeme);
        expr->left = std::move(left);
        expr->right = parseComparison();
        left = std::move(expr);
    }
    return left;
}

std::unique_ptr<ast::BaseExpr> Parser::parseComparison() {
    auto left = parseTerm();
    while (check(TokenKind::Lt) || check(TokenKind::Gt) || check(TokenKind::LtEqual) || check(TokenKind::GtEqual)) {
        Token op = advance();
        auto expr = std::make_unique<ast::BinaryExpr>();
        expr->location = op.location;
        expr->op = std::string(op.lexeme);
        expr->left = std::move(left);
        expr->right = parseTerm();
        left = std::move(expr);
    }
    return left;
}

std::unique_ptr<ast::BaseExpr> Parser::parseTerm() {
    auto left = parseFactor();
    while (check(TokenKind::Plus) || check(TokenKind::Minus)) {
        Token op = advance();
        auto expr = std::make_unique<ast::BinaryExpr>();
        expr->location = op.location;
        expr->op = std::string(op.lexeme);
        expr->left = std::move(left);
        expr->right = parseFactor();
        left = std::move(expr);
    }
    return left;
}

std::unique_ptr<ast::BaseExpr> Parser::parseFactor() {
    auto left = parseUnary();
    while (check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::Percent)) {
        Token op = advance();
        auto expr = std::make_unique<ast::BinaryExpr>();
        expr->location = op.location;
        expr->op = std::string(op.lexeme);
        expr->left = std::move(left);
        expr->right = parseUnary();
        left = std::move(expr);
    }
    return left;
}

std::unique_ptr<ast::BaseExpr> Parser::parseUnary() {
    if (depthFailure_) { skipToStatementEnd(); return fallbackLiteral(); }
    if (check(TokenKind::Bang) || check(TokenKind::Minus)) {
        if (++depth_ > 512) {
            diagnostics_.error(peek().location, "expression nesting too deep");
            depthFailure_ = true;
            --depth_;
            skipToStatementEnd();
            return fallbackLiteral();
        }
        Token op = advance();
        auto expr = std::make_unique<ast::UnaryExpr>();
        expr->location = op.location;
        expr->op = std::string(op.lexeme);
        expr->operand = parseUnary();
        --depth_;
        return expr;
    }
    return parseCall();
}

std::unique_ptr<ast::BaseExpr> Parser::parseCall() {
    auto expr = parsePrimary();

    /* Generic enum variant access: Enum<Type>.Variant. */
    if (auto* ident = dynamic_cast<ast::IdentifierExpr*>(expr.get())) {
        if (check(TokenKind::Lt)) {
            std::size_t look = current_;
            int depth = 0;
            bool valid = true;
            bool sawType = false;
            while (look < tokens_.size()) {
                TokenKind kind = tokens_[look].kind;
                if (kind == TokenKind::Lt) {
                    ++depth;
                    ++look;
                } else if (kind == TokenKind::Gt) {
                    --depth;
                    ++look;
                    if (depth == 0) break;
                } else if (kind == TokenKind::Identifier || kind == TokenKind::Comma ||
                           kind == TokenKind::Question) {
                    if (kind == TokenKind::Identifier) sawType = true;
                    ++look;
                } else {
                    valid = false;
                    break;
                }
            }
            if (valid && depth == 0 && sawType && look < tokens_.size() &&
                tokens_[look].kind == TokenKind::Dot) {
                advance();
                std::string suffix = "<";
                if (!check(TokenKind::Gt)) {
                    while (true) {
                        suffix += parseTypeName();
                        if (!match(TokenKind::Comma)) break;
                    }
                }
                matchOrError(TokenKind::Gt, "expected '>' after type arguments");
                suffix += ">";
                ident->name += suffix;
            }
        }
    }

    for (;;) {
        if (match(TokenKind::Dot)) {
            Token fieldToken = advance();
            auto access = std::make_unique<ast::FieldAccessExpr>();
            access->location = fieldToken.location;
            access->object = std::move(expr);
            access->field = std::string(fieldToken.lexeme);
            access->fieldLocation = fieldToken.location;
            expr = std::move(access);
            continue;
        }
        if (match(TokenKind::Lbracket)) {
            Token bracketToken = previous();
            auto indexExpr = std::make_unique<ast::ArrayIndexExpr>();
            indexExpr->location = bracketToken.location;
            indexExpr->object = std::move(expr);
            indexExpr->index = parseExpression();
            matchOrError(TokenKind::Rbracket, "expected ']' after array index");
            expr = std::move(indexExpr);
            continue;
        }
        break;
    }

    // Handle function call: identifier(args)
    if (auto* ident = dynamic_cast<ast::IdentifierExpr*>(expr.get())) {
        if (check(TokenKind::LParen)) {
            advance();  // consume '('
            auto call = std::make_unique<ast::CallExpr>();
            call->location = ident->location;
            call->callee = ident->name;
            if (!check(TokenKind::RParen)) {
                while (true) {
                    call->arguments.push_back(parseExpression());
                    if (!match(TokenKind::Comma)) break;
                }
            }
            matchOrError(TokenKind::RParen, "expected ')' after arguments");
            return call;
        }
    }

    return expr;
}

std::unique_ptr<ast::BaseExpr> Parser::parsePrimary() {
    Token token = peek();
    switch (token.kind) {
    case TokenKind::IntLiteral: {
        advance();
        auto expr = std::make_unique<ast::LiteralExpr>();
        expr->location = token.location;
        std::int64_t parsed = 0;
        const char* begin = token.lexeme.data();
        const char* end = begin + token.lexeme.size();
        auto converted = std::from_chars(begin, end, parsed);
        if (converted.ec == std::errc::result_out_of_range) {
            diagnostics_.error(token.location, "integer literal out of range");
            parsed = std::numeric_limits<std::int64_t>::max();
        }
        expr->value = parsed;
        return expr;
    }
    case TokenKind::FloatLiteral: {
        advance();
        auto expr = std::make_unique<ast::LiteralExpr>();
        expr->location = token.location;
        expr->value = std::atof(std::string(token.lexeme).c_str());
        return expr;
    }
    case TokenKind::StringLiteral: {
        advance();
        auto expr = std::make_unique<ast::LiteralExpr>();
        expr->location = token.location;
        expr->value = Lexer::decodeString(token.lexeme);
        return expr;
    }
    case TokenKind::True: {
        advance();
        auto expr = std::make_unique<ast::LiteralExpr>();
        expr->location = token.location;
        expr->value = true;
        return expr;
    }
    case TokenKind::False: {
        advance();
        auto expr = std::make_unique<ast::LiteralExpr>();
        expr->location = token.location;
        expr->value = false;
        return expr;
    }
    case TokenKind::Nil: {
        advance();
        auto expr = std::make_unique<ast::LiteralExpr>();
        expr->location = token.location;
        expr->value = std::monostate{};
        return expr;
    }
    case TokenKind::Identifier: {
        advance();
        auto expr = std::make_unique<ast::IdentifierExpr>();
        expr->location = token.location;
        expr->name = std::string(token.lexeme);
        return expr;
    }
    case TokenKind::LParen: {
        advance();
        auto expr = parseExpression();
        matchOrError(TokenKind::RParen, "expected ')' after expression");
        return expr;
    }
    case TokenKind::Lbracket: {
        advance();
        auto expr = std::make_unique<ast::ArrayLiteralExpr>();
        expr->location = token.location;
        if (!check(TokenKind::Rbracket)) {
            while (true) {
                expr->elements.push_back(parseExpression());
                if (!match(TokenKind::Comma)) break;
            }
        }
        matchOrError(TokenKind::Rbracket, "expected ']' after array elements");
        return expr;
    }
    case TokenKind::LBrace: {
        advance();
        auto expr = std::make_unique<ast::DictLiteralExpr>();
        expr->location = token.location;
        if (!check(TokenKind::RBrace)) {
            while (true) {
                auto key = parseExpression();
                matchOrError(TokenKind::Colon, "expected ':' after dict key");
                auto value = parseExpression();
                expr->entries.push_back({std::move(key), std::move(value)});
                if (!match(TokenKind::Comma)) break;
            }
        }
        matchOrError(TokenKind::RBrace, "expected '}' after dict entries");
        return expr;
    }
    case TokenKind::Fn: {
        advance();
        auto fn = std::make_unique<ast::FnExpr>();
        fn->location = token.location;
        matchOrError(TokenKind::LParen, "expected '(' after 'fn'");
        if (!check(TokenKind::RParen)) {
            while (true) {
                Token paramName = matchOrError(TokenKind::Identifier, "expected a parameter name");
                ast::Parameter parameter;
                parameter.name = std::string(paramName.lexeme);
                parameter.location = paramName.location;
                if (match(TokenKind::Colon)) {
                    parameter.annotation = parseTypeName();
                }
                fn->parameters.push_back(std::move(parameter));
                if (!match(TokenKind::Comma)) break;
            }
        }
        matchOrError(TokenKind::RParen, "expected ')' after parameters");
        if (match(TokenKind::Colon)) {
            fn->returnAnnotation = parseTypeName();
        }
        fn->body = parseBlock();
        return fn;
    }
    default:
        errorAt(token, "expected an expression");
        advance();
        auto expr = std::make_unique<ast::LiteralExpr>();
        expr->location = token.location;
        expr->value = std::monostate{};
        return expr;
    }
}

/* Parse a top-of-file attribute: ![name(arg1, arg2, ...)]
   The leading '!' has already been consumed by the caller. */
std::optional<ast::Attribute> Parser::parseAttribute() {
    ast::Attribute attr;
    attr.location = peek().location;  /* location of '!' */
    advance();  /* consume '!' */

    if (!match(TokenKind::Lbracket)) {
        errorAt(peek(), "expected '[' after '!' in attribute");
        return std::nullopt;
    }

    Token nameTok = matchOrError(TokenKind::Identifier, "expected attribute name");
    if (nameTok.kind != TokenKind::Identifier) return std::nullopt;
    attr.name = std::string(nameTok.lexeme);

    if (!match(TokenKind::LParen)) {
        errorAt(peek(), "expected '(' after attribute name");
        return std::nullopt;
    }

    if (!check(TokenKind::RParen)) {
        while (true) {
            if (check(TokenKind::Identifier)) {
                Token argTok = advance();
                attr.args.push_back(std::string(argTok.lexeme));
            } else if (check(TokenKind::StringLiteral)) {
                Token argTok = advance();
                attr.args.push_back(std::string(argTok.lexeme));
            } else {
                errorAt(peek(), "expected attribute argument");
                break;
            }
            if (!match(TokenKind::Comma)) break;
        }
    }

    matchOrError(TokenKind::RParen, "expected ')' after attribute arguments");
    matchOrError(TokenKind::Rbracket, "expected ']' to close attribute");

    if (hadError_) return std::nullopt;
    return attr;
}

}
