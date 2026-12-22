#include "lsp.hpp"

#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/support/diagnostic.hpp"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include <windows.h>

namespace vyx::lsp {

namespace {

std::string readAllStdin() {
    std::string result;
    char buf[8192];
    DWORD read = 0;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, sizeof(buf), &read, nullptr) && read > 0) {
        result.append(buf, read);
    }
    return result;
}

/* Parse one Content-Length-framed message from buf starting at *pos.
   Returns false if no complete message remains. Updates *pos past the message.
   On error, sets error and returns false (caller should stop). */
bool parseMessage(const std::string& buf, std::size_t& pos, IncomingMessage& out, std::string& error) {
    const std::size_t n = buf.size();

    /* Find Content-Length header */
    while (pos < n) {
        /* Read until \n */
        std::size_t nl = buf.find('\n', pos);
        if (nl == std::string::npos) return false;
        std::string line = buf.substr(pos, nl - pos);
        pos = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break; /* end of headers */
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

    if (pos + out.contentLength_ > n) return false; /* incomplete */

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
                {"change", JsonValue::int_(1)}, /* full */
                {"openClose", JsonValue::bool_(true)},
            })},
            {"completionProvider", JsonValue::object_({
                {"triggerCharacters", JsonValue::array_({JsonValue::string_("."), JsonValue::string_("\"")})},
            })},
            {"hoverProvider", JsonValue::bool_(true)},
        })},
        {"serverInfo", JsonValue::object_({
            {"name", JsonValue::string_("vyx-lsp")},
            {"version", JsonValue::string_("0.1.0")},
        })},
    });
    return true;
}

void LspServer::handleInitialized(const IncomingMessage& /*msg*/) {
    /* Client acknowledges initialization. Nothing to do. */
}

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
    const JsonValue* version = params->find("version");
    const JsonValue* changes = msg.params.find("contentChanges");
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
    if (version && version->isInt()) doc.version = std::to_string(version->asInt());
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

JsonValue LspServer::completionsAt(const Document& doc, int offset) const {
    std::vector<JsonValue> items;

    const char* keywords[] = {
        "let", "const", "fn", "return", "if", "else", "while", "for",
        "break", "continue", "import", "nil", "true", "false",
    };
    for (const char* kw : keywords) {
        items.push_back(JsonValue::object_({
            {"label", JsonValue::string_(kw)},
            {"kind", JsonValue::int_(1)}, /* Text */
        }));
    }

    const char* builtins[] = {
        "print", "len", "newArray", "newDict",
        "math_sqrt", "math_sin", "math_cos", "math_pow",
        "math_floor", "math_ceil", "math_abs",
        "time_now", "time_sleep_ms",
        "random_seed", "random_int", "random_double",
        "fs_exists", "fs_list_dir", "fs_read_file", "fs_write_file", "fs_remove",
        "gfx_create", "gfx_destroy", "gfx_should_close", "gfx_poll",
        "gfx_begin_frame", "gfx_end_frame", "gfx_clear", "gfx_elapsed", "gfx_delta_time",
        "gfx_camera", "gfx_camera_look_at", "gfx_mesh_create", "gfx_mesh_cube",
        "gfx_mesh_quad", "gfx_mesh_destroy", "gfx_material_lit", "gfx_material_unlit",
        "gfx_material_destroy", "gfx_set_light_direction", "gfx_set_light_color", "gfx_draw",
        "gfx_key_down", "gfx_key_pressed", "gfx_mouse_x", "gfx_mouse_y",
        "gfx_mouse_delta_x", "gfx_mouse_delta_y", "gfx_last_error",
        "strCharAt", "strSubstr", "strContains", "strIndexOf", "strEqual",
    };
    for (const char* b : builtins) {
        items.push_back(JsonValue::object_({
            {"label", JsonValue::string_(b)},
            {"kind", JsonValue::int_(2)}, /* Function */
        }));
    }

    return JsonValue::object_({
        {"isIncomplete", JsonValue::bool_(false)},
        {"items", JsonValue::array_(std::move(items))},
    });
}

JsonValue LspServer::hoverAt(const Document& doc, int offset) const {
    const std::string& text = doc.text;
    if (offset < 0 || offset > static_cast<int>(text.size())) return JsonValue::null();

    int start = offset;
    while (start > 0 && (std::isalnum(static_cast<unsigned char>(text[start - 1])) || text[start - 1] == '_')) --start;
    int end = offset;
    while (end < static_cast<int>(text.size()) && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_')) ++end;

    if (start == end) return JsonValue::null();

    std::string word = text.substr(start, end - start);

    const char* desc = nullptr;
    if (word == "print") desc = "print(text: string) - Print a line to stdout.";
    else if (word == "let") desc = "let name = value - Declare a mutable binding.";
    else if (word == "const") desc = "const name = value - Declare an immutable binding.";
    else if (word == "fn") desc = "fn name(params) { body } - Define a function.";
    else if (word == "if") desc = "if (cond) { ... } else { ... } - Conditional.";
    else if (word == "while") desc = "while (cond) { ... } - Loop.";
    else if (word == "len") desc = "len(x) - Length of array or string.";
    else if (word == "newArray") desc = "newArray(n) - Create an array.";
    else if (word == "math_sqrt") desc = "math_sqrt(x) - Square root.";
    else return JsonValue::null();

    return JsonValue::object_({
        {"contents", JsonValue::object_({
            {"kind", JsonValue::string_("markdown")},
            {"value", JsonValue::string_(desc)},
        })},
    });
}

void LspServer::runDiagnostics(Document& doc) {
    doc.diagnostics.clear();

    SourceBuffer buffer(doc.uri, doc.text);
    DiagnosticEngine diagnostics(&buffer);
    Lexer lexer(buffer, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    parser.parseModule();

    if (diagnostics.hasErrors()) {
        std::string rendered = diagnostics.render();
        std::size_t start = 0;
        while (start < rendered.size()) {
            std::size_t nl = rendered.find('\n', start);
            std::string line = (nl == std::string::npos) ? rendered.substr(start) : rendered.substr(start, nl - start);
            if (line.find("error:") != std::string::npos) {
                doc.diagnostics.push_back(Diagnostic{
                    {0, 0, 0, 0},
                    1,
                    "vyx",
                    line,
                });
            }
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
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
