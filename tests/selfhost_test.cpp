#include "vyx/vm/bundle.hpp"
#include "vyx/vm/vm.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "test_util.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace vyx;

#ifndef VYX_SOURCE_DIR
#define VYX_SOURCE_DIR "."
#endif

namespace {

std::filesystem::path findSourceRoot() {
    const std::vector<std::filesystem::path> candidates = {
        VYX_SOURCE_DIR,
        ".",
        "..",
        "../..",
        "../../..",
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::is_regular_file(candidate / "selfhost" / "vyxc.vyx"))
            return std::filesystem::weakly_canonical(candidate);
    }
    return std::filesystem::weakly_canonical(VYX_SOURCE_DIR);
}

std::string readBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void registerCompilerNatives(ModuleResolver& resolver) {
    static const char* const natives[] = {
        "str_chr", "str_ord", "arg_count", "arg_at",
        "fs_exists", "fs_read_file", "fs_write_file", "fs_list_dir", "fs_remove", "pack_standalone",
    };
    for (const char* native : natives) resolver.registerNative(native);
}

bool runModule(const vm::BytecodeModule& module, std::vector<std::string> args,
               std::string& error) {
    vm::Vm runner;
    runner.setProgramArgs(std::move(args));
    if (!runner.run(module, error)) return false;
    return !runner.exitCode() || *runner.exitCode() == 0;
}

bool compileFile(const vm::BytecodeModule& compiler, const std::filesystem::path& input,
                 const std::filesystem::path& output, std::string& error) {
    return runModule(compiler, {input.generic_string(), output.generic_string()}, error);
}

std::string captureRunModule(const vm::BytecodeModule& module, std::vector<std::string> args,
                             bool& ranOk, std::string& error,
                             const std::filesystem::path& logPath) {
    std::fflush(stdout);
#ifdef _WIN32
    const int saved = _dup(1);
    const int fd = _open(logPath.generic_string().c_str(),
                         _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY,
                         _S_IREAD | _S_IWRITE);
    _dup2(fd, 1);
    _close(fd);
#else
    const int saved = dup(1);
    const int fd = open(logPath.generic_string().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    dup2(fd, 1);
    close(fd);
#endif
    ranOk = runModule(module, std::move(args), error);
    std::fflush(stdout);
#ifdef _WIN32
    _dup2(saved, 1);
    _close(saved);
#else
    dup2(saved, 1);
    close(saved);
#endif
    return readBytes(logPath);
}

void writeText(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
}

std::string sourceForBinaryWrite(const std::filesystem::path& output) {
    return "let zero = str_chr(0);\n"
           "if (str_ord(zero) != 0) { exit(1); }\n"
           "if (str_ord(str_chr(65)) != 65) { exit(1); }\n"
           "let bytes = str_chr(65) + zero + str_chr(66);\n"
           "writeFile(\"" + output.generic_string() + "\", bytes);\n";
}

}

void runSelfhostTests() {
    const std::filesystem::path root = findSourceRoot();
    const std::filesystem::path compilerSource = root / "selfhost" / "vyxc.vyx";
    testutil::check(std::filesystem::is_regular_file(compilerSource),
                    "selfhost compiler source exists");

    std::string source = readBytes(compilerSource);
    testutil::check(!source.empty(), "selfhost compiler source is readable");

    std::error_code ec;
    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path(ec) / "vyx-selfhost-test";
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    ModuleResolver resolver({root.generic_string()});
    resolver.addSearchPath(root.generic_string());
    registerCompilerNatives(resolver);

    std::string error;
    {
        vm::BytecodeModule hostErrorModule;
        std::string hostError;
        const std::string hostSource =
            "fn first(x) {\n"
            "  return x[5];\n"
            "}\n"
            "let a = [1];\n"
            "print(first(a));\n";
        const bool hostCompiledError = resolver.compileSource(
            hostSource, "host_err.vyx", hostErrorModule, hostError);
        testutil::check(hostCompiledError,
                        "host compiles runtime error sample: " + hostError);
        if (hostCompiledError) {
            vm::Vm hostVm;
            std::string runtimeError;
            const bool ran = hostVm.run(hostErrorModule, runtimeError);
            testutil::check(!ran, "host runtime error fails");
            testutil::check(runtimeError.find(
                                "host_err.vyx:2:11: array index out of bounds") !=
                                std::string::npos,
                            "host runtime error reports file, line and column: " +
                                runtimeError);
        }
    }
    vm::BytecodeModule hostCompiler = resolver.loadProgram(compilerSource.generic_string(), error);
    const bool hostCompiled = error.empty() && !hostCompiler.functions.empty();
    testutil::check(hostCompiled, "host compiles selfhost compiler: " + error);
    if (!hostCompiled) {
        std::filesystem::remove_all(tempDir, ec);
        return;
    }

    const std::filesystem::path stage2 = tempDir / "vyxc_stage2.vxx";
    const bool stage2Built = compileFile(hostCompiler, compilerSource, stage2, error);
    testutil::check(stage2Built, "selfhost compiler compiles itself: " + error);

    vm::BytecodeModule stage2Module;
    if (stage2Built) {
        testutil::check(vm::loadBundle(stage2.generic_string(), stage2Module, error),
                        "stage2 bundle loads: " + error);
    }
    if (stage2Built && !stage2Module.functions.empty()) {
        const std::string stage2Bytes = readBytes(stage2);
        testutil::check(stage2Bytes.size() > 4 && stage2Bytes[0] == 'V' && stage2Bytes[1] == 'Y' &&
                            stage2Bytes[2] == 'X' && stage2Bytes[3] == 'B' &&
                            stage2Bytes[4] == 4,
                        "stage2 bundle is raw VYXB v4");

        const std::filesystem::path stage3 = tempDir / "vyxc_stage3.vxx";
        const bool stage3Built = compileFile(stage2Module, compilerSource, stage3, error);
        testutil::check(stage3Built, "stage2 compiles itself: " + error);
        if (stage3Built) {
            testutil::check(readBytes(stage2) == readBytes(stage3),
                            "selfhost compiler reaches a byte-identical fixpoint");
        }

        const std::filesystem::path helloSource = root / "examples" / "hello.vyx";
        const std::filesystem::path helloBundle = tempDir / "hello.vxx";
        const bool helloBuilt = compileFile(stage2Module, helloSource, helloBundle, error);
        testutil::check(helloBuilt, "selfhost compiler compiles hello.vyx: " + error);
        if (helloBuilt) {
            const std::string helloBytes = readBytes(helloBundle);
            testutil::check(helloBytes.size() >= 5 && helloBytes.size() <= 256,
                            "hello.vxx bundle is compact: " + std::to_string(helloBytes.size()) +
                                " bytes");
            vm::BytecodeModule helloModule;
            const bool loaded = vm::loadBundle(helloBundle.generic_string(), helloModule, error);
            testutil::check(loaded, "hello.vxx loads: " + error);
            if (loaded) {
                testutil::check(!helloModule.sourceFiles.empty() &&
                                    !helloModule.functions.empty() &&
                                    !helloModule.functions[0].lines.empty(),
                                "hello.vxx bundle contains a source line table");
                testutil::check(runModule(helloModule, {}, error),
                                "hello.vxx runs cleanly: " + error);
            }
        }

        static const char* const programs[] = {
            "arrays.vyx", "strings.vyx", "dicts.vyx", "dict_len.vyx", "control.vyx",
            "structs.vyx", "optional.vyx",
        };
        for (const char* program : programs) {
            const std::filesystem::path input = root / "tests" / "integration" / program;
            const std::filesystem::path output = tempDir / (std::string(program) + ".vxx");
            const std::string label = std::string("selfhost compiles ") + program;
            const bool built = compileFile(stage2Module, input, output, error);
            testutil::check(built, label + ": " + error);
            if (!built) continue;
            vm::BytecodeModule module;
            if (!vm::loadBundle(output.generic_string(), module, error)) {
                testutil::check(false, label + " loads: " + error);
                continue;
            }
            testutil::check(runModule(module, {}, error), label + " runs: " + error);
        }

        const std::filesystem::path runtimeErrSource = tempDir / "runtime_err.vyx";
        writeText(runtimeErrSource,
                  "fn first(x) {\n"
                  "  return x[5];\n"
                  "}\n"
                  "let a = [1];\n"
                  "print(first(a));\n");
        const std::filesystem::path runtimeErrBundle = tempDir / "runtime_err.vxx";
        const bool runtimeErrBuilt = compileFile(
            stage2Module, runtimeErrSource, runtimeErrBundle, error);
        testutil::check(runtimeErrBuilt, "selfhost compiles runtime error sample: " + error);
        if (runtimeErrBuilt) {
            vm::BytecodeModule runtimeErrModule;
            const bool loaded =
                vm::loadBundle(runtimeErrBundle.generic_string(), runtimeErrModule, error);
            testutil::check(loaded, "runtime error bundle loads: " + error);
            if (loaded) {
                vm::Vm runtimeVm;
                std::string runtimeError;
                const bool ran = runtimeVm.run(runtimeErrModule, runtimeError);
                testutil::check(!ran, "selfhost runtime error fails");
                testutil::check(runtimeError.find(
                                    "runtime_err.vyx:2:13: array index out of bounds") !=
                                    std::string::npos,
                                "selfhost runtime error reports file, line and column: " +
                                    runtimeError);
            }
        }

        struct FeatureProgram { const char* relative; const char* expected; };
        static const FeatureProgram featurePrograms[] = {
            {"tests/conformance/cases/closure_counter.vyx", "1\n2\n101\n102\n"},
            {"tests/conformance/cases/nested_closure.vyx", "8\n14\n16\n"},
            {"tests/integration/trycatch.vyx", "trycatch ok\n"},
            {"tests/stress/closure_escape.vyx", "closure escape ok\n"},
        };
        for (const auto& program : featurePrograms) {
            const std::filesystem::path input = root / program.relative;
            const std::string stem = input.stem().string();
            const std::filesystem::path output = tempDir / (stem + ".vxx");
            const std::string label = "selfhost compiles " + stem;
            const bool built = compileFile(stage2Module, input, output, error);
            testutil::check(built, label + ": " + error);
            if (!built) continue;
            vm::BytecodeModule module;
            if (!vm::loadBundle(output.generic_string(), module, error)) {
                testutil::check(false, label + " loads: " + error);
                continue;
            }
            bool ranOk = true;
            std::string runError;
            const std::string out = captureRunModule(
                module, {}, ranOk, runError, tempDir / (stem + ".log"));
            testutil::check(ranOk, label + " runs: " + runError);
            testutil::check(out == program.expected,
                            label + " output matches host: " + out);
        }

        const std::filesystem::path featureSource = tempDir / "closure_try_feature.vyx";
        writeText(featureSource,
                  "fn outer(a) {\n"
                  "    fn (b) {\n"
                  "        let keep = a;\n"
                  "        fn (c) {\n"
                  "            return a + b + c + keep;\n"
                  "        }\n"
                  "    }\n"
                  "}\n"
                  "let f = outer(1);\n"
                  "let g = f(2);\n"
                  "print(g(3));\n"
                  "let caught = \"\";\n"
                  "try {\n"
                  "    let arr = [1];\n"
                  "    print(arr[5]);\n"
                  "} catch {\n"
                  "    caught = error;\n"
                  "}\n"
                  "if (strContains(caught, \"closure_try_feature.vyx:15:\") != true) { exit(1); }\n"
                  "print(\"ok\");\n");
        const std::filesystem::path featureBundle = tempDir / "closure_try_feature.vxx";
        const bool featureBuilt = compileFile(stage2Module, featureSource, featureBundle, error);
        testutil::check(featureBuilt, "selfhost compiles nested closure and try/catch: " + error);
        if (featureBuilt) {
            vm::BytecodeModule featureModule;
            if (vm::loadBundle(featureBundle.generic_string(), featureModule, error)) {
                bool featureOk = true;
                std::string featureError;
                const std::string featureOut = captureRunModule(
                    featureModule, {}, featureOk, featureError,
                    tempDir / "closure_try_feature.log");
                testutil::check(featureOk, "nested closure and try/catch runs: " + featureError);
                testutil::check(featureOut == "7\nok\n",
                                "nested closure and caught error location match host: " + featureOut);
            } else {
                testutil::check(false, "nested closure and try/catch bundle loads: " + error);
            }
        }

        const std::filesystem::path genericsPath = root / "tests" / "conformance" / "cases" / "generics.vyx";
        const std::filesystem::path genericsBundle = tempDir / "generics.vxx";
        const bool genericsBuilt = compileFile(stage2Module, genericsPath, genericsBundle, error);
        testutil::check(genericsBuilt, "selfhost compiles generics program: " + error);
        if (genericsBuilt) {
            vm::BytecodeModule genericsModule;
            if (vm::loadBundle(genericsBundle.generic_string(), genericsModule, error)) {
                bool genericsOk = true;
                std::string genericsError;
                const std::string genericsOut = captureRunModule(
                    genericsModule, {}, genericsOk, genericsError,
                    tempDir / "generics.log");
                testutil::check(genericsOk, "generics program runs: " + genericsError);
                testutil::check(genericsOut == "42\nhello\n3.5\n1\ntwo\n8\na\n7\n3\n4\n",
                                "generics program output matches host: " + genericsOut);
            } else {
                testutil::check(false, "generics bundle loads: " + error);
            }
        }

        const std::filesystem::path genericNestedSource = tempDir / "generic_nested.vyx";
        writeText(genericNestedSource,
                  "fn id<T>(x: T): T {\n"
                  "    return x;\n"
                  "}\n"
                  "fn twice<T>(x: T): T {\n"
                  "    return id(x);\n"
                  "}\n"
                  "print(twice(21));\n"
                  "print(twice(\"ok\"));\n"
                  "let maybe: int? = nil;\n"
                  "print(maybe);\n"
                  "print(nil);\n");
        const std::filesystem::path genericNestedBundle = tempDir / "generic_nested.vxx";
        const bool genericNestedBuilt =
            compileFile(stage2Module, genericNestedSource, genericNestedBundle, error);
        testutil::check(genericNestedBuilt, "selfhost compiles nested generics: " + error);
        if (genericNestedBuilt) {
            vm::BytecodeModule genericNestedModule;
            if (vm::loadBundle(genericNestedBundle.generic_string(), genericNestedModule, error)) {
                bool nestedOk = true;
                std::string nestedError;
                const std::string nestedOut = captureRunModule(
                    genericNestedModule, {}, nestedOk, nestedError,
                    tempDir / "generic_nested.log");
                testutil::check(nestedOk, "nested generics program runs: " + nestedError);
                testutil::check(nestedOut == "21\nok\nnil\nnil\n",
                                "nested generics and optional nil output match host: " + nestedOut);
            } else {
                testutil::check(false, "nested generics bundle loads: " + error);
            }
        }

        const std::filesystem::path genericTypesPath =
            root / "tests" / "integration" / "generic_types.vyx";
        const std::filesystem::path genericTypesBundle = tempDir / "generic_types.vxx";
        const bool genericTypesBuilt =
            compileFile(stage2Module, genericTypesPath, genericTypesBundle, error);
        testutil::check(genericTypesBuilt,
                        "selfhost compiles generic struct and enum program: " + error);
        if (genericTypesBuilt) {
            vm::BytecodeModule genericTypesModule;
            if (vm::loadBundle(genericTypesBundle.generic_string(), genericTypesModule, error)) {
                bool genericTypesOk = true;
                std::string genericTypesError;
                const std::string genericTypesOut = captureRunModule(
                    genericTypesModule, {}, genericTypesOk, genericTypesError,
                    tempDir / "generic_types.log");
                testutil::check(genericTypesOk,
                                "generic struct and enum program runs: " + genericTypesError);
                testutil::check(
                    genericTypesOut == "42\n7\nhi\n3\nx\n42\nok\n1\n1\n1\n9\n1\n5\nnil\n7\n9\n",
                    "generic struct and enum output matches host: " + genericTypesOut);
            } else {
                testutil::check(false, "generic struct and enum bundle loads: " + error);
            }
        }

        const std::filesystem::path nilPrintPath =
            root / "tests" / "conformance" / "cases" / "nil_print.vyx";
        const std::filesystem::path nilPrintBundle = tempDir / "nil_print.vxx";
        const bool nilPrintBuilt = compileFile(stage2Module, nilPrintPath, nilPrintBundle, error);
        testutil::check(nilPrintBuilt, "selfhost compiles nil_print program: " + error);
        if (nilPrintBuilt) {
            vm::BytecodeModule nilPrintModule;
            if (vm::loadBundle(nilPrintBundle.generic_string(), nilPrintModule, error)) {
                bool nilPrintOk = true;
                std::string nilPrintError;
                const std::string nilPrintOut = captureRunModule(
                    nilPrintModule, {}, nilPrintOk, nilPrintError,
                    tempDir / "nil_print.log");
                testutil::check(nilPrintOk, "nil_print program runs: " + nilPrintError);
                testutil::check(nilPrintOut ==
                                    "nil\nnil\n5\nnil\n1.5\nnil\nhi\nnil\n7\nnil\nnil\n",
                                "nil_print and optional float output match host: " + nilPrintOut);
            } else {
                testutil::check(false, "nil_print bundle loads: " + error);
            }
        }

        struct StdlibCase {
            const char* name;
            const char* relPath;
            const char* expected;
        };
        const StdlibCase stdlibCases[] = {
            {"collections_stdlib", "tests/integration/collections.vyx", "collections ok\n"},
            {"stdlib_integration", "tests/integration/stdlib.vyx", "stdlib ok\n"},
            {"string_stdlib", "tests/integration/string_stdlib.vyx", "string stdlib ok\n"},
            {"stdlib_depth", "tests/stdlib_depth_test.vyx", "stdlib depth ok\n"},
            {"stdlib_demo", "examples/stdlib_demo.vyx",
             "max(10, 20):\n20\nabs(-7):\n7\nsign(-3):\n-1\n"},
        };
        for (const StdlibCase& stdlibCase : stdlibCases) {
            const std::filesystem::path input = root / stdlibCase.relPath;
            const std::filesystem::path output = tempDir / (std::string(stdlibCase.name) + ".vxx");
            const std::string label = std::string("selfhost compiles stdlib program ") + stdlibCase.name;
            const bool built = compileFile(stage2Module, input, output, error);
            testutil::check(built, label + ": " + error);
            if (!built) continue;
            vm::BytecodeModule module;
            if (!vm::loadBundle(output.generic_string(), module, error)) {
                testutil::check(false, label + " loads: " + error);
                continue;
            }
            bool ok = true;
            std::string runError;
            const std::string out = captureRunModule(
                module, {}, ok, runError, tempDir / (std::string(stdlibCase.name) + ".log"));
            testutil::check(ok, label + " runs: " + runError);
            testutil::check(out == stdlibCase.expected,
                            label + " output matches host: " + out);
        }

        const std::filesystem::path higherOrderSource = tempDir / "higher_order.vyx";
        writeText(higherOrderSource,
                  "fn dbl(x) { return x * 2; }\n"
                  "fn isBig(x) { return x > 2; }\n"
                  "fn add(a, b) { return a + b; }\n"
                  "let a = [1, 2, 3];\n"
                  "let m = map(a, dbl);\n"
                  "print(m[0]);\n"
                  "print(m[2]);\n"
                  "let f = filter(a, isBig);\n"
                  "print(len(f));\n"
                  "print(f[0]);\n"
                  "print(reduce(a, add, 0));\n"
                  "print(every(a, isBig));\n"
                  "print(some(a, isBig));\n");
        const std::filesystem::path higherOrderBundle = tempDir / "higher_order.vxx";
        const bool higherOrderBuilt =
            compileFile(stage2Module, higherOrderSource, higherOrderBundle, error);
        testutil::check(higherOrderBuilt, "selfhost compiles higher-order builtins: " + error);
        if (higherOrderBuilt) {
            vm::BytecodeModule higherOrderModule;
            if (vm::loadBundle(higherOrderBundle.generic_string(), higherOrderModule, error)) {
                bool higherOk = true;
                std::string higherError;
                const std::string higherOut = captureRunModule(
                    higherOrderModule, {}, higherOk, higherError,
                    tempDir / "higher_order.log");
                testutil::check(higherOk, "higher-order builtins program runs: " + higherError);
                testutil::check(higherOut == "2\n6\n1\n3\n6\n0\n1\n",
                                "higher-order builtins output matches host: " + higherOut);
            } else {
                testutil::check(false, "higher-order builtins bundle loads: " + error);
            }
        }

        const std::filesystem::path badSyntax = tempDir / "bad_syntax.vyx";
        writeText(badSyntax, "let a = 1;\nlet x = ;\n");
        const std::filesystem::path badLog = tempDir / "bad_syntax.log";
        bool badOk = true;
        const std::string badOut = captureRunModule(
            stage2Module, {badSyntax.generic_string(), (tempDir / "bad_syntax.vxx").generic_string()},
            badOk, error, badLog);
        testutil::check(!badOk, "syntax error stops compilation");
        testutil::check(badOut.find("bad_syntax.vyx:2:9: unexpected token ';'") != std::string::npos,
                        "syntax error reports file, line and column: " + badOut);
        testutil::check(badOut.find("2 | let x = ;") != std::string::npos,
                        "syntax error shows source line: " + badOut);
        testutil::check(badOut.find("|         ^") != std::string::npos,
                        "syntax error draws caret at column: " + badOut);

        const std::filesystem::path badLex = tempDir / "bad_lex.vyx";
        writeText(badLex, "let a = 1;\n  @\n");
        bool lexOk = true;
        const std::string lexOut = captureRunModule(
            stage2Module, {badLex.generic_string(), (tempDir / "bad_lex.vxx").generic_string()},
            lexOk, error, tempDir / "bad_lex.log");
        testutil::check(!lexOk, "lex error stops compilation");
        testutil::check(lexOut.find("bad_lex.vyx:2:3: unexpected character '@'") != std::string::npos,
                        "lex error reports file, line and column: " + lexOut);

        const std::filesystem::path badModule = tempDir / "bad_module.vyx";
        writeText(badModule, "fn helper() {\n    let z = missingVar + 1;\n    return z;\n}\n");
        const std::filesystem::path badImport = tempDir / "bad_import.vyx";
        writeText(badImport, "import \"bad_module.vyx\";\nlet y = 2;\n");
        bool importOk = true;
        const std::string importOut = captureRunModule(
            stage2Module,
            {badImport.generic_string(), (tempDir / "bad_import.vxx").generic_string()}, importOk,
            error, tempDir / "bad_import.log");
        testutil::check(!importOk, "error in imported module stops compilation");
        testutil::check(importOut.find("bad_module.vyx:2:13: undefined variable 'missingVar'") !=
                            std::string::npos,
                        "imported module error reports its file, line and column: " + importOut);

        const std::filesystem::path missingImport = tempDir / "missing_import.vyx";
        writeText(missingImport, "let a = 1;\n\n  import \"no_such.vyx\";\n");
        bool missingOk = true;
        const std::string missingOut = captureRunModule(
            stage2Module,
            {missingImport.generic_string(), (tempDir / "missing_import.vxx").generic_string()},
            missingOk, error, tempDir / "missing_import.log");
        testutil::check(!missingOk, "missing import stops compilation");
        testutil::check(missingOut.find("missing_import.vyx:3:3: cannot read module 'no_such.vyx'") !=
                            std::string::npos,
                        "missing import reports file, line and column: " + missingOut);

        auto expectCompileError = [&](const std::string& name, const std::string& text,
                                      const std::string& needle) {
            const std::filesystem::path sourcePath = tempDir / (name + ".vyx");
            writeText(sourcePath, text);
            bool ok = true;
            const std::string out = captureRunModule(
                stage2Module,
                {sourcePath.generic_string(), (tempDir / (name + ".vxx")).generic_string()}, ok,
                error, tempDir / (name + ".log"));
            testutil::check(!ok, name + " stops compilation");
            testutil::check(out.find(needle) != std::string::npos,
                            name + " reports expected message: " + out);
            return out;
        };

        expectCompileError("undef_fn", "let a = 1;\nlet b = nope(a);\n",
                           "undef_fn.vyx:2:9: undefined function 'nope'");
        expectCompileError("arity_few",
                           "fn add(a, b) {\n    return a + b;\n}\nlet x = add(1);\n",
                           "arity_few.vyx:4:9: function 'add' expects 2 argument(s), got 1");
        expectCompileError("arity_many",
                           "fn add(a, b) {\n    return a + b;\n}\nlet x = add(1, 2, 3);\n",
                           "arity_many.vyx:4:9: function 'add' expects 2 argument(s), got 3");
        expectCompileError("dup_let", "let x = 1;\nlet x = 2;\n",
                           "dup_let.vyx:2:5: variable 'x' already declared in this scope");
        expectCompileError("dup_let_block",
                           "fn f() {\n    let y = 1;\n    let y = 2;\n    return y;\n}\nlet r = f();\n",
                           "dup_let_block.vyx:3:9: variable 'y' already declared in this scope");
        expectCompileError("closure_undef_var",
                           "let f = fn () {\n    return missing;\n};\n",
                           "closure_undef_var.vyx:2:12: undefined variable 'missing'");
        expectCompileError("try_missing_catch",
                           "try {\n    print(1);\n}\n",
                           "try_missing_catch.vyx:4:1: expected 'catch' after try block");
        expectCompileError("stray_catch", "catch {\n}\n",
                           "stray_catch.vyx:1:1: unsupported statement 'catch'");
        expectCompileError("generic_type_mismatch",
                           "fn same<T>(a: T, b: T): T { return a; }\n"
                           "let x = same(1, \"two\");\n",
                           "generic_type_mismatch.vyx:2:17: argument 2 to 'same' cannot be string as int");
        expectCompileError("generic_return_mismatch",
                           "fn id<T>(x: T): T { return x; }\n"
                           "let s: int = id(\"hi\");\n",
                           "generic_return_mismatch.vyx:2:1: cannot assign string to variable 's' of type int");
        expectCompileError("generic_body_error",
                           "fn bad<T>(x: T): T { return \"oops\"; }\n"
                           "let x = bad(1);\n",
                           "generic_body_error.vyx:1:22: cannot return string as int");
        expectCompileError("generic_arity",
                           "fn id<T>(x: T): T { return x; }\n"
                           "let x = id(1, 2);\n",
                           "generic_arity.vyx:2:9: function 'id' expects 1 arguments, got 2");
        expectCompileError("optional_narrow",
                           "let x: int? = nil;\nlet y: int = x;\n",
                           "optional_narrow.vyx:2:1: cannot assign int? to variable 'y' of type int");
        expectCompileError("optional_unknown", "let x: Missing? = nil;\n",
                           "optional_unknown.vyx:1:8: unknown type 'Missing?'");
        expectCompileError("nil_assign", "let x: int = nil;\n",
                           "nil_assign.vyx:1:1: cannot assign nil to variable 'x' of type int");
        expectCompileError("missing_type", "let x: ? = nil;\n",
                           "missing_type.vyx:1:8: expected a type name");

        const std::filesystem::path shadowSource = tempDir / "shadow_ok.vyx";
        writeText(shadowSource,
                  "let x = 1;\n"
                  "{\n"
                  "  let x = 2;\n"
                  "  print(x);\n"
                  "}\n"
                  "for x in [3] { print(x); }\n"
                  "fn f(x) {\n"
                  "  let x = 5;\n"
                  "  return x;\n"
                  "}\n"
                  "print(x);\n"
                  "print(f(0));\n"
                  "fn later(a, b) { return a + b; }\n"
                  "print(later(2, 3));\n");
        const std::filesystem::path shadowBundle = tempDir / "shadow_ok.vxx";
        const bool shadowBuilt = compileFile(stage2Module, shadowSource, shadowBundle, error);
        testutil::check(shadowBuilt, "scope shadowing and forward calls compile: " + error);
        if (shadowBuilt) {
            vm::BytecodeModule shadowModule;
            if (vm::loadBundle(shadowBundle.generic_string(), shadowModule, error)) {
                testutil::check(runModule(shadowModule, {}, error),
                                "scope shadowing program runs: " + error);
            } else {
                testutil::check(false, "scope shadowing bundle loads: " + error);
            }
        }

        const std::filesystem::path shapeSource = tempDir / "struct_enum.vyx";
        writeText(shapeSource,
                  "struct Vec { x: i32, y: i32 };\n"
                  "struct Line { a: Vec, b: Vec };\n"
                  "enum Dir { Up, Down, Left, Right };\n"
                  "fn make(x: i32, y: i32): Vec {\n"
                  "    let v: Vec;\n"
                  "    v.x = x;\n"
                  "    v.y = y;\n"
                  "    return v;\n"
                  "}\n"
                  "let v: Vec = make(3, 4);\n"
                  "if (v.x != 3 || v.y != 4) { exit(1); }\n"
                  "let w: Vec = make(5, 6);\n"
                  "let l: Line;\n"
                  "l.a = v;\n"
                  "l.b = w;\n"
                  "l.a.y = 11;\n"
                  "if (l.a.y != 11 || v.y != 4) { exit(1); }\n"
                  "l.a.y += 2;\n"
                  "if (l.a.y != 13) { exit(1); }\n"
                  "let arr = [v, w];\n"
                  "arr[1].x = 20;\n"
                  "if (arr[1].x != 20 || w.x != 5) { exit(1); }\n"
                  "arr[0].y += 5;\n"
                  "if (arr[0].y != 9) { exit(1); }\n"
                  "let sum = 0;\n"
                  "for p in arr { sum += p.x + p.y; }\n"
                  "if (sum != 38) { exit(1); }\n"
                  "let d: Dir = Dir.Right;\n"
                  "if (d != Dir.Right) { exit(1); }\n"
                  "if (d == Dir.Up) { exit(1); }\n"
                  "let e = d.Left;\n"
                  "if (e != Dir.Left) { exit(1); }\n"
                  "print(\"adv ok\");\n");
        const std::filesystem::path shapeBundle = tempDir / "struct_enum.vxx";
        const bool shapeBuilt = compileFile(stage2Module, shapeSource, shapeBundle, error);
        testutil::check(shapeBuilt, "struct and enum program compiles: " + error);
        if (shapeBuilt) {
            vm::BytecodeModule shapeModule;
            if (vm::loadBundle(shapeBundle.generic_string(), shapeModule, error)) {
                testutil::check(runModule(shapeModule, {}, error),
                                "struct and enum program runs: " + error);
            } else {
                testutil::check(false, "struct and enum bundle loads: " + error);
            }
        }

        expectCompileError("struct_bad_field",
                           "struct P { x: i32 };\nlet p: P;\np.z = 1;\n",
                           "struct_bad_field.vyx:3:3: struct 'P' has no field 'z'");
        expectCompileError("struct_bad_read",
                           "struct P { x: i32 };\nlet p: P;\nlet q = p.nope;\n",
                           "struct_bad_read.vyx:3:11: struct 'P' has no field 'nope'");
        expectCompileError("enum_bad_variant", "enum C { A, B };\nlet c: C = C.Z;\n",
                           "enum_bad_variant.vyx:2:14: enum 'C' has no variant 'Z'");
        expectCompileError("field_non_struct", "let x = 5;\nlet y = x.z;\n",
                           "field_non_struct.vyx:2:11: cannot access field of non-struct value");
        expectCompileError("dup_struct",
                           "struct P { x: i32 };\nstruct P { y: i32 };\n",
                           "dup_struct.vyx:2:1: duplicate struct 'P'");
        expectCompileError("dup_enum", "enum C { A };\nenum C { B };\n",
                           "dup_enum.vyx:2:1: duplicate enum 'C'");
        expectCompileError("generic_struct_arity",
                           "struct Box<T> { value: T };\nlet b: Box<int, string>;\n",
                           "generic_struct_arity.vyx:2:8: generic struct 'Box' expects 1 type argument(s), got 2");
        expectCompileError("generic_enum_arity",
                           "enum Maybe<T> { None, Some };\n"
                           "let m: Maybe<int, string> = Maybe.None;\n",
                           "generic_enum_arity.vyx:2:8: generic enum 'Maybe' expects 1 type argument(s), got 2");
        expectCompileError("generic_struct_missing_args",
                           "struct Box<T> { value: T };\nlet b: Box;\n",
                           "generic_struct_missing_args.vyx:2:8: generic struct 'Box' expects 1 type argument(s)");
        expectCompileError("generic_enum_missing_args",
                           "enum Maybe<T> { None, Some };\nlet m: Maybe;\n",
                           "generic_enum_missing_args.vyx:2:8: generic enum 'Maybe' expects 1 type argument(s)");
        expectCompileError("generic_arg_unknown",
                           "struct Box<T> { value: T };\nlet b: Box<Missing>;\n",
                           "generic_arg_unknown.vyx:2:8: unknown type 'Missing'");

        const std::string constAssignOut = expectCompileError(
            "const_assign_error", "let a = 1;\nconst x = 1;\nx = 2;\n",
            "const_assign_error.vyx:3:1: cannot assign to const variable 'x'");
        testutil::check(constAssignOut.find("3 | x = 2;") != std::string::npos,
                        "const assignment error shows source line: " + constAssignOut);
        testutil::check(constAssignOut.find("| ^") != std::string::npos,
                        "const assignment error draws caret at column: " + constAssignOut);
        expectCompileError("const_compound_error", "const x = 1;\nx += 2;\n",
                           "const_compound_error.vyx:2:1: cannot assign to const variable 'x'");
        expectCompileError(
            "const_closure_error",
            "fn f() {\n    const y = 1;\n    y = 2;\n}\nlet r = f();\n",
            "const_closure_error.vyx:3:5: cannot assign to const variable 'y'");
        expectCompileError("const_upvalue_error",
                           "const x = 1;\nlet f = fn () {\n    x = 2;\n};\nf();\n",
                           "const_upvalue_error.vyx:3:5: cannot assign to const variable 'x'");
        expectCompileError(
            "const_nested_upvalue_error",
            "const x = 1;\nlet f = fn () {\n    let g = fn () {\n        x = 2;\n    };\n"
            "    return g;\n};\nlet h = f();\nh();\n",
            "const_nested_upvalue_error.vyx:4:9: cannot assign to const variable 'x'");

        const std::string dupFnOut = expectCompileError(
            "dup_function", "fn dup() { return 1; }\nfn dup() { return 2; }\n",
            "dup_function.vyx:2:4: duplicate function 'dup'");
        testutil::check(dupFnOut.find("2 | fn dup() { return 2; }") != std::string::npos,
                        "duplicate function error shows source line: " + dupFnOut);
        testutil::check(dupFnOut.find("|    ^") != std::string::npos,
                        "duplicate function error draws caret at name: " + dupFnOut);

        const std::filesystem::path dupModuleA = tempDir / "dup_module_a.vyx";
        const std::filesystem::path dupModuleB = tempDir / "dup_module_b.vyx";
        const std::filesystem::path dupModuleMain = tempDir / "dup_module_main.vyx";
        writeText(dupModuleA, "fn clash() { return 1; }\n");
        writeText(dupModuleB, "fn clash() { return 2; }\n");
        writeText(dupModuleMain,
                  "import \"dup_module_a.vyx\";\n"
                  "import \"dup_module_b.vyx\";\n"
                  "print(clash());\n");
        bool dupModuleOk = true;
        const std::string dupModuleOut = captureRunModule(
            stage2Module,
            {dupModuleMain.generic_string(), (tempDir / "dup_module_main.vxx").generic_string()},
            dupModuleOk, error, tempDir / "dup_module_main.log");
        testutil::check(!dupModuleOk, "duplicate function across modules stops compilation");
        testutil::check(
            dupModuleOut.find("dup_module_b.vyx:1:4: duplicate function 'clash'") !=
                std::string::npos,
            "duplicate function across modules reports imported file and name: " + dupModuleOut);

        const std::filesystem::path cycleA = tempDir / "cycle_a.vyx";
        const std::filesystem::path cycleB = tempDir / "cycle_b.vyx";
        writeText(cycleA, "import \"cycle_b.vyx\";\nprint(1);\n");
        writeText(cycleB, "import \"cycle_a.vyx\";\n");
        bool cycleOk = true;
        const std::string cycleOut = captureRunModule(
            stage2Module,
            {cycleA.generic_string(), (tempDir / "cycle_a.vxx").generic_string()}, cycleOk,
            error, tempDir / "cycle_a.log");
        testutil::check(!cycleOk, "circular import stops compilation");
        testutil::check(
            cycleOut.find("cycle_b.vyx:1:1: circular import detected:") != std::string::npos,
            "circular import reports cycle location: " + cycleOut);
        const std::string cycleText = cycleA.generic_string() + " -> " +
                                      cycleB.generic_string() + " -> " +
                                      cycleA.generic_string();
        testutil::check(cycleOut.find(cycleText) != std::string::npos,
                        "circular import reports the import cycle: " + cycleOut);
        testutil::check(cycleOut.find("1 | import \"cycle_a.vyx\";") != std::string::npos,
                        "circular import error shows source line: " + cycleOut);
        testutil::check(cycleOut.find("| ^") != std::string::npos,
                        "circular import error draws caret at import: " + cycleOut);

        const std::filesystem::path diamondD = tempDir / "diamond_d.vyx";
        const std::filesystem::path diamondB = tempDir / "diamond_b.vyx";
        const std::filesystem::path diamondC = tempDir / "diamond_c.vyx";
        const std::filesystem::path diamondMain = tempDir / "diamond_main.vyx";
        writeText(diamondD, "fn deep() { return 7; }\n");
        writeText(diamondB,
                  "import \"diamond_d.vyx\";\nfn b() { return deep(); }\n");
        writeText(diamondC,
                  "import \"diamond_d.vyx\";\nfn c() { return deep() + 1; }\n");
        writeText(diamondMain,
                  "import \"diamond_b.vyx\";\n"
                  "import \"diamond_c.vyx\";\n"
                  "print(b() + c());\n");
        const std::filesystem::path diamondBundle = tempDir / "diamond_main.vxx";
        const bool diamondBuilt = compileFile(stage2Module, diamondMain, diamondBundle, error);
        testutil::check(diamondBuilt, "diamond imports compile without a false cycle: " + error);
        if (diamondBuilt) {
            vm::BytecodeModule diamondModule;
            if (vm::loadBundle(diamondBundle.generic_string(), diamondModule, error)) {
                bool diamondOk = true;
                std::string diamondError;
                const std::string diamondOut = captureRunModule(
                    diamondModule, {}, diamondOk, diamondError, tempDir / "diamond_main.log");
                testutil::check(diamondOk, "diamond imports program runs: " + diamondError);
                testutil::check(diamondOut == "15\n",
                                "diamond imports share one module and run once: " + diamondOut);
            } else {
                testutil::check(false, "diamond imports bundle loads: " + error);
            }
        }

        const std::filesystem::path pathsDir = tempDir / "norm_paths";
        std::filesystem::create_directories(pathsDir / "lib", ec);
        const std::filesystem::path pathsCommon = pathsDir / "common.vyx";
        const std::filesystem::path pathsLibA = pathsDir / "lib" / "a.vyx";
        const std::filesystem::path pathsLibB = pathsDir / "lib" / "b.vyx";
        const std::filesystem::path pathsMain = pathsDir / "main.vyx";
        writeText(pathsCommon, "fn common() { return 20; }\n");
        writeText(pathsLibA,
                  "import \"../common.vyx\";\nfn a() { return common(); }\n");
        writeText(pathsLibB,
                  "import \"../common.vyx\";\nfn b() { return common() + 1; }\n");
        writeText(pathsMain,
                  "import \"./lib/a.vyx\";\n"
                  "import \"./lib/../lib/a.vyx\";\n"
                  "import \"./lib/b.vyx\";\n"
                  "print(a() + b());\n");
        const std::filesystem::path pathsRootWithDotDot = pathsDir / "lib" / ".." / "main.vyx";
        const std::filesystem::path pathsBundle = tempDir / "norm_paths_main.vxx";
        const bool pathsBuilt = compileFile(stage2Module, pathsRootWithDotDot, pathsBundle, error);
        testutil::check(pathsBuilt,
                        "relative imports with . and .. paths compile: " + error);
        if (pathsBuilt) {
            vm::BytecodeModule pathsModule;
            if (vm::loadBundle(pathsBundle.generic_string(), pathsModule, error)) {
                bool pathsOk = true;
                std::string pathsError;
                const std::string pathsOut = captureRunModule(
                    pathsModule, {}, pathsOk, pathsError, tempDir / "norm_paths_main.log");
                testutil::check(pathsOk, "normalized import paths program runs: " + pathsError);
                testutil::check(pathsOut == "41\n",
                                "normalized import path spellings load each module once: " +
                                    pathsOut);
            } else {
                testutil::check(false, "normalized import paths bundle loads: " + error);
            }
        }

        const std::filesystem::path normCycleA = tempDir / "cycle_norm_a.vyx";
        const std::filesystem::path normCycleB = tempDir / "cycle_norm_b.vyx";
        writeText(normCycleA, "import \"./cycle_norm_b.vyx\";\nprint(1);\n");
        writeText(normCycleB, "import \"./sub/../cycle_norm_a.vyx\";\n");
        const std::filesystem::path normCycleRoot = tempDir / "." / "cycle_norm_a.vyx";
        bool normCycleOk = true;
        const std::string normCycleOut = captureRunModule(
            stage2Module,
            {normCycleRoot.generic_string(), (tempDir / "cycle_norm_a.vxx").generic_string()},
            normCycleOk, error, tempDir / "cycle_norm_a.log");
        testutil::check(!normCycleOk,
                        "circular import with different path spellings stops compilation");
        testutil::check(
            normCycleOut.find("cycle_norm_b.vyx:1:1: circular import detected:") !=
                std::string::npos,
            "normalized circular import reports cycle location: " + normCycleOut);
        const std::string normCycleText = normCycleA.generic_string() + " -> " +
                                          normCycleB.generic_string() + " -> " +
                                          normCycleA.generic_string();
        testutil::check(normCycleOut.find(normCycleText) != std::string::npos,
                        "normalized circular import reports normalized cycle: " + normCycleOut);
        testutil::check(
            normCycleOut.find("1 | import \"./sub/../cycle_norm_a.vyx\";") != std::string::npos,
            "normalized circular import error shows source line: " + normCycleOut);
        testutil::check(normCycleOut.find("| ^") != std::string::npos,
                        "normalized circular import error draws caret: " + normCycleOut);

        const std::filesystem::path selfCycle = tempDir / "self_cycle_norm.vyx";
        writeText(selfCycle, "import \"././self_cycle_norm.vyx\";\nprint(1);\n");
        bool selfCycleOk = true;
        const std::string selfCycleOut = captureRunModule(
            stage2Module,
            {selfCycle.generic_string(), (tempDir / "self_cycle_norm.vxx").generic_string()},
            selfCycleOk, error, tempDir / "self_cycle_norm.log");
        testutil::check(!selfCycleOk, "self import with dot path stops compilation");
        testutil::check(
            selfCycleOut.find("self_cycle_norm.vyx:1:1: circular import detected:") !=
                std::string::npos,
            "self import reports cycle location: " + selfCycleOut);
        const std::string selfCycleText = selfCycle.generic_string() + " -> " +
                                          selfCycle.generic_string();
        testutil::check(selfCycleOut.find(selfCycleText) != std::string::npos,
                        "self import reports normalized cycle: " + selfCycleOut);

        const std::filesystem::path constShadowSource = tempDir / "const_shadow_ok.vyx";
        writeText(constShadowSource,
                  "const x = 1;\n{\n  let x = 2;\n  x = 3;\n  print(x);\n}\nprint(x);\n");
        const std::filesystem::path constShadowBundle = tempDir / "const_shadow_ok.vxx";
        const bool constShadowBuilt =
            compileFile(stage2Module, constShadowSource, constShadowBundle, error);
        testutil::check(constShadowBuilt, "shadowed const scope compiles: " + error);
        if (constShadowBuilt) {
            vm::BytecodeModule constShadowModule;
            if (vm::loadBundle(constShadowBundle.generic_string(), constShadowModule, error)) {
                bool constShadowOk = true;
                std::string constShadowError;
                const std::string constShadowOut = captureRunModule(
                    constShadowModule, {}, constShadowOk, constShadowError,
                    tempDir / "const_shadow_ok.log");
                testutil::check(constShadowOk, "shadowed const scope runs: " + constShadowError);
                testutil::check(constShadowOut == "3\n1\n",
                                "shadowed const scope keeps outer const value: " + constShadowOut);
            } else {
                testutil::check(false, "shadowed const scope bundle loads: " + error);
            }
        }

        const std::filesystem::path binarySource = tempDir / "binary_write.vyx";
        const std::filesystem::path binaryOutput = tempDir / "binary_write.dat";
        {
            std::ofstream out(binarySource);
            out << sourceForBinaryWrite(binaryOutput);
        }
        const std::filesystem::path binaryBundle = tempDir / "binary_write.vxx";
        const bool binaryBuilt = compileFile(stage2Module, binarySource, binaryBundle, error);
        testutil::check(binaryBuilt, "selfhost compiles binary write program: " + error);
        if (binaryBuilt) {
            vm::BytecodeModule module;
            if (vm::loadBundle(binaryBundle.generic_string(), module, error)) {
                testutil::check(runModule(module, {}, error),
                                "binary write program runs: " + error);
                const std::string data = readBytes(binaryOutput);
                const std::string expected("\x41\x00\x42", 3);
                testutil::check(data == expected,
                                "binary write keeps NUL byte and full length");
            } else {
                testutil::check(false, "binary write bundle loads: " + error);
            }
        }
    }

    std::filesystem::remove_all(tempDir, ec);
}
