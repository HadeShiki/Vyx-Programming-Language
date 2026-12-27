#include "vyx/vm/bundle.hpp"
#include "vyx/vm/validate.hpp"
#include "vyx/vm/vm.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace vm = vyx::vm;

namespace {

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool writeFile(const std::string& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

std::string selfPath() {
#ifdef _WIN32
    std::vector<char> buf(1024);
    DWORD n = GetModuleFileNameA(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    return std::string(buf.data(), n);
#else
    return "/proc/self/exe";
#endif
}

bool isBundleMagic(const std::string& b) {
    return b.size() >= 4 && (b.compare(0, 4, "VYXB") == 0 || b.compare(0, 4, "VYXZ") == 0);
}

void putU64Le(std::string& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

// Packed layout: <runner bytes><bundle bytes>"VYXS"<u64le bundleLen>
bool extractEmbedded(const std::string& image, std::string& bundle) {
    if (image.size() < 12) return false;
    const std::size_t trailer = image.size() - 12;
    if (image.compare(trailer, 4, "VYXS") != 0) return false;
    std::uint64_t len = 0;
    std::memcpy(&len, image.data() + trailer + 4, 8);
    if (len > trailer) return false;
    bundle.assign(image, trailer - static_cast<std::size_t>(len), static_cast<std::size_t>(len));
    return true;
}

int runModule(vm::BytecodeModule& module, const std::vector<std::string>& args) {
    std::string error;
    if (!vm::validateBytecode(module, error)) { std::cerr << error << "\n"; return 1; }
    vm::Vm vm(module.gcMode);
    vm.setProgramArgs(args);
    if (!vm.run(module, error)) { std::cerr << error << "\n"; return 1; }
    return vm.exitCode().value_or(0);
}

bool runMemory(const std::string& bundle, const std::vector<std::string>& args) {
    vm::BytecodeModule module;
    std::string error;
    if (!vm::loadBundleFromMemory(bundle, module, error)) { std::cerr << error << "\n"; return 1; }
    return runModule(module, args);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "--pack") == 0) {
        if (argc < 4) { std::cerr << "usage: vyx-run --pack <bundle.vxx> <out.exe>\n"; return 1; }
        std::string bundle = readFile(argv[2]);
        if (!isBundleMagic(bundle)) { std::cerr << "not a Vyx bundle: " << argv[2] << "\n"; return 1; }
        std::string out = readFile(selfPath()) + bundle + "VYXS";
        putU64Le(out, bundle.size());
        if (!writeFile(argv[3], out)) { std::cerr << "cannot write " << argv[3] << "\n"; return 1; }
        std::cout << "wrote " << argv[3] << "\n";
        return 0;
    }

    const std::string selfImage = readFile(selfPath());
    std::string embedded;
    const bool packed = extractEmbedded(selfImage, embedded);

    if (argc >= 2) {
        const std::string first = argv[1];
        const std::string head = readFile(first);
        if (!head.empty() && isBundleMagic(head)) {
            vm::BytecodeModule module;
            std::string error;
            if (!vm::loadBundle(first, module, error)) { std::cerr << error << "\n"; return 1; }
            return runModule(module, std::vector<std::string>(argv + 2, argv + argc));
        }
        if (packed) return runMemory(embedded, std::vector<std::string>(argv + 1, argv + argc));
        std::cerr << "not a bundle: " << first << "\n";
        return 1;
    }
    if (packed) return runMemory(embedded, {});
    std::cerr << "usage: vyx-run <program.vxx> [args...]\n"
                 "       vyx-run --pack <program.vxx> <out.exe>\n";
    return 1;
}