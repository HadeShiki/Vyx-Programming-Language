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

/* State of a lightweight fiber scheduled by the Vm. */
enum class FiberState { Runnable, Blocked, Done };

/* A channel for fiber communication. Buffer holds ir::Constant values
   (whose GC handles are marked during collection). Capacity 0 = rendezvous. */
struct Channel {
    std::vector<ir::Constant> buffer;
    std::size_t capacity = 0;
    std::size_t head = 0, tail = 0, count = 0;
    bool closed = false;
    /* Fiber indices waiting to send / receive on this channel. */
    std::vector<std::size_t> waitingSenders;
    std::vector<std::size_t> waitingReceivers;
};

using NativeFn = std::function<ir::Constant(int argc, const ir::Constant* argv)>;

/* Register/stack interpreter for Vyx bytecode.
 *
 * Single OS thread, M:N lightweight fibers. One Vm per OS thread; the VM
 * schedules multiple cooperatively-scheduled fibers, each with its own call
 * stack, sharing one heap and one collector. The collector is owned by the Vm
 * and destroyed with it. */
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

    /* --- Fiber scheduling --- */
    /* Number of fibers currently known to the VM. */
    std::size_t fiberCount() const { return fibers_.size(); }
    /* State of fiber at `index`. */
    FiberState fiberState(std::size_t index) const { return fibers_[index].state; }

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

    /* One lightweight fiber: its own call stack and execution state. */
    struct Fiber {
        std::vector<Frame> frames;
        FiberState state = FiberState::Runnable;
        /* Function index and args for the first entry frame (fiber 0 / spawn). */
        int entryIndex = -1;
        std::vector<ir::Constant> entryArgs;
        /* Channel the fiber is blocked on (-1 = not blocked). */
        int blockedChannel = -1;
        /* For a blocked recv: register on this fiber to receive into. */
        int recvDstReg = -1;
        /* For a blocked send: the value to deposit once a receiver appears. */
        ir::Constant sendValue;
        /* For a blocked send: destination register on the sender fiber. */
        int sendDstReg = -1;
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

    /* --- Fiber scheduler state --- */
    /* All fibers; index 0 is the main fiber. */
    std::vector<Fiber> fibers_;
    /* Index of the fiber currently executing (its frames are in frames_). */
    std::size_t currentFiber_ = 0;
    /* Channels owned by this VM. */
    std::vector<Channel> channels_;
    /* How many instructions to run a fiber before preemptive yield. */
    static constexpr std::size_t kTimeSlice = 256;
    /* Sentinel fiber index meaning "none runnable". */
    static constexpr std::size_t kNullFiber = static_cast<std::size_t>(-1);

    /* --- Debug state --- */
    /* Execution frame stack (member so it persists across pause/resume and
       fiber switches). */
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

    /* Result of running one fiber's time slice. */
    enum class FiberResult { Done, Yielded, Blocked, Error };

    FiberResult execute(const BytecodeModule& module, int entryIndex,
                       const std::vector<ir::Constant>& args, ir::Constant* resultOut,
                       std::vector<ir::Constant>* finalLocals,
                       std::vector<ir::Constant>* finalRegs,
                       std::string& error);

    /* Run fiber at `index` for up to one time slice. Returns the fiber result. */
    FiberResult runFiber(const BytecodeModule& module, std::size_t fiberIndex,
                         std::string& error);

    /* Schedule fibers round-robin until all are Done or blocked (deadlock). */
    bool scheduleFibers(const BytecodeModule& module, std::string& error);

    void collectGarbage(std::vector<Frame>& frames,
                        const std::vector<Proto>& functions);

    /* Mark roots across all fibers (not just the current one) plus channels. */
    void markAllFiberRoots(VyxGC* gc);

    static std::string format(VyxGC* gc, const ir::Constant& value);
};

}  // namespace vyx::vm
