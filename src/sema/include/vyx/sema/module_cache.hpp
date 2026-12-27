#pragma once

#include "vyx/ir/ir.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace vyx {

/* Optional compile-stage profiling, enabled with VYX_PROFILE_COMPILE=1.
   mark(stage) prints the elapsed ms for `stage` (work since the previous
   mark) and accumulates a running total; total() prints the cumulative. */
struct CompileProfiler {
    bool enabled_ = false;
    std::chrono::steady_clock::time_point t0_;
    std::uint64_t total_ns_ = 0;
    void enable();
    void mark(const std::string& stage);
    void total();
    /* Print an informational sub-timestamp without affecting the running
       total or clock (used for intra-phase breakdowns). */
    void note(const std::string& label, std::chrono::nanoseconds ns);
};
extern CompileProfiler g_profile;

/* Incremental compilation: per-module lowered-IR cache. */
std::string ensureCacheDir(const std::string& mainPath);
std::uint64_t fnv1a(std::string_view s);
std::string hexEncode(std::uint64_t v);
bool saveModuleCache(const std::string& path, const ir::Module& module,
                     std::uint64_t hash);
bool loadModuleCache(const std::string& path, std::uint64_t hash,
                     ir::Module& out);

/* Serialize a lowered module to its cache byte format (no file I/O), so the
   bytes can be written to disk on a background thread. */
std::string serializeModuleToBytes(const ir::Module& module, std::uint64_t hash);

/* Writes per-module caches to disk on a background thread so the compile
   critical path does not block on their I/O. The caches are derived and
   rebuildable, and finish() (run by the destructor) joins the writer before
   the enclosing operation returns, so caches are still flushed before use. */
class AsyncModuleCacheWriter {
public:
    AsyncModuleCacheWriter();
    ~AsyncModuleCacheWriter();
    void submit(std::string path, std::string bytes);
    void finish();
private:
    struct Job { std::string path; std::string bytes; };
    void run();
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    bool stop_ = false;
    bool started_ = false;
};
bool retargetCalls(ir::Module& module,
                   const std::unordered_map<std::string, int>& indexByName,
                   std::string& error);

}  // namespace vyx