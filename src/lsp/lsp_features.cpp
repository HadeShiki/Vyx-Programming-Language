#include "lsp.hpp"
#include "lsp_keywords.hpp"

#include "vyx/frontend/ast.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace vyx::lsp {


std::vector<Symbol> LspServer::collectSymbols(const Document& doc) const {
    std::vector<Symbol> symbols;

    SourceBuffer buffer(doc.uri, doc.text);
    DiagnosticEngine diagnostics(&buffer);
    Lexer lexer(buffer, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    ast::Module module = parser.parseModule();

    auto addFunc = [&](const ast::FunctionDecl& f) {
        symbols.push_back(Symbol{
            f.name, 2,
            f.location.line - 1, f.location.column - 1,
            "fn " + f.name
        });
    };
    for (const auto& f : module.functions) addFunc(f);

    std::function<void(ast::BlockStmt&)> walkBlock = [&](ast::BlockStmt& block) {
        for (auto& stmt : block.statements) {
            if (auto letStmt = dynamic_cast<ast::LetStmt*>(stmt.get())) {
                symbols.push_back(Symbol{
                    letStmt->name, 3,
                    letStmt->nameLocation.line - 1, letStmt->nameLocation.column - 1,
                    "let " + letStmt->name
                });
            }
            if (auto b = dynamic_cast<ast::BlockStmt*>(stmt.get())) walkBlock(*b);
            if (auto i = dynamic_cast<ast::IfStmt*>(stmt.get())) {
                if (i->thenBranch) walkBlock(*i->thenBranch);
                if (i->elseBranch) walkBlock(*i->elseBranch);
            }
            if (auto w = dynamic_cast<ast::WhileStmt*>(stmt.get())) walkBlock(*w->body);
            if (auto f = dynamic_cast<ast::ForStmt*>(stmt.get())) {
                if (f->body) walkBlock(*f->body);
            }
            if (auto f = dynamic_cast<ast::ForInStmt*>(stmt.get())) walkBlock(*f->body);
            if (auto d = dynamic_cast<ast::DoWhileStmt*>(stmt.get())) walkBlock(*d->body);
            if (auto t = dynamic_cast<ast::TryStmt*>(stmt.get())) {
                walkBlock(*t->tryBody);
                walkBlock(*t->catchBody);
            }
        }
    };

    for (auto& stmt : module.statements) {
        if (auto letStmt = dynamic_cast<ast::LetStmt*>(stmt.get())) {
            symbols.push_back(Symbol{
                letStmt->name, 3,
                letStmt->nameLocation.line - 1, letStmt->nameLocation.column - 1,
                "let " + letStmt->name
            });
        } else if (auto b = dynamic_cast<ast::BlockStmt*>(stmt.get())) {
            walkBlock(*b);
        }
    }
    for (auto& f : module.functions) {
        if (f.body) walkBlock(*f.body);
    }

    return symbols;
}

std::pair<std::string, int> LspServer::currentWord(const Document& doc, int offset) const {
    const std::string& text = doc.text;
    if (offset < 0) offset = 0;
    if (offset > static_cast<int>(text.size())) offset = static_cast<int>(text.size());
    int start = offset;
    while (start > 0 && (std::isalnum(static_cast<unsigned char>(text[start - 1])) || text[start - 1] == '_')) --start;
    return {text.substr(start, offset - start), start};
}

bool prefixMatch(const std::string& label, const std::string& prefix) {
    if (prefix.empty()) return true;
    if (label.size() < prefix.size()) return false;
    return std::equal(prefix.begin(), prefix.end(), label.begin(),
        [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
}

JsonValue LspServer::completionsAt(const Document& doc, int offset) const {
    auto [prefix, prefixStart] = currentWord(doc, offset);
    (void)prefixStart;
    std::vector<JsonValue> items;

    auto addItem = [&](const std::string& label, int kind, const std::string& detail) {
        if (!prefixMatch(label, prefix)) return;
        items.push_back(JsonValue::object_({
            {"label", JsonValue::string_(label)},
            {"kind", JsonValue::int_(kind)},
            {"detail", JsonValue::string_(detail)},
        }));
    };

    for (const char* kw : kKeywords) addItem(kw, 4, "keyword");
    for (const char* b : kBuiltins) addItem(b, 5, "builtin");
    for (const auto& s : collectSymbols(doc)) addItem(s.name, s.kind, s.detail);

    return JsonValue::object_({
        {"isIncomplete", JsonValue::bool_(false)},
        {"items", JsonValue::array_(std::move(items))},
    });
}

JsonValue LspServer::hoverAt(const Document& doc, int offset) const {
    auto [word, wordStart] = currentWord(doc, offset);
    (void)wordStart;
    if (word.empty()) return JsonValue::null();

    auto mkHover = [&](const std::string& name, const std::string& detail) {
        return JsonValue::object_({
            {"contents", JsonValue::object_({
                {"kind", JsonValue::string_("markdown")},
                {"value", JsonValue::string_("**" + name + "**\n\n" + detail)},
            })},
        });
    };

    for (const auto& s : collectSymbols(doc)) {
        if (s.name == word) return mkHover(s.name, s.detail);
    }
    for (const char* kw : kKeywords) {
        if (word == kw) return mkHover(kw, "keyword");
    }
    for (const char* b : kBuiltins) {
        if (word == b) return mkHover(b, "builtin");
    }
    return JsonValue::null();
}

JsonValue LspServer::definitionAt(const Document& doc, int offset) const {
    auto [word, wordStart] = currentWord(doc, offset);
    (void)wordStart;
    if (word.empty()) return JsonValue::null();

    for (const auto& s : collectSymbols(doc)) {
        if (s.name == word) {
            int endCol = s.col + static_cast<int>(word.size());
            return JsonValue::object_({
                {"uri", JsonValue::string_(doc.uri)},
                {"range", JsonValue::object_({
                    {"start", JsonValue::object_({
                        {"line", JsonValue::int_(s.line)},
                        {"character", JsonValue::int_(s.col)},
                    })},
                    {"end", JsonValue::object_({
                        {"line", JsonValue::int_(s.line)},
                        {"character", JsonValue::int_(endCol)},
                    })},
                })},
            });
        }
    }
    return JsonValue::null();
}

}  // namespace vyx::lsp
