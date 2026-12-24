#include "lsp.hpp"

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
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace vyx::lsp {
namespace {

std::string readAllStdin() {
    std::string result;
    char buf[8192];
#ifdef _WIN32
    DWORD read = 0;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, sizeof(buf), &read, nullptr) && read > 0) {
        result.append(buf, read);
    }
#else
    ssize_t read = 0;
    while ((read = ::read(STDIN_FILENO, buf, sizeof(buf))) > 0) {
        result.append(buf, static_cast<std::size_t>(read));
    }
#endif
    return result;
}

bool parseMessage(const std::string& buf, std::size_t& pos, IncomingMessage& out, std::string& error) {
    const std::size_t n = buf.size();

    while (pos < n) {
        std::size_t nl = buf.find('\n', pos);
        if (nl == std::string::npos) return false;
        std::string line = buf.substr(pos, nl - pos);
        pos = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break;
        if (line.rfind("Content-Length:", 0) == 0) {
            std::string num = line.substr(15);
            std::size_t a = 0;
            while (a < num.size() && (num[a] == ' ' || num[a] == '\t')) ++a;
            std::size_t b = num.size();
            while (b > a && (num[b - 1] == ' ' || num[b - 1] == '\t')) --b;
            num = num.substr(a, b - a);
            try { out.contentLength_ = std::stoull(num); } catch (...) {
                error = "invalid Content-Length";
                return false;
            }
        }
    }

    if (out.contentLength_ == 0) return false;

    if (pos + out.contentLength_ > n) return false;

    std::string body = buf.substr(pos, out.contentLength_);
    pos += out.contentLength_;

    JsonValue parsed;
    std::string parseError;
    if (!jsonParse(body, parsed, &parseError)) {
        error = "invalid JSON: " + parseError;
        return false;
    }

    if (!parsed.isObject()) {
        error = "JSON-RPC message is not an object";
        return false;
    }

    const JsonValue* jsonrpc = parsed.find("jsonrpc");
    if (!jsonrpc || !jsonrpc->isString() || jsonrpc->asString() != "2.0") {
        error = "missing or invalid jsonrpc field";
        return false;
    }

    const JsonValue* methodVal = parsed.find("method");
    if (!methodVal || !methodVal->isString()) {
        error = "missing method field";
        return false;
    }
    out.method = methodVal->asString();

    const JsonValue* paramsVal = parsed.find("params");
    if (paramsVal) out.params = *paramsVal;
    else out.params = JsonValue::object_({});

    const JsonValue* idVal = parsed.find("id");
    if (idVal && !idVal->isNull()) {
        out.isRequest = true;
        out.id = *idVal;
    } else {
        out.isRequest = false;
    }

    return true;
}

const char* kKeywords[] = {
    "let", "const", "fn", "return", "if", "else", "while", "for",
    "break", "continue", "import", "nil", "true", "false",
};

const char* kBuiltins[] = {
    /* stdlib natives (vm.cpp registerNative) */
    "math_sqrt", "math_sin", "math_cos", "math_pow",
    "math_floor", "math_ceil", "math_abs",
    "time_now", "time_sleep_ms",
    "random_seed", "random_int", "random_double",
    "fs_exists", "fs_list_dir", "fs_read_file", "fs_write_file", "fs_remove",
    "gc_unlock", "gc_lock", "gc_is_unlocked", "gc_collect", "gc_collect_force",
    "gc_verify", "gc_alloc_raw", "gc_free_raw",
    "gfx_create", "gfx_begin_frame", "gfx_clear", "gfx_end_frame", "gfx_last_error",
    "gfx_camera", "gfx_camera_look_at", "gfx_mesh_create", "gfx_mesh_cube",
    "gfx_material_lit", "gfx_material_unlit", "gfx_draw",
    "gfx_rect", "gfx_line", "gfx_tri", "gfx_cube",
    "gfx_shape", "gfx_circle", "gfx_ring",
    "gfx_backend", "gfx_width", "gfx_height", "gfx_save_bmp",
    "gfx_should_close", "gfx_destroy",
    "gfx_poll", "gfx_elapsed", "gfx_delta_time",
    "gfx_key_down", "gfx_key_pressed",
    "gfx_mouse_x", "gfx_mouse_y", "gfx_mouse_delta_x", "gfx_mouse_delta_y",
    "gfx_mesh_quad", "gfx_mesh_destroy", "gfx_set_light_direction", "gfx_set_light_color",
    "gfx_map",
    /* opcode/language builtins */
    "print", "len", "newArray", "newDict",
    "strCharAt", "strSubstr", "strContains", "strIndexOf", "strEqual",
};

}  // namespace

struct LspServer::Impl {
    std::string inputBuffer;
    std::size_t inputPos = 0;
};

LspServer::LspServer() : pimpl_(std::make_unique<Impl>()) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
}

LspServer::~LspServer() = default;

bool LspServer::readMessage(IncomingMessage& out, std::string& error) {
    if (pimpl_->inputPos >= pimpl_->inputBuffer.size()) return false;
    return parseMessage(pimpl_->inputBuffer, pimpl_->inputPos, out, error);
}

void LspServer::writeMessage(const OutgoingMessage& msg) {
    JsonValue envelope;
    envelope.type = JsonValue::Type::Object;
    envelope.objectVal["jsonrpc"] = JsonValue::string_("2.0");

    if (msg.isRequest) {
        envelope.objectVal["id"] = msg.id;
        if (msg.error.type != JsonValue::Type::Null) {
            envelope.objectVal["error"] = msg.error;
        } else {
            envelope.objectVal["result"] = msg.result;
        }
    } else {
        envelope.objectVal["method"] = JsonValue::string_(msg.method);
        envelope.objectVal["params"] = msg.params;
    }

    std::string body = jsonSerialize(envelope);
    std::printf("Content-Length: %zu\r\n\r\n%s", body.size(), body.c_str());
    std::fflush(stdout);
}

bool LspServer::dispatch(const IncomingMessage& msg, std::string& error) {
    if (msg.method == "initialize") {
        OutgoingMessage out;
        if (!handleInitialize(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "initialized") { handleInitialized(msg); return true; }
    if (msg.method == "textDocument/didOpen") return handleDidOpen(msg, error);
    if (msg.method == "textDocument/didChange") return handleDidChange(msg, error);
    if (msg.method == "textDocument/didClose") return handleDidClose(msg, error);
    if (msg.method == "textDocument/completion") {
        OutgoingMessage out;
        if (!handleCompletion(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "textDocument/hover") {
        OutgoingMessage out;
        if (!handleHover(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "textDocument/definition") {
        OutgoingMessage out;
        if (!handleDefinition(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "shutdown") {
        if (msg.isRequest) {
            OutgoingMessage resp;
            resp.isRequest = true;
            resp.id = msg.id;
            resp.result = JsonValue::null();
            writeMessage(resp);
        }
        return true;
    }
    if (msg.method == "exit") return false;

    if (msg.isRequest) {
        OutgoingMessage resp;
        resp.isRequest = true;
        resp.id = msg.id;
        resp.error = JsonValue::object_({
            {"code", JsonValue::int_(-32601)},
            {"message", JsonValue::string_("Method not found: " + msg.method)},
        });
        writeMessage(resp);
    }
    return true;
}

bool LspServer::handleInitialize(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    out.result = JsonValue::object_({
        {"capabilities", JsonValue::object_({
            {"textDocumentSync", JsonValue::object_({
                {"change", JsonValue::int_(1)},
                {"openClose", JsonValue::bool_(true)},
            })},
            {"completionProvider", JsonValue::object_({
                {"triggerCharacters", JsonValue::array_({JsonValue::string_("."), JsonValue::string_("\"")})},
            })},
            {"hoverProvider", JsonValue::bool_(true)},
            {"definitionProvider", JsonValue::bool_(true)},
        })},
        {"serverInfo", JsonValue::object_({
            {"name", JsonValue::string_("vyx-lsp")},
            {"version", JsonValue::string_("0.2.0")},
        })},
    });
    return true;
}

void LspServer::handleInitialized(const IncomingMessage& /*msg*/) {}

bool LspServer::handleDidOpen(const IncomingMessage& msg, std::string& error) {
    const JsonValue* params = msg.params.find("textDocument");
    if (!params || !params->isObject()) {
        error = "missing textDocument params";
        return false;
    }
    const JsonValue* uri = params->find("uri");
    const JsonValue* text = params->find("text");
    if (!uri || !uri->isString() || !text || !text->isString()) {
        error = "missing uri or text";
        return false;
    }
    Document doc;
    doc.uri = uri->asString();
    doc.text = text->asString();
    const JsonValue* version = params->find("version");
    if (version && version->isInt()) doc.version = std::to_string(version->asInt());
    runDiagnostics(doc);
    documents_[doc.uri] = std::move(doc);
    return true;
}

bool LspServer::handleDidChange(const IncomingMessage& msg, std::string& error) {
    const JsonValue* params = msg.params.find("textDocument");
    if (!params || !params->isObject()) {
        error = "missing textDocument params";
        return false;
    }
    const JsonValue* uri = params->find("uri");
    if (!uri || !uri->isString()) {
        error = "missing uri";
        return false;
    }
    auto it = documents_.find(uri->asString());
    if (it == documents_.end()) {
        error = "document not open: " + uri->asString();
        return false;
    }
    Document& doc = it->second;
    const JsonValue* version = params->find("version");
    if (version && version->isInt()) doc.version = std::to_string(version->asInt());
    const JsonValue* changes = msg.params.find("contentChanges");
    if (changes && changes->isArray() && !changes->asArray().empty()) {
        const JsonValue& change = changes->asArray()[0];
        const JsonValue* text = change.find("text");
        if (text && text->isString()) doc.text = text->asString();
    }
    runDiagnostics(doc);
    return true;
}

bool LspServer::handleDidClose(const IncomingMessage& msg, std::string& error) {
    const JsonValue* params = msg.params.find("textDocument");
    if (!params || !params->isObject()) {
        error = "missing textDocument params";
        return false;
    }
    const JsonValue* uri = params->find("uri");
    if (!uri || !uri->isString()) {
        error = "missing uri";
        return false;
    }
    documents_.erase(uri->asString());
    return true;
}

bool LspServer::handleCompletion(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    const JsonValue* params = msg.params.find("textDocument");
    const JsonValue* position = msg.params.find("position");
    if (!params || !params->isObject() || !position || !position->isObject()) {
        out.result = JsonValue::object_({{"isIncomplete", JsonValue::bool_(false)}, {"items", JsonValue::array_(std::vector<JsonValue>{})}});
        return true;
    }
    const JsonValue* uri = params->find("uri");
    if (!uri || !uri->isString()) {
        out.result = JsonValue::object_({{"isIncomplete", JsonValue::bool_(false)}, {"items", JsonValue::array_(std::vector<JsonValue>{})}});
        return true;
    }
    auto it = documents_.find(uri->asString());
    if (it == documents_.end()) {
        out.result = JsonValue::object_({{"isIncomplete", JsonValue::bool_(false)}, {"items", JsonValue::array_(std::vector<JsonValue>{})}});
        return true;
    }
    int line = position->find("line")->asInt();
    int col = position->find("character")->asInt();
    int offset = offsetFromPosition(it->second.text, line, col);
    out.result = completionsAt(it->second, offset);
    return true;
}

bool LspServer::handleHover(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    const JsonValue* params = msg.params.find("textDocument");
    const JsonValue* position = msg.params.find("position");
    if (!params || !params->isObject() || !position || !position->isObject()) {
        out.result = JsonValue::null();
        return true;
    }
    const JsonValue* uri = params->find("uri");
    if (!uri || !uri->isString()) {
        out.result = JsonValue::null();
        return true;
    }
    auto it = documents_.find(uri->asString());
    if (it == documents_.end()) {
        out.result = JsonValue::null();
        return true;
    }
    int line = position->find("line")->asInt();
    int col = position->find("character")->asInt();
    int offset = offsetFromPosition(it->second.text, line, col);
    out.result = hoverAt(it->second, offset);
    return true;
}

bool LspServer::handleDefinition(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    const JsonValue* params = msg.params.find("textDocument");
    const JsonValue* position = msg.params.find("position");
    if (!params || !params->isObject() || !position || !position->isObject()) {
        out.result = JsonValue::null();
        return true;
    }
    const JsonValue* uri = params->find("uri");
    if (!uri || !uri->isString()) {
        out.result = JsonValue::null();
        return true;
    }
    auto it = documents_.find(uri->asString());
    if (it == documents_.end()) {
        out.result = JsonValue::null();
        return true;
    }
    int line = position->find("line")->asInt();
    int col = position->find("character")->asInt();
    int offset = offsetFromPosition(it->second.text, line, col);
    out.result = definitionAt(it->second, offset);
    return true;
}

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

void LspServer::sendResponse(const IncomingMessage& msg, const JsonValue& result) {
    OutgoingMessage resp;
    resp.isRequest = true;
    resp.id = msg.id;
    resp.result = result;
    writeMessage(resp);
}

void LspServer::sendError(const IncomingMessage& msg, int code, const std::string& message) {
    OutgoingMessage resp;
    resp.isRequest = true;
    resp.id = msg.id;
    resp.error = JsonValue::object_({
        {"code", JsonValue::int_(code)},
        {"message", JsonValue::string_(message)},
    });
    writeMessage(resp);
}

void LspServer::sendNotification(const std::string& method, const JsonValue& params) {
    OutgoingMessage notif;
    notif.isRequest = false;
    notif.method = method;
    notif.params = params;
    writeMessage(notif);
}

int LspServer::run() {
    pimpl_->inputBuffer = readAllStdin();
    for (;;) {
        IncomingMessage msg;
        std::string error;
        if (!readMessage(msg, error)) break;
        if (!dispatch(msg, error)) break;
    }
    return 0;
}

}  // namespace vyx::lsp
