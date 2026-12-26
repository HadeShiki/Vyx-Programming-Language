#pragma once

#include "vyx/ir/ir.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace vyx {

/* Optional compile-stage profiling, enabled with VYX_PROFILE_COMPILE=1. */
struct CompileProfiler {
    bool enabled_ = false;
    std::chrono::steady_clock::time_point t0_;
    void enable();
    void mark(const std::string& stage);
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
bool retargetCalls(ir::Module& module,
                   const std::unordered_map<std::string, int>& indexByName,
                   std::string& error);

}  // namespace vyx