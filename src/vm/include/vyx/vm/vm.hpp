#pragma once

#include "vyx/gc.h"
#include "vyx/native_abi.h"
#include "vyx/vm/bytecode.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <unordered_set>
namespace vyx::vm {

struct Frame;

using NativeFn = std::function<ir::Constant(int argc, const ir::Constant* argv)>;

/* Register/stack interpreter for Vyx bytecode.
 *
 * Single-threaded: one Vm per thread. The collector is owned by the Vm and
 * destroyed with it. */
class Vm {
public:
    Vm();
    Vm(VyxGCMode mode);
    ~Vm();

    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;

    void setProgramArgs(std::vector<std::string> args) { programArgs_ = std::move(args); }

    bool run(const BytecodeModule& module, std::string& error);
    bool runSession(const BytecodeModule& module,
                    const std::vector<ir::Constant>& initialLocals,
                    std::vector<ir::Constant>* finalLocals,
                    std::vector<ir::Constant>* finalRegs,
                    std::string& error);

    /* Run a specific function by index with the given arguments.
       The return value is written to `out`. Returns false on error. */
    bool runFunction(const BytecodeModule& module, int fnIndex,
                     const std::vector<ir::Constant>& args,
                     ir::Constant& out, std::string& error);

    /* --- Debug support --- */

    /* Set a breakpoint at instruction index `ip` of function `fnIndex`. */
    void setBreakpoint(int fnIndex, std::size_t ip);

    /* Clear a breakpoint. */
    void clearBreakpoint(int fnIndex, std::size_t ip);

    /* Clear all breakpoints. */
    void clearAllBreakpoints();

    /* Enable/disable step-into mode (pauses after every instruction). */
    void setStepInto(bool enabled);

    /* Enable/disable step-over: pause after the next instruction in the
       current frame, or when the current frame returns. */
    void setStepOver(bool enabled);

    /* Enable/disable step-out: pause when the current frame returns. */
    void setStepOut(bool enabled);

    /* Returns true if the VM is currently paused at a breakpoint/step. */
    bool isDebugPaused() const;

    /* Resume execution after a pause. Returns false on runtime error. */
    bool debugResume(std::string& error);

    /* Bind the Vm to a module for debugging without starting execution. */
    void attachDebugModule(const BytecodeModule& module);

    /* Get the number of frames on the stack. */
    std::size_t getStackFrameCount() const;

    /* Get locals of frame at `frameIndex` (0 = top/most recent). */
    const std::vector<ir::Constant>* getFrameLocals(std::size_t frameIndex) const;

    /* Get registers of frame at `frameIndex`. */
    const std::vector<ir::Constant>* getFrameRegs(std::size_t frameIndex) const;

    /* Get the current instruction pointer of frame at `frameIndex`. */
    std::size_t getFrameIp(std::size_t frameIndex) const;

    /* Get the proto (function) of frame at `frameIndex`. */
    const Proto* getFrameProto(std::size_t frameIndex) const;

    /* Get the name of the function at `frameIndex`. */
    std::string getFrameName(std::size_t frameIndex) const;

    /* Register a C function callable from Vyx bytecode as `name`. */
    void registerNative(const std::string& name, NativeFn fn);

    /* Register a native-module C function (VyxNativeFn calling convention)
       callable from Vyx bytecode as `name`. */
    void registerNativeC(const std::string& name, VyxNativeFn fn, void* user_data);

    /* Load a native module (.dll/.so) from `path`, verify its ABI version,
       and register all of its exported natives. Returns false on error. */
    bool loadNativeModule(const std::string& path, std::string& error);

    VyxGC* gc() const { return gc_; }
    VyxGCMode gcMode() const { return gcMode_; }
    void setGcThreshold(std::uint64_t threshold) { gc_threshold_ = threshold; }
    std::optional<int> exitCode() const { return exitCode_; }

    /* Instructions executed since the last collection (diagnostics). */
    std::uint64_t instructionsSinceGc() const { return instructions_since_gc_; }

    /* Module currently executing, used by the mark-roots GC callback so a
     * manual vyx_gc_collect() from a native keeps every constant alive. */
    const vyx::vm::BytecodeModule* currentModule() const { return current_module_; }

    /* Perform the full transitive marking over all live frames and the current
     * module's constants. Installed as the GC mark-roots callback so manual
     * collections from natives do not collect still-live objects. */
    void markGcRoots(VyxGC* gc);

/* Register a C function (resolved symbol) as a native with the given Vyx
     signature, building a marshalling thunk. Returns false if the signature
     is unsupported or the function pointer is null. */
    bool registerExternFn(const std::string& name, const std::vector<std::string>& paramTypes,
                          const std::string& returnType, void* funcPtr, std::string& error);

    /* Load every extern library in the module, resolving its symbols and
       registering thunks. Call before executing. Returns false on the first
       load/resolve error. */
    bool loadExternLibs(const std::vector<BytecodeModule::ExternLib>& libs, std::string& error);

private:
    struct Handler {
        std::size_t frameDepth = 0;
        std::size_t catchIp = 0;
        std::size_t stackSize = 0;
    };

    VyxGC* gc_ = nullptr;
    VyxGCMode gcMode_ = VYX_GC_MODE_TRACING;
    /* Bytecode module currently executing (for the GC mark-roots callback). */
    const vyx::vm::BytecodeModule* current_module_ = nullptr;
    std::uint64_t instructions_since_gc_ = 0;
    std::uint64_t gc_threshold_ = 10000;
    std::vector<ir::GCHandle> mark_stack_;
    std::vector<Handler> handlers_;
    std::string currentError_;
    std::optional<int> exitCode_;
    std::unordered_map<std::string, NativeFn> natives_;
    std::vector<std::string> programArgs_;
    /* Loaded native module handles, freed when the Vm is destroyed. */
    std::vector<void*> loadedModules_;

    /* --- Debug state --- */
    /* Execution frame stack (member so it persists across pause/resume). */
    std::vector<Frame> frames_;
    /* Paused at breakpoint or single step. */
    bool debugPaused_ = false;
    /* Step into every instruction. */
    bool debugStepInto_ = false;
    /* Why the VM paused, so a resume can skip the breakpoint it stopped on. */
    enum class PauseKind { None, Breakpoint, Step };
    PauseKind pauseKind_ = PauseKind::None;
    /* (fnIndex, ip) to skip once when resuming from a breakpoint pause. */
    std::optional<std::pair<int, std::size_t>> resumeSkip_;
    /* Step-over bookkeeping: depth and ip of the frame at request time. */
    static constexpr std::size_t kNoStepDepth = static_cast<std::size_t>(-1);
    std::size_t stepOverDepth_ = kNoStepDepth;
    std::size_t stepOverStartIp_ = 0;
    /* Step-out bookkeeping: frame depth that must be popped. */
    std::size_t stepOutDepth_ = kNoStepDepth;
    /* True when resuming a paused session (keep frames instead of restarting). */
    bool resuming_ = false;
    /* Breakpoints: set of (fnIndex, ip) pairs. */
    std::set<std::pair<int, std::size_t>> debugBreakpoints_;
    /* Module currently being debugged (for debugResume). */
    const BytecodeModule* debugModule_ = nullptr;

    bool execute(const BytecodeModule& module, int entryIndex,
                 const std::vector<ir::Constant>& args, ir::Constant* resultOut,
                 std::vector<ir::Constant>* finalLocals,
                 std::vector<ir::Constant>* finalRegs,
                 std::string& error);

    void collectGarbage(std::vector<Frame>& frames,
                        const std::vector<Proto>& functions);

    static std::string format(VyxGC* gc, const ir::Constant& value);
};

}  // namespace vyx::vm
