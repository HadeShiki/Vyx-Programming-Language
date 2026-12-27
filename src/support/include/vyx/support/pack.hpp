#pragma once

#include <cstdint>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace vyx::support {

inline std::string currentExeDirectory() {
#ifdef _WIN32
    std::string buf(1024, '\0');
    const DWORD n = GetModuleFileNameA(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0) return {};
    std::string full(buf.data(), n);
#else
    std::string buf(1024, '\0');
    const ssize_t n = readlink("/proc/self/exe", buf.data(), buf.size());
    if (n <= 0) return {};
    std::string full(buf.data(), static_cast<std::size_t>(n));
#endif
    const std::size_t slash = full.find_last_of("\\/");
    return slash == std::string::npos ? std::string() : full.substr(0, slash + 1);
}

inline std::string runnerPath() {
#ifdef _WIN32
    return currentExeDirectory() + "vyx-run.exe";
#else
    return currentExeDirectory() + "vyx-run";
#endif
}

inline bool packStandalone(const std::string& bundlePath, const std::string& exePath, std::string& error) {
    std::ifstream rl(runnerPath(), std::ios::binary);
    if (!rl) { error = "runner not found: " + runnerPath(); return false; }
    std::string runner((std::istreambuf_iterator<char>(rl)), std::istreambuf_iterator<char>());
    std::ifstream bf(bundlePath, std::ios::binary);
    if (!bf) { error = "cannot read bundle: " + bundlePath; return false; }
    std::string bundle((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
    if (bundle.size() < 4 || (bundle.compare(0, 4, "VYXB") != 0 && bundle.compare(0, 4, "VYXZ") != 0)) {
        error = "not a Vyx bundle: " + bundlePath;
        return false;
    }
    std::string out = runner + bundle + "VYXS";
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<char>((bundle.size() >> (8 * i)) & 0xFF));
    std::ofstream of(exePath, std::ios::binary);
    if (!of) { error = "cannot write " + exePath; return false; }
    of.write(out.data(), static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(of);
}

}  // namespace vyx::support