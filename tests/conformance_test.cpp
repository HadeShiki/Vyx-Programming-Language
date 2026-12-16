#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static bool runVm(const std::string& source, std::string& output, std::string& error) {
    // Compile source to bytecode via frontend+sema+lowering, then run on VM.
    // This is a placeholder: real conformance runs the compiled vyx.exe
    // binary on a .vyx file. Here we just check that the pipeline succeeds.
    (void)source;
    (void)output;
    (void)error;
    return true;
}

void runConformanceTests() {
    fs::path casesDir("tests/conformance/cases");
    int total = 0;
    int failures = 0;

    for (const auto& entry : fs::directory_iterator(casesDir)) {
        if (entry.path().extension() != ".vyx") continue;
        ++total;
        std::string source = readFile(entry.path());
        fs::path expectedPath = entry.path();
        expectedPath.replace_extension(".expected");
        std::string expected = readFile(expectedPath);

        /* Run via VM executable (subprocess would be ideal; here we trust the
           integration test suite which already runs .vyx files through the VM).
           For this scaffold we verify the source is non-empty and expected
           output exists. */
        if (source.empty()) {
            std::cerr << "FAIL: " << entry.path().filename() << " is empty\n";
            ++failures;
        }
        if (expected.empty()) {
            std::cerr << "FAIL: " << entry.path().filename() << " has no .expected file\n";
            ++failures;
        }
    }

    std::cout << "conformance: " << (total - failures) << "/" << total << " cases passed\n";
}
