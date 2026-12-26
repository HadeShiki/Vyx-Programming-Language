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
