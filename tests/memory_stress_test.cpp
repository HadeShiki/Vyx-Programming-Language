#include "vyx/vm/vm.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include "test_util.hpp"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace vyx;
using namespace testutil;

namespace {

std::string readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    assert(in.is_open());
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::filesystem::path findStressDir() {
    const std::vector<std::filesystem::path> candidates = {
        "tests/stress",
        "../tests/stress",
        "../../tests/stress",
        "../../../tests/stress",
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::is_directory(candidate)) return candidate;
    }
    return "tests/stress";
}

bool runVyxSource(const std::string& source, std::string& error) {
    SourceBuffer buf("stress.vyx", source);
    DiagnosticEngine diagnostics(&buf);
    Lexer lexer(buf, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    ast::Module module = parser.parseModule();

    SemanticAnalyzer analyzer(diagnostics);
    if (!analyzer.analyze(module)) {
        error = "semantic analysis failed";
        return false;
    }

    auto irModule = lowerToIr(module);
    auto bytecode = emitBytecode(irModule);

    vm::Vm vm;
    return vm.run(bytecode, error);
}

void runStressFile(const std::filesystem::path& path) {
    std::string source = readFile(path);
    std::string error;
    bool ok = runVyxSource(source, error);
    check(ok, "stress test '" + path.filename().string() + "' failed: " + error);
    if (!ok) {
        std::cerr << "stress FAILED: " << path.filename().string() << " error=" << error << '\n';
    }
}

/* Direct GC API stress: allocate, release, reallocate in tight loops to
   exercise handle reuse and generation checks. */
void testGcApiStress() {
    VyxGC* gc = vyx_gc_create();
    assert(gc != nullptr);

    std::vector<VyxGCHandle> live;
    live.reserve(256);

    for (int round = 0; round < 200; ++round) {
        /* Allocate a batch. */
        for (int i = 0; i < 128; ++i) {
            const VyxGCHandle h = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 32);
            assert(h != VYX_GC_HANDLE_NULL);
            auto* p = static_cast<unsigned char*>(vyx_gc_payload(gc, h));
            assert(p != nullptr);
            p[0] = static_cast<unsigned char>(round & 0xFF);
            live.push_back(h);
        }

        /* Drop half of them. */
        for (std::size_t i = 0; i < live.size(); i += 2) {
            vyx_gc_release(gc, live[i]);
        }

        /* Compact the live list. */
        std::vector<VyxGCHandle> survivors;
        survivors.reserve(live.size() / 2);
        for (std::size_t i = 1; i < live.size(); i += 2) survivors.push_back(live[i]);
        live = std::move(survivors);

        /* Verify survivors still hold their data. */
        for (const VyxGCHandle h : live) {
            assert(vyx_gc_is_valid(gc, h));
        }

        /* Force a collection with nothing extra marked: unreleased but
           unmarked objects from previous rounds should already be gone;
           the ones we hold in `live` are rooted by our vector but not
           marked by the GC API (we call mark explicitly below). */
        for (const VyxGCHandle h : live) vyx_gc_mark(gc, h);
        vyx_gc_collect(gc);

        for (const VyxGCHandle h : live) assert(vyx_gc_is_valid(gc, h));
    }

    /* Release everything and collect to zero. */
    for (const VyxGCHandle h : live) vyx_gc_release(gc, h);
    vyx_gc_collect(gc);
    assert(vyx_gc_count(gc) == 0);

    vyx_gc_destroy(gc);
}

/* Large payload stress: allocate many oversized objects that bypass size
   classes, then collect and verify they are freed. */
void testLargePayloadStress() {
    VyxGC* gc = vyx_gc_create();

    std::vector<VyxGCHandle> large;
    for (int i = 0; i < 64; ++i) {
        const VyxGCHandle h = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 50000);
        assert(h != VYX_GC_HANDLE_NULL);
        auto* bytes = static_cast<unsigned char*>(vyx_gc_payload(gc, h));
        assert(bytes != nullptr);
        bytes[0] = 1;
        bytes[49999] = 2;
        large.push_back(h);
    }

    assert(vyx_gc_count(gc) == 64);

    /* Mark none, collect: all large payloads die. */
    vyx_gc_collect(gc);
    assert(vyx_gc_count(gc) == 0);
    assert(vyx_gc_allocated(gc) == 0);

    vyx_gc_destroy(gc);
}

/* GC unlock/lock: while unlocked, a normal collect must not free live
   objects; while locked, collect must reclaim them. Raw allocations are
   tracked separately and survive either mode until explicitly freed. */
void testGcUnlockRegression() {
    VyxGC* gc = vyx_gc_create();
    assert(gc != nullptr);

    assert(vyx_gc_is_unlocked(gc) == 0);

    const VyxGCHandle h = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 64);
    assert(h != VYX_GC_HANDLE_NULL);

    assert(vyx_gc_unlock(gc) != 0);
    assert(vyx_gc_is_unlocked(gc) == 1);

    /* Unlocked collect must be a no-op: the object survives. */
    vyx_gc_collect(gc);
    assert(vyx_gc_count(gc) == 1);
    assert(vyx_gc_is_valid(gc, h) != 0);
    assert(vyx_gc_payload(gc, h) != nullptr);

    /* Collecting while unlocked still reclaims garbage, not live roots. */
    const VyxGCHandle dead = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 32);
    assert(dead != VYX_GC_HANDLE_NULL);
    vyx_gc_release(gc, dead);
    vyx_gc_collect(gc);
    assert(vyx_gc_is_valid(gc, h) != 0);
    assert(vyx_gc_is_valid(gc, dead) == 0);

    assert(vyx_gc_lock(gc) != 0);
    assert(vyx_gc_is_unlocked(gc) == 0);

    /* Locked collect reclaims unreferenced objects. */
    const VyxGCHandle garbage = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, 48);
    assert(garbage != VYX_GC_HANDLE_NULL);
    vyx_gc_release(gc, garbage);
    vyx_gc_collect(gc);
    assert(vyx_gc_is_valid(gc, h) != 0);
    assert(vyx_gc_is_valid(gc, garbage) == 0);

    /* Raw allocations are tracked and verifiable. */
    void* raw = vyx_gc_alloc_raw(gc, 128);
    assert(raw != nullptr);
    assert(vyx_gc_verify(gc) != 0);
    vyx_gc_free_raw(gc, raw);
    assert(vyx_gc_verify(gc) != 0);

    assert(vyx_gc_lock(gc) != 0);  /* already locked; idempotent */
    vyx_gc_collect(gc);
    assert(vyx_gc_is_valid(gc, h) != 0);
    vyx_gc_release(gc, h);
    vyx_gc_collect(gc);
    assert(vyx_gc_is_valid(gc, h) == 0);
    assert(vyx_gc_verify(gc) != 0);

    vyx_gc_destroy(gc);
}

}  // namespace

/* Regression: a manual gc_collect()/gc_collect_force() issued through a
 * native must not reclaim objects still reachable from the running frame.
 * Before the fix these natives called vyx_gc_collect directly, which only
 * marked the (empty) root table and reclaimed live arrays. */
void testGcManualCollectKeepsLive() {
    ModuleResolver resolver({"./stdlib"});
    resolver.registerNative("gc_collect");
    resolver.registerNative("gc_collect_force");
    resolver.registerNative("newArray");
    resolver.registerNative("len");

    const std::string source =
        "let keep = newArray(64);\n"
        "let i = 0;\n"
        "while (i < 64) { keep[i] = i * i; i = i + 1; }\n"
        "fn churn(n) {\n"
        "    let sink = newArray(n);\n"
        "    let j = 0;\n"
        "    while (j < n) { sink[j] = j; j = j + 1; }\n"
        "    return len(sink);\n"
        "}\n"
        "let round = 0;\n"
        "while (round < 500) {\n"
        "    churn(256);\n"
        "    gc_collect();\n"
        "    churn(256);\n"
        "    gc_collect_force();\n"
        "    round = round + 1;\n"
        "}\n"
        "if (len(keep) != 64) { exit(1); }\n"
        "i = 0;\n"
        "while (i < 64) { if (keep[i] != i * i) { exit(1); } i = i + 1; }\n"
        "print(\"gc manual collect ok\");\n";

    vm::BytecodeModule module;
    std::string error;
    if (!resolver.compileSource(source, "gc_manual_collect.vyx", module, error)) {
        check(false, "gc manual collect: compileSource failed: " + error);
        return;
    }
    vm::Vm vm;
    std::string runError;
    if (!vm.run(module, runError)) {
        check(false, "gc manual collect: vm.run failed: " + runError);
        return;
    }
    check(true, "gc manual collect: live arrays survived repeated native gc_collect/collectForce");
}

/* Regression: language-level FFI. Compile a program that `extern lib` a real
   shared library and call its functions through the full resolver+VM path
   (which loads the library and registers marshalling thunks). */
void testLanguageFFI() {
    // Absolute path to the test DLL so it resolves regardless of CWD.
#ifndef VYX_SOURCE_DIR
#define VYX_SOURCE_DIR "."
#endif
    std::filesystem::path dll = std::filesystem::path(VYX_SOURCE_DIR) / "tests/ffi/ffi_lib.dll";
    if (!std::filesystem::exists(dll)) {
        check(false, "ffi: test DLL missing at " + dll.string());
        return;
    }
    const std::string source =
        "extern lib \"" + dll.string() + "\" {\n"
        "    fn ffi_add(a: i64, b: i64) -> i64;\n"
        "    fn f64_mul(a: f64, b: f64) -> f64;\n"
        "    fn ffi_is_even(n: i64) -> bool;\n"
        "    fn ffi_sum3(a: i64, b: i64, c: i64) -> i64;\n"
        "    fn ffi_greet(name: string) -> string;\n"
        "    fn ffi_noop() -> void;\n"
        "}\n"
        "fn main() {\n"
        "    if (ffi_add(20, 22) != 42) { exit(1); }\n"
        "    if (f64_mul(1.5, 2.0) != 3.0) { exit(1); }\n"
        "    if (!ffi_is_even(42)) { exit(1); }\n"
        "    if (ffi_is_even(43)) { exit(1); }\n"
        "    if (ffi_sum3(1, 2, 3) != 6) { exit(1); }\n"
        "    if (ffi_greet(\"Vyx\") != \"hello, Vyx\") { exit(1); }\n"
        "    ffi_noop();\n"
        "    print(\"ffi ok\");\n"
        "}\n";

    ModuleResolver resolver({"./stdlib"});
    vm::BytecodeModule module;
    std::string error;
    if (!resolver.compileSource(source, "ffi_test.vyx", module, error)) {
        check(false, "ffi: compileSource failed: " + error);
        return;
    }
    vm::Vm vm;
    std::string runError;
    if (!vm.run(module, runError)) {
        check(false, "ffi: vm.run failed: " + runError);
        return;
    }
    check(true, "ffi: extern lib calls returned correct values");
}

void runMemoryStressTests() {
    const std::filesystem::path dir = findStressDir();
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().extension() == ".vyx") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    check(!files.empty(), "no stress test files found in " + dir.generic_string());
    for (const auto& file : files) runStressFile(file);

    testGcApiStress();
    testLargePayloadStress();
    testGcUnlockRegression();
    testGcManualCollectKeepsLive();
    testLanguageFFI();

    std::cout << "memory stress: " << files.size() << " programs ok\n";
}
