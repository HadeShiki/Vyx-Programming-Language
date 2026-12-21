#pragma once

#include "vyx/ir/ir.hpp"
#include "vyx/support/json.hpp"
#include "vyx/vm/bytecode.hpp"
#include "vyx/vm/vm.hpp"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace vyx::dap {

struct Source {
    int sourceReference = 0;
    std::string path;
};

struct Breakpoint {
    bool verified = false;
    int line = 0;
    int column = 0;
    int id = 0;
};

struct StackFrame {
    int id = 0;
    int line = 0;
    int column = 0;
    std::string name;
    Source source;
    int instructionPointerReference = -1;
};

struct Scope {
    int frameId = 0;
    bool expensive = false;
    std::string name;
    int variablesReference = 0;
};

struct Variable {
    std::string name;
    std::string value;
    std::string type;
    int variablesReference = 0;
};

struct Thread {
    int id = 0;
    std::string name;
};

using RequestId = JsonValue;

struct IncomingMessage {
    bool isRequest = false;
    RequestId id;
    std::string method;
    JsonValue params;
    std::size_t contentLength_ = 0;
};

struct OutgoingMessage {
    bool isRequest = false;
    RequestId id;
    std::string method;
    JsonValue result;
    JsonValue error;
    JsonValue params;
};

class DapServer {
public:
    DapServer();
    ~DapServer();

    bool readMessage(IncomingMessage& out, std::string& error);
    void writeMessage(const OutgoingMessage& msg);
    bool dispatch(const IncomingMessage& msg, std::string& error);
    int run();

private:
    struct Impl;
    std::unique_ptr<Impl> pimpl_;

    std::shared_ptr<vm::BytecodeModule> sessionModule_;
    std::shared_ptr<vm::Vm> sessionVm_;
    bool sessionStarted_ = false;
    bool sessionPaused_ = false;
    bool sessionFinished_ = false;

    std::string formatValue(const ir::Constant& v);

    bool startSession(std::string& error);
    void emitStopped(const char* reason);
    void emitTerminated();

    bool handleInitialize(const IncomingMessage& msg, OutgoingMessage& out);
    void handleInitialized(const IncomingMessage& msg);
    bool handleLaunch(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleAttach(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleSetBreakpoints(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleConfigurationDone(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleThreads(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleStackTrace(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleScopes(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleVariables(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleContinue(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleStepOver(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleStepInto(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleStepOut(const IncomingMessage& msg, OutgoingMessage& out);
    bool handlePause(const IncomingMessage& msg, OutgoingMessage& out);
    bool handleDisconnect(const IncomingMessage& msg, OutgoingMessage& out);
};

}  // namespace vyx::dap
