#include "lsp.hpp"

namespace vyx::lsp {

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

}  // namespace vyx::lsp
