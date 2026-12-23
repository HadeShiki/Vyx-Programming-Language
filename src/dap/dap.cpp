#include "dap.hpp"

#include "vyx/sema/module_resolver.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/vm.hpp"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <errno.h>
#endif

namespace vyx::dap {

namespace {

bool readChunk(std::string& buffer, std::string& error) {
    char buf[8192];
#ifdef _WIN32
    DWORD read = 0;
    if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, sizeof(buf), &read, nullptr)) {
        const DWORD err = GetLastError();
        if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED || err == ERROR_NO_DATA)
            return false;
        error = "failed to read stdin";
        return false;
    }
    if (read == 0) return false;
    buffer.append(buf, read);
#else
    ssize_t read = ::read(STDIN_FILENO, buf, sizeof(buf));
    if (read < 0) {
        if (errno == EINTR) return true;
        if (errno == EPIPE || errno == ECONNRESET) return false;
        error = "failed to read stdin";
        return false;
    }
    if (read == 0) return false;
    buffer.append(buf, static_cast<std::size_t>(read));
#endif
    return true;
}

enum class ParseResult { Message, NeedMore, Error };

/* Parses one complete message from the front of the buffer, or reports that
   more bytes are needed. Does not consume a partial message. */
ParseResult tryParseMessage(const std::string& buf, std::size_t& pos, IncomingMessage& out,
                           std::string& error) {
    std::size_t p = pos;
    std::size_t contentLength = 0;
    bool haveLength = false;
    while (p < buf.size()) {
        const std::size_t nl = buf.find('\n', p);
        if (nl == std::string::npos) return ParseResult::NeedMore;
        std::string line = buf.substr(p, nl - p);
        p = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break;
        if (line.rfind("Content-Length:", 0) == 0) {
            std::string num = line.substr(15);
            std::size_t a = 0;
            while (a < num.size() && (num[a] == ' ' || num[a] == '\t')) ++a;
            std::size_t b = num.size();
            while (b > a && (num[b - 1] == ' ' || num[b - 1] == '\t')) --b;
            num = num.substr(a, b - a);
            try {
                contentLength = std::stoull(num);
                haveLength = true;
            } catch (...) {
                error = "invalid Content-Length";
                return ParseResult::Error;
            }
        }
    }
    if (!haveLength) return ParseResult::NeedMore;
    if (p + contentLength > buf.size()) return ParseResult::NeedMore;

    const std::string body = buf.substr(p, contentLength);
    pos = p + contentLength;

    JsonValue parsed;
    std::string parseError;
    if (!jsonParse(body, parsed, &parseError)) {
        error = "invalid JSON: " + parseError;
        return ParseResult::Error;
    }
    if (!parsed.isObject()) {
        error = "JSON-RPC message is not an object";
        return ParseResult::Error;
    }

    const JsonValue* methodVal = parsed.find("method");
    if (!methodVal || !methodVal->isString()) {
        error = "missing method field";
        return ParseResult::Error;
    }
    out.method = methodVal->asString();

    const JsonValue* paramsVal = parsed.find("params");
    out.params = paramsVal ? *paramsVal : JsonValue::object_({});
    const JsonValue* idVal = parsed.find("id");
    if (idVal && !idVal->isNull()) {
        out.isRequest = true;
        out.id = *idVal;
    } else {
        out.isRequest = false;
    }
    return ParseResult::Message;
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

struct DapServer::Impl {
    std::string inputBuffer;
    std::size_t inputPos = 0;
};

DapServer::DapServer() : pimpl_(std::make_unique<Impl>()) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
}

DapServer::~DapServer() = default;

bool DapServer::readMessage(IncomingMessage& out, std::string& error) {
    if (pimpl_->inputPos >= pimpl_->inputBuffer.size()) return false;
    return parseMessage(pimpl_->inputBuffer, pimpl_->inputPos, out, error);
}

void DapServer::writeMessage(const OutgoingMessage& msg) {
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

bool DapServer::dispatch(const IncomingMessage& msg, std::string& error) {
    if (msg.method == "initialize") {
        OutgoingMessage out;
        if (!handleInitialize(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "initialized") { handleInitialized(msg); return true; }
    if (msg.method == "launch") {
        OutgoingMessage out;
        if (!handleLaunch(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "attach") {
        OutgoingMessage out;
        if (!handleAttach(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "setBreakpoints") {
        OutgoingMessage out;
        if (!handleSetBreakpoints(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "configurationDone") {
        OutgoingMessage out;
        if (!handleConfigurationDone(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "threads") {
        OutgoingMessage out;
        if (!handleThreads(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "stackTrace") {
        OutgoingMessage out;
        if (!handleStackTrace(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "scopes") {
        OutgoingMessage out;
        if (!handleScopes(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "variables") {
        OutgoingMessage out;
        if (!handleVariables(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "continue") {
        OutgoingMessage out;
        if (!handleContinue(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "stepOver") {
        OutgoingMessage out;
        if (!handleStepOver(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "stepInto") {
        OutgoingMessage out;
        if (!handleStepInto(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "stepOut") {
        OutgoingMessage out;
        if (!handleStepOut(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "pause") {
        OutgoingMessage out;
        if (!handlePause(msg, out)) return false;
        writeMessage(out);
        return true;
    }
    if (msg.method == "disconnect") {
        OutgoingMessage out;
        if (!handleDisconnect(msg, out)) return false;
        writeMessage(out);
        return false; /* shut down after disconnect response */
    }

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

bool DapServer::handleInitialize(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    out.result = JsonValue::object_({
        {"capabilities", JsonValue::object_({
            {"supportsConfigurationDoneRequest", JsonValue::bool_(true)},
            {"supportsSetBreakpoints", JsonValue::bool_(true)},
            {"supportsConditionalBreakpoints", JsonValue::bool_(false)},
            {"supportsHitConditionalBreakpoints", JsonValue::bool_(false)},
            {"supportsEvaluateForHovers", JsonValue::bool_(false)},
            {"supportsStepBack", JsonValue::bool_(false)},
            {"supportsStepInTargetsRequest", JsonValue::bool_(false)},
            {"supportsGotoTargetsRequest", JsonValue::bool_(false)},
            {"supportsCompileExpression", JsonValue::bool_(false)},
            {"supportsBreakpointLocationsRequest", JsonValue::bool_(false)},
            {"supportsStackTraceRequest", JsonValue::bool_(true)},
            {"supportsScopesRequest", JsonValue::bool_(true)},
            {"supportsDataBreakpoints", JsonValue::bool_(false)},
            {"supportsExceptionInfoRequest", JsonValue::bool_(false)},
            {"supportsTerminateDebuggee", JsonValue::bool_(false)},
            {"supportsTerminateThreadsRequest", JsonValue::bool_(false)},
            {"supportsExceptionOptions", JsonValue::bool_(false)},
            {"supportsValueFormattingOptions", JsonValue::bool_(false)},
            {"supportsExceptionPathBreakpoints", JsonValue::bool_(false)},
        })},
    });
    return true;
}

void DapServer::handleInitialized(const IncomingMessage& /*msg*/) {
    /* Client acknowledges initialization. */
}

bool DapServer::handleLaunch(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    const JsonValue* params = msg.params.find("program");
    if (!params || !params->isString()) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32602)},
            {"message", JsonValue::string_("missing 'program' parameter")},
        });
        return true;
    }
    std::string program = params->asString();

    const JsonValue* noRun = msg.params.find("noRun");
    bool noRunFlag = noRun && noRun->isBool() && noRun->asBool();

    /* Load and compile the program */
    ModuleResolver resolver({"."});
    resolver.addSearchPath(".");
    resolver.addSearchPath("stdlib/");

    ir::Module irModule;
    std::string error;
    if (!resolver.loadIrProgram(program, irModule, error)) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("failed to load program: " + error)},
        });
        return true;
    }

    vm::BytecodeModule bytecode = vyx::emitBytecode(irModule);

    /* Store session state */
    sessionModule_ = std::make_shared<vm::BytecodeModule>(std::move(bytecode));
    sessionVm_ = std::make_shared<vm::Vm>();
    sessionVm_->attachDebugModule(*sessionModule_);
    sessionPaused_ = false;
    sessionStarted_ = false;

    if (!noRunFlag) {
        std::string runError;
        if (!startSession(runError)) {
            out.error = JsonValue::object_({
                {"code", JsonValue::int_(-32603)},
                {"message", JsonValue::string_("failed to start session: " + runError)},
            });
            return true;
        }
    }

    out.result = JsonValue::object_({});
    return true;
}

bool DapServer::handleAttach(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    out.error = JsonValue::object_({
        {"code", JsonValue::int_(-32601)},
        {"message", JsonValue::string_("attach not supported")},
    });
    return true;
}

bool DapServer::handleSetBreakpoints(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    const JsonValue* params = msg.params.find("source");
    const JsonValue* bps = msg.params.find("breakpoints");
    if (!params || !params->isObject() || !bps || !bps->isArray()) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32602)},
            {"message", JsonValue::string_("invalid setBreakpoints params")},
        });
        return true;
    }

    if (!sessionVm_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("no debug session active")},
        });
        return true;
    }

    sessionVm_->clearAllBreakpoints();

    const int fnIndex = sessionModule_->mainIndex;
    const std::size_t maxIp =
        fnIndex >= 0 && fnIndex < static_cast<int>(sessionModule_->functions.size())
            ? sessionModule_->functions[static_cast<std::size_t>(fnIndex)].code.size()
            : 0;

    std::vector<Breakpoint> verified;
    int bpId = 1;
    for (const auto& bp : bps->asArray()) {
        int line = 0;
        if (auto* l = bp.find("line")) line = l->asInt();

        /* The bytecode has no per-instruction source lines, so a breakpoint
           address is approximated by the line number within the main function.
           Lines outside the function are reported unverified. */
        const bool valid = line >= 0 && static_cast<std::size_t>(line) < maxIp;
        if (valid) sessionVm_->setBreakpoint(fnIndex, static_cast<std::size_t>(line));

        verified.push_back(Breakpoint{valid, line, 0, bpId++});
    }

    std::vector<JsonValue> verifiedArray;
    for (const auto& b : verified) {
        verifiedArray.push_back(JsonValue::object_({
            {"verified", JsonValue::bool_(b.verified)},
            {"line", JsonValue::int_(b.line)},
            {"column", JsonValue::int_(b.column)},
            {"id", JsonValue::int_(b.id)},
        }));
    }
    out.result = JsonValue::object_({
        {"breakpoints", JsonValue::array_(std::move(verifiedArray))},
    });
    return true;
}

bool DapServer::handleConfigurationDone(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    if (!sessionVm_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("no debug session active")},
        });
        return true;
    }
    if (!sessionStarted_) {
        std::string runError;
        if (!startSession(runError)) {
            out.error = JsonValue::object_({
                {"code", JsonValue::int_(-32603)},
                {"message", JsonValue::string_("failed to start session: " + runError)},
            });
            return true;
        }
    }
    out.result = JsonValue::object_({});
    return true;
}

bool DapServer::handleThreads(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    std::vector<JsonValue> threadsArray;
    threadsArray.push_back(JsonValue::object_({
        {"id", JsonValue::int_(1)},
        {"name", JsonValue::string_("main")},
    }));
    out.result = JsonValue::object_({
        {"threads", JsonValue::array_(std::move(threadsArray))},
    });
    return true;
}

bool DapServer::handleStackTrace(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    if (!sessionVm_ || !sessionPaused_) {
        out.result = JsonValue::object_({
            {"stackFrames", JsonValue::array_(std::vector<JsonValue>{})},
            {"totalFrames", JsonValue::int_(0)},
        });
        return true;
    }

    std::size_t frameCount = sessionVm_->getStackFrameCount();
    std::vector<JsonValue> framesArray;
    for (std::size_t i = 0; i < frameCount; ++i) {
        std::string name = sessionVm_->getFrameName(i);
        framesArray.push_back(JsonValue::object_({
            {"id", JsonValue::int_(static_cast<int>(i + 1))},
            {"line", JsonValue::int_(0)},
            {"column", JsonValue::int_(0)},
            {"name", JsonValue::string_(name)},
            {"source", JsonValue::object_({
                {"sourceReference", JsonValue::int_(0)},
                {"path", JsonValue::string_("")},
            })},
            {"instructionPointerReference", JsonValue::int_(static_cast<int>(sessionVm_->getFrameIp(i)))},
        }));
    }
    out.result = JsonValue::object_({
        {"stackFrames", JsonValue::array_(std::move(framesArray))},
        {"totalFrames", JsonValue::int_(static_cast<int>(frameCount))},
    });
    return true;
}

bool DapServer::handleScopes(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    const JsonValue* params = msg.params.find("frameId");
    if (!params || !params->isInt()) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32602)},
            {"message", JsonValue::string_("missing frameId")},
        });
        return true;
    }
    int frameId = params->asInt() - 1;
    if (!sessionVm_ || frameId < 0 || frameId >= static_cast<int>(sessionVm_->getStackFrameCount())) {
        out.result = JsonValue::object_({
            {"scopes", JsonValue::array_(std::vector<JsonValue>{})},
        });
        return true;
    }

    out.result = JsonValue::object_({
        {"scopes", JsonValue::array_(std::vector<JsonValue>({
            JsonValue::object_({
                {"frameId", JsonValue::int_(params->asInt())},
                {"expensive", JsonValue::bool_(false)},
                {"name", JsonValue::string_("Locals")},
                {"variablesReference", JsonValue::int_(params->asInt())},
            })
        }))},
    });
    return true;
}

bool DapServer::handleVariables(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    const JsonValue* ref = msg.params.find("variablesReference");
    if (!ref || !ref->isInt()) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32602)},
            {"message", JsonValue::string_("missing variablesReference")},
        });
        return true;
    }
    int frameIndex = ref->asInt() - 1;
    if (!sessionVm_ || frameIndex < 0 ||
        frameIndex >= static_cast<int>(sessionVm_->getStackFrameCount())) {
        out.result = JsonValue::object_({
            {"variables", JsonValue::array_(std::vector<JsonValue>{})},
        });
        return true;
    }

    const auto* locals = sessionVm_->getFrameLocals(static_cast<std::size_t>(frameIndex));
    const auto* regs = sessionVm_->getFrameRegs(static_cast<std::size_t>(frameIndex));

    std::vector<JsonValue> variables;
    auto appendValues = [&](const std::vector<ir::Constant>* values, const char* prefix) {
        if (!values) return;
        for (std::size_t i = 0; i < values->size(); ++i) {
            variables.push_back(JsonValue::object_({
                {"name", JsonValue::string_(std::string(prefix) + std::to_string(i))},
                {"value", JsonValue::string_(formatValue((*values)[i]))},
                {"variablesReference", JsonValue::int_(0)},
            }));
        }
    };
    appendValues(locals, "local");
    appendValues(regs, "reg");

    out.result = JsonValue::object_({
        {"variables", JsonValue::array_(std::move(variables))},
    });
    return true;
}

bool DapServer::handleContinue(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    if (!sessionVm_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("no debug session active")},
        });
        return true;
    }
    if (!sessionStarted_) {
        std::string runError;
        if (!startSession(runError)) {
            out.error = JsonValue::object_({
                {"code", JsonValue::int_(-32603)},
                {"message", JsonValue::string_("failed to start session: " + runError)},
            });
            return true;
        }
        out.result = JsonValue::object_({{"allThreadsContinued", JsonValue::bool_(true)}});
        return true;
    }
    if (sessionFinished_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("session already terminated")},
        });
        return true;
    }
    sessionVm_->setStepInto(false);
    sessionVm_->setStepOver(false);
    sessionVm_->setStepOut(false);
    std::string error;
    if (!sessionVm_->debugResume(error)) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32604)},
            {"message", JsonValue::string_("runtime error: " + error)},
        });
        return true;
    }
    sessionPaused_ = sessionVm_->isDebugPaused();
    if (sessionPaused_) {
        emitStopped("breakpoint");
    } else {
        sessionFinished_ = true;
        emitTerminated();
    }
    out.result = JsonValue::object_({{"allThreadsContinued", JsonValue::bool_(true)}});
    return true;
}

bool DapServer::handleStepOver(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    if (!sessionVm_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("no debug session active")},
        });
        return true;
    }
    if (sessionFinished_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("session already terminated")},
        });
        return true;
    }
    if (!sessionStarted_) {
        std::string runError;
        if (!startSession(runError)) {
            out.error = JsonValue::object_({
                {"code", JsonValue::int_(-32603)},
                {"message", JsonValue::string_("failed to start session: " + runError)},
            });
            return true;
        }
        out.result = JsonValue::object_({});
        return true;
    }
    sessionVm_->setStepOver(true);
    std::string error;
    const bool ok = sessionVm_->debugResume(error);
    sessionVm_->setStepInto(false);
    sessionVm_->setStepOver(false);
    sessionVm_->setStepOut(false);
    if (!ok) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32604)},
            {"message", JsonValue::string_("runtime error: " + error)},
        });
        return true;
    }
    sessionPaused_ = sessionVm_->isDebugPaused();
    if (sessionPaused_) {
        emitStopped("step");
    } else {
        sessionFinished_ = true;
        emitTerminated();
    }
    out.result = JsonValue::object_({});
    return true;
}

bool DapServer::handleStepInto(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    if (!sessionVm_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("no debug session active")},
        });
        return true;
    }
    if (sessionFinished_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("session already terminated")},
        });
        return true;
    }
    if (!sessionStarted_) {
        std::string runError;
        if (!startSession(runError)) {
            out.error = JsonValue::object_({
                {"code", JsonValue::int_(-32603)},
                {"message", JsonValue::string_("failed to start session: " + runError)},
            });
            return true;
        }
        out.result = JsonValue::object_({});
        return true;
    }
    sessionVm_->setStepInto(true);
    std::string error;
    const bool ok = sessionVm_->debugResume(error);
    sessionVm_->setStepInto(false);
    sessionVm_->setStepOver(false);
    sessionVm_->setStepOut(false);
    if (!ok) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32604)},
            {"message", JsonValue::string_("runtime error: " + error)},
        });
        return true;
    }
    sessionPaused_ = sessionVm_->isDebugPaused();
    if (sessionPaused_) {
        emitStopped("step");
    } else {
        sessionFinished_ = true;
        emitTerminated();
    }
    out.result = JsonValue::object_({});
    return true;
}

bool DapServer::handleStepOut(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    if (!sessionVm_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("no debug session active")},
        });
        return true;
    }
    if (sessionFinished_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("session already terminated")},
        });
        return true;
    }
    if (!sessionStarted_) {
        std::string runError;
        if (!startSession(runError)) {
            out.error = JsonValue::object_({
                {"code", JsonValue::int_(-32603)},
                {"message", JsonValue::string_("failed to start session: " + runError)},
            });
            return true;
        }
        out.result = JsonValue::object_({});
        return true;
    }
    sessionVm_->setStepOut(true);
    std::string error;
    const bool ok = sessionVm_->debugResume(error);
    sessionVm_->setStepInto(false);
    sessionVm_->setStepOver(false);
    sessionVm_->setStepOut(false);
    if (!ok) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32604)},
            {"message", JsonValue::string_("runtime error: " + error)},
        });
        return true;
    }
    sessionPaused_ = sessionVm_->isDebugPaused();
    if (sessionPaused_) {
        emitStopped("step");
    } else {
        sessionFinished_ = true;
        emitTerminated();
    }
    out.result = JsonValue::object_({});
    return true;
}

bool DapServer::handlePause(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    if (sessionFinished_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("session already terminated")},
        });
        return true;
    }
    if (!sessionPaused_) {
        out.error = JsonValue::object_({
            {"code", JsonValue::int_(-32603)},
            {"message", JsonValue::string_("cannot pause while running")},
        });
        return true;
    }
    out.result = JsonValue::object_({});
    return true;
}

bool DapServer::handleDisconnect(const IncomingMessage& msg, OutgoingMessage& out) {
    out.isRequest = true;
    out.id = msg.id;
    out.result = JsonValue::object_({});
    sessionVm_.reset();
    sessionModule_.reset();
    return true;
}

std::string DapServer::formatValue(const ir::Constant& v) {
    if (std::holds_alternative<std::monostate>(v)) return "nil";
    if (std::holds_alternative<bool>(v)) return std::get<bool>(v) ? "true" : "false";
    if (std::holds_alternative<std::int64_t>(v)) return std::to_string(std::get<std::int64_t>(v));
    if (std::holds_alternative<double>(v)) return std::to_string(std::get<double>(v));
    if (std::holds_alternative<std::string>(v)) return "\"" + std::get<std::string>(v) + "\"";
    return "<complex>";
}

bool DapServer::startSession(std::string& error) {
    if (!sessionVm_) {
        error = "no debug session active";
        return false;
    }
    sessionStarted_ = true;
    if (!sessionVm_->debugResume(error)) return false;
    if (sessionVm_->isDebugPaused()) {
        sessionPaused_ = true;
        emitStopped("breakpoint");
    } else {
        sessionFinished_ = true;
        emitTerminated();
    }
    return true;
}

void DapServer::emitStopped(const char* reason) {
    OutgoingMessage event;
    event.isRequest = false;
    event.method = "stopped";
    event.params = JsonValue::object_({
        {"reason", JsonValue::string_(reason)},
        {"allThreadsStopped", JsonValue::bool_(true)},
        {"threadId", JsonValue::int_(1)},
    });
    writeMessage(event);
}

void DapServer::emitTerminated() {
    OutgoingMessage event;
    event.isRequest = false;
    event.method = "terminated";
    event.params = JsonValue::object_({});
    writeMessage(event);
}

int DapServer::run() {
    std::string error;
    for (;;) {
        for (;;) {
            IncomingMessage msg;
            const ParseResult result = tryParseMessage(pimpl_->inputBuffer, pimpl_->inputPos, msg, error);
            if (result == ParseResult::Message) {
                if (!dispatch(msg, error)) return 0;
                continue;
            }
            if (result == ParseResult::Error) {
                std::cerr << error << '\n';
                return 1;
            }
            break;
        }
        if (!readChunk(pimpl_->inputBuffer, error)) return 0;
    }
}

}  // namespace vyx::dap
