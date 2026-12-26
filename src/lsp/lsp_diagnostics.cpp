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
int LspServer::lineFromOffset(const std::string& text, int offset) const {
    int line = 0;
    for (int i = 0; i < offset && i < static_cast<int>(text.size()); ++i) {
        if (text[i] == '\n') ++line;
    }
    return line;
}

int LspServer::colFromOffset(const std::string& text, int offset) const {
    int lineStart = 0;
    for (int i = 0; i < offset && i < static_cast<int>(text.size()); ++i) {
        if (text[i] == '\n') lineStart = i + 1;
    }
    return offset - lineStart;
}

int LspServer::offsetFromPosition(const std::string& text, int line, int col) const {
    int curLine = 0;
    int offset = 0;
    while (curLine < line && offset < static_cast<int>(text.size())) {
        if (text[offset] == '\n') ++curLine;
        ++offset;
    }
    offset += col;
    if (offset > static_cast<int>(text.size())) offset = static_cast<int>(text.size());
    return offset;
}

void LspServer::runDiagnostics(Document& doc) {
    doc.diagnostics.clear();

    SourceBuffer buffer(doc.uri, doc.text);
    DiagnosticEngine diagnostics(&buffer);
    Lexer lexer(buffer, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    ast::Module module = parser.parseModule();

    /* Semantic analysis only when the source parses cleanly, to avoid
       cascading errors on a malformed AST. */
    if (!diagnostics.hasErrors()) {
        SemanticAnalyzer sema(diagnostics);
        for (const char* b : kBuiltins) sema.registerExternalFunction(b, 0);
        sema.analyze(module);
    }

    for (const auto& d : diagnostics.diagnostics()) {
        int line = d.location.line - 1;
        int col = d.location.column - 1;
        if (line < 0) line = 0;
        if (col < 0) col = 0;
        Diagnostic ld;
        ld.range = {line, col, line, col + 1};
        ld.severity = (d.severity == Severity::Error) ? 1 : 2;
        ld.message = d.message;
        doc.diagnostics.push_back(ld);
    }

    publishDiagnostics(doc);
}

void LspServer::publishDiagnostics(const Document& doc) {
    std::vector<JsonValue> diagnosticsArray;
    for (const auto& d : doc.diagnostics) {
        diagnosticsArray.push_back(JsonValue::object_({
            {"range", JsonValue::object_({
                {"start", JsonValue::object_({
                    {"line", JsonValue::int_(d.range.startLine)},
                    {"character", JsonValue::int_(d.range.startCol)},
                })},
                {"end", JsonValue::object_({
                    {"line", JsonValue::int_(d.range.endLine)},
                    {"character", JsonValue::int_(d.range.endCol)},
                })},
            })},
            {"severity", JsonValue::int_(d.severity)},
            {"source", JsonValue::string_(d.source)},
            {"message", JsonValue::string_(d.message)},
        }));
    }
    sendNotification("textDocument/publishDiagnostics", JsonValue::object_({
        {"uri", JsonValue::string_(doc.uri)},
        {"diagnostics", JsonValue::array_(std::move(diagnosticsArray))},
    }));
}

}  // namespace vyx::lsp
