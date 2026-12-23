#pragma once

#include "vyx/support/json.hpp"
#include "vyx/support/source.hpp"

#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace vyx::lsp {

/* Diagnostic published to the client via textDocument/publishDiagnostics. */
struct DiagnosticRange {
    int startLine = 0;
    int startCol = 0;
    int endLine = 0;
    int endCol = 0;
};

struct Diagnostic {
    DiagnosticRange range;
    int severity = 1;        /* 1=error, 2=warning, 3=info, 4=hint */
    std::string source = "vyx";
    std::string message;
};

/* A symbol harvested from a document for completion / hover / goto-def. */
struct Symbol {
    std::string name;
    int kind = 1;            /* 1=text, 2=function, 3=variable, 4=keyword, 5=builtin */
    int line = 0;            /* LSP 0-based line */
    int col = 0;             /* LSP 0-based column */
    std::string detail;      /* hover detail text */
};

/* Document stored by the language server. */
struct Document {
    std::string uri;
    std::string version;
    std::string text;          /* full document text */
    std::vector<Diagnostic> diagnostics;
};

/* JSON-RPC request / notification id. */
using RequestId = JsonValue;

/* Incoming JSON-RPC message. */
struct IncomingMessage {
    bool isRequest = false;    /* false = notification */
    RequestId id;
    std::string method;
    JsonValue params;
    std::size_t contentLength_ = 0;  /* parsed from header, used internally */
};

/* Outgoing JSON-RPC message. */
struct OutgoingMessage {
    bool isRequest = false;    /* false = notification */
    RequestId id;
    std::string method;        /* set for notifications */
    JsonValue result;          /* set for request responses */
    JsonValue error;           /* set for request errors */
    JsonValue params;          /* set for notifications */
};

/* The language server state. */
class LspServer {
public:
    LspServer();
    ~LspServer();

    /* Read one JSON-RPC message from stdin (Content-Length framed).
       Returns false on EOF or error. */
    bool readMessage(IncomingMessage& out, std::string& error);

    /* Write one JSON-RPC message to stdout. */
    void writeMessage(const OutgoingMessage& msg);

    /* Dispatch an incoming message. Returns false to shut down. */
    bool dispatch(const IncomingMessage& msg, std::string& error);

    /* Run the server loop: read/dispatch/write until EOF. */
    int run();

private:
    struct Impl;
    std::unique_ptr<Impl> pimpl_;

    std::unordered_map<std::string, Document> documents_;

    /* Handlers */
    bool handleInitialize(const IncomingMessage& msg, OutgoingMessage& out);
    void handleInitialized(const IncomingMessage& msg);
    bool handleDidOpen(const IncomingMessage& msg, std::string& error);
    bool handleDidChange(const IncomingMessage& msg, std::string& error);
    bool handleDidClose(const IncomingMessage& msg, std::string& error);
    bool handleCompletion(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleHover(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleDefinition(const IncomingMessage& msg, OutgoingMessage& out);

    /* Helpers */
    void sendResponse(const IncomingMessage& msg, const JsonValue& result);
    void sendError(const IncomingMessage& msg, int code, const std::string& message);
    void sendNotification(const std::string& method, const JsonValue& params);
    void publishDiagnostics(const Document& doc);

    /* Position <-> offset helpers */
    int lineFromOffset(const std::string& text, int offset) const;
    int colFromOffset(const std::string& text, int offset) const;
    int offsetFromPosition(const std::string& text, int line, int col) const;

    /* Symbol harvesting from a document's AST. */
    std::vector<Symbol> collectSymbols(const Document& doc) const;

    /* Word being typed at `offset` (and its start offset). */
    std::pair<std::string, int> currentWord(const Document& doc, int offset) const;

    /* Completion / hover / definition logic */
    JsonValue completionsAt(const Document& doc, int offset) const;
    JsonValue hoverAt(const Document& doc, int offset) const;
    JsonValue definitionAt(const Document& doc, int offset) const;

    /* Diagnostics: lex + parse + semantic analysis. */
    void runDiagnostics(Document& doc);
};

}  // namespace vyx::lsp
