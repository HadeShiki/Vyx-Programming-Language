#pragma once

#include "vyx/gc.h"
#include "vyx/native_abi.h"
#include "vyx/vm/bytecode.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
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
    ~Vm();

    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;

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

    /* Register a C function callable from Vyx bytecode as `name`. */
    void registerNative(const std::string& name, NativeFn fn);

    /* Register a native-module C function (VyxNativeFn calling convention)
       callable from Vyx bytecode as `name`. */
    void registerNativeC(const std::string& name, VyxNativeFn fn, void* user_data);

    /* Load a native module (.dll/.so) from `path`, verify its ABI version,
       and register all of its exported natives. Returns false on error. */
    bool loadNativeModule(const std::string& path, std::string& error);

    VyxGC* gc() const { return gc_; }
    std::optional<int> exitCode() const { return exitCode_; }

    /* Instructions executed since the last collection (diagnostics). */
    std::uint64_t instructionsSinceGc() const { return instructions_since_gc_; }

private:
    struct Handler {
        std::size_t frameDepth = 0;
        std::size_t catchIp = 0;
        std::size_t stackSize = 0;
    };

    VyxGC* gc_ = nullptr;
    std::uint64_t instructions_since_gc_ = 0;
    std::uint64_t gc_threshold_ = 10000;
    std::vector<ir::GCHandle> mark_stack_;
    std::vector<Handler> handlers_;
    std::string currentError_;
    std::optional<int> exitCode_;
    std::unordered_map<std::string, NativeFn> natives_;
    /* Loaded native module handles, freed when the Vm is destroyed. */
    std::vector<void*> loadedModules_;

    void collectGarbage(std::vector<Frame>& frames,
                        const std::vector<Proto>& functions);

    static std::string format(VyxGC* gc, const ir::Constant& value);
};

}  // namespace vyx::vm
