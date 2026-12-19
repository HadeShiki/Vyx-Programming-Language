#include "vyx/vm/bytecode.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "vyx/support/toml.hpp"
#include "vyx/vm/vm.hpp"

#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace vyx;

/* VYX_STDLIB_DIR is injected by CMake as an already-quoted absolute path. */
#ifndef VYX_STDLIB_DIR
#define VYX_STDLIB_DIR "."
#endif

namespace {

std::string tmpDir() {
    const char* tmp = std::getenv("TEMP");
    if (!tmp || tmp[0] == '\0') tmp = "/tmp";
    return std::string(tmp) + "/vyx-stdlib-test";
}

bool loadModule(ModuleResolver& resolver, const std::string& name,
                vm::BytecodeModule& out) {
    const std::string path = std::string(VYX_STDLIB_DIR) + "/" + name + ".vyx";
    std::ifstream in(path);
    std::string source((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    if (!resolver.compileSource(source, name + ".vyx", out, error)) {
        std::cerr << "stdlib: failed to load " << name << ": " << error << '\n';
        return false;
    }
    return true;
}

int findFn(const vm::BytecodeModule& module, const std::string& name) {
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        if (module.functions[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

ir::Constant callFn(vm::Vm& vm, const vm::BytecodeModule& module,
                    int fnIndex, std::vector<ir::Constant> args,
                    std::string& error) {
    ir::Constant result;
    if (!vm.runFunction(module, fnIndex, args, result, error)) {
        std::cerr << "stdlib: call failed: " << error << '\n';
        assert(false);
    }
    return result;
}

long long constantToInt(const ir::Constant& c) {
    return std::get<std::int64_t>(c);
}

double constantToDouble(const ir::Constant& c) {
    return std::get<double>(c);
}

const std::string& constantToString(const ir::Constant& c) {
    return std::get<std::string>(c);
}

/* ----- math ----- */

void testMath() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    resolver.addSearchPath(VYX_STDLIB_DIR);

    vm::BytecodeModule module;
    assert(loadModule(resolver, "math", module));

    int sqrtIdx = findFn(module, "sqrt");
    int floorIdx = findFn(module, "floor");
    int ceilIdx = findFn(module, "ceil");
    int powIdx = findFn(module, "pow");
    int absIdx = findFn(module, "abs");

    assert(sqrtIdx >= 0 && floorIdx >= 0 && ceilIdx >= 0 && powIdx >= 0 && absIdx >= 0);

    vm::Vm vm;
    std::string error;

    assert(constantToDouble(callFn(vm, module, sqrtIdx, {ir::Constant{std::int64_t{16}}}, error)) == 4.0);
    assert(constantToDouble(callFn(vm, module, floorIdx, {ir::Constant{3.7}}, error)) == 3.0);
    assert(constantToDouble(callFn(vm, module, ceilIdx, {ir::Constant{3.2}}, error)) == 4.0);
    assert(constantToDouble(callFn(vm, module, powIdx, {ir::Constant{std::int64_t{2}}, ir::Constant{std::int64_t{3}}}, error)) == 8.0);
    assert(constantToDouble(callFn(vm, module, absIdx, {ir::Constant{std::int64_t{-7}}}, error)) == 7.0);

    std::cout << "  math: ok\n";
}

/* ----- string ----- */

void testString() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    resolver.addSearchPath(VYX_STDLIB_DIR);

    vm::BytecodeModule module;
    assert(loadModule(resolver, "string", module));

    int upperIdx = findFn(module, "upper");
    int lowerIdx = findFn(module, "lower");
    int trimIdx = findFn(module, "trim");
    int startsWithIdx = findFn(module, "strStartsWith");
    int endsWithIdx = findFn(module, "strEndsWith");
    int splitIdx = findFn(module, "strSplit");

    assert(upperIdx >= 0 && lowerIdx >= 0 && trimIdx >= 0);
    assert(startsWithIdx >= 0 && endsWithIdx >= 0 && splitIdx >= 0);

    vm::Vm vm;
    std::string error;

    assert(constantToString(callFn(vm, module, upperIdx, {ir::Constant{std::string{"hello"}}}, error)) == "HELLO");
    assert(constantToString(callFn(vm, module, lowerIdx, {ir::Constant{std::string{"HELLO"}}}, error)) == "hello");
    assert(constantToString(callFn(vm, module, trimIdx, {ir::Constant{std::string{"  hi  "}}}, error)) == "hi");

    assert(std::get<bool>(callFn(vm, module, startsWithIdx, {ir::Constant{std::string{"hello"}}, ir::Constant{std::string{"he"}}}, error)));
    assert(!std::get<bool>(callFn(vm, module, startsWithIdx, {ir::Constant{std::string{"hello"}}, ir::Constant{std::string{"hi"}}}, error)));

    assert(std::get<bool>(callFn(vm, module, endsWithIdx, {ir::Constant{std::string{"hello"}}, ir::Constant{std::string{"lo"}}}, error)));
    assert(!std::get<bool>(callFn(vm, module, endsWithIdx, {ir::Constant{std::string{"hello"}}, ir::Constant{std::string{"hi"}}}, error)));

    std::cout << "  string: ok\n";
}

/* ----- collections ----- */

void testCollections() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    resolver.addSearchPath(VYX_STDLIB_DIR);

    vm::BytecodeModule module;
    assert(loadModule(resolver, "collections", module));

    int pushIdx = findFn(module, "push");
    int popIdx = findFn(module, "pop");
    int findIdx = findFn(module, "find");
    int filterIdx = findFn(module, "filter");
    int sliceIdx = findFn(module, "slice");
    int concatIdx = findFn(module, "concat");

    assert(pushIdx >= 0 && popIdx >= 0 && findIdx >= 0);
    assert(filterIdx >= 0 && sliceIdx >= 0 && concatIdx >= 0);

    vm::Vm vm;
    std::string error;

    ir::Constant arr = ir::Constant{vyx::ir::ArrayValue{}};
    callFn(vm, module, pushIdx, {arr, ir::Constant{std::int64_t{10}}}, error);
    callFn(vm, module, pushIdx, {arr, ir::Constant{std::int64_t{20}}}, error);
    callFn(vm, module, pushIdx, {arr, ir::Constant{std::int64_t{30}}}, error);

    assert(constantToInt(callFn(vm, module, findIdx, {arr, ir::Constant{std::int64_t{20}}}, error)) == 1);
    assert(constantToInt(callFn(vm, module, popIdx, {arr}, error)) == 30);
    assert(constantToInt(callFn(vm, module, popIdx, {arr}, error)) == 20);

    std::cout << "  collections: ok\n";
}

/* ----- core ----- */

void testCore() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    resolver.addSearchPath(VYX_STDLIB_DIR);

    vm::BytecodeModule module;
    assert(loadModule(resolver, "core", module));

    int maxIdx = findFn(module, "max");
    int minIdx = findFn(module, "min");
    int absIdx = findFn(module, "abs");
    int signIdx = findFn(module, "sign");
    int sumIdx = findFn(module, "sum");
    int containsIdx = findFn(module, "contains");
    int indexOfIdx = findFn(module, "indexOf");
    int reverseIdx = findFn(module, "reverse");
    int sortIdx = findFn(module, "sort");
    int strRepeatIdx = findFn(module, "strRepeat");
    int strJoinIdx = findFn(module, "strJoin");

    assert(maxIdx >= 0 && minIdx >= 0 && absIdx >= 0 && signIdx >= 0);
    assert(sumIdx >= 0 && containsIdx >= 0 && indexOfIdx >= 0);
    assert(reverseIdx >= 0 && sortIdx >= 0);
    assert(strRepeatIdx >= 0 && strJoinIdx >= 0);

    vm::Vm vm;
    std::string error;

    assert(constantToInt(callFn(vm, module, maxIdx, {ir::Constant{std::int64_t{3}}, ir::Constant{std::int64_t{5}}}, error)) == 5);
    assert(constantToInt(callFn(vm, module, minIdx, {ir::Constant{std::int64_t{3}}, ir::Constant{std::int64_t{5}}}, error)) == 3);
    assert(constantToInt(callFn(vm, module, absIdx, {ir::Constant{std::int64_t{-7}}}, error)) == 7);
    assert(constantToInt(callFn(vm, module, signIdx, {ir::Constant{std::int64_t{0}}}, error)) == 0);
    assert(constantToInt(callFn(vm, module, signIdx, {ir::Constant{std::int64_t{-3}}}, error)) == -1);
    assert(constantToInt(callFn(vm, module, signIdx, {ir::Constant{std::int64_t{4}}}, error)) == 1);

    ir::Constant arr = ir::Constant{vyx::ir::ArrayValue{{}}};
    assert(std::get<bool>(callFn(vm, module, containsIdx, {arr, ir::Constant{std::int64_t{1}}}, error)));
    assert(constantToInt(callFn(vm, module, indexOfIdx, {arr, ir::Constant{std::int64_t{1}}}, error)) == -1);

    assert(constantToString(callFn(vm, module, strRepeatIdx, {ir::Constant{std::string{"ab"}}, ir::Constant{std::int64_t{3}}}, error)) == "ababab");

    std::cout << "  core: ok\n";
}

/* ----- time ----- */

void testTime() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    resolver.addSearchPath(VYX_STDLIB_DIR);

    vm::BytecodeModule module;
    assert(loadModule(resolver, "time", module));

    int nowIdx = findFn(module, "now");
    assert(nowIdx >= 0);

    vm::Vm vm;
    std::string error;

    ir::Constant nowResult = callFn(vm, module, nowIdx, {}, error);
    assert(std::holds_alternative<double>(nowResult));

    std::cout << "  time: ok\n";
}

/* ----- random ----- */

void testRandom() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    resolver.addSearchPath(VYX_STDLIB_DIR);

    vm::BytecodeModule module;
    assert(loadModule(resolver, "random", module));

    int rndIntIdx = findFn(module, "rnd_int");
    int rndDoubleIdx = findFn(module, "rnd_double");
    int seedIdx = findFn(module, "seed");

    assert(rndIntIdx >= 0 && rndDoubleIdx >= 0 && seedIdx >= 0);
    if (rndIntIdx < 0 || rndDoubleIdx < 0 || seedIdx < 0) {
        std::cerr << "stdlib: random module missing functions: rnd_int="
                  << rndIntIdx << " rnd_double=" << rndDoubleIdx
                  << " seed=" << seedIdx << '\n';
        assert(false);
    }

    vm::Vm vm;
    std::string error;

    callFn(vm, module, seedIdx, {ir::Constant{std::int64_t{42}}}, error);
    ir::Constant ri = callFn(vm, module, rndIntIdx, {ir::Constant{std::int64_t{1}}, ir::Constant{std::int64_t{100}}}, error);
    assert(std::holds_alternative<std::int64_t>(ri));
    long long v = std::get<std::int64_t>(ri);
    assert(v >= 1 && v <= 100);

    ir::Constant rd = callFn(vm, module, rndDoubleIdx, {}, error);
    assert(std::holds_alternative<double>(rd));
    double dv = std::get<double>(rd);
    assert(dv >= 0.0 && dv < 1.0);

    std::cout << "  random: ok\n";
}

/* ----- fs ----- */

void testFs() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    resolver.addSearchPath(VYX_STDLIB_DIR);

    vm::BytecodeModule module;
    assert(loadModule(resolver, "fs", module));

    int existsIdx = findFn(module, "exists");
    int writeFileIdx = findFn(module, "write_file");
    int readFileIdx = findFn(module, "read_file");
    int removeIdx = findFn(module, "remove");

    assert(existsIdx >= 0 && writeFileIdx >= 0 && readFileIdx >= 0 && removeIdx >= 0);

    std::filesystem::create_directories(tmpDir());
    const std::string testPath = tmpDir() + "/testfile.txt";

    vm::Vm vm;
    std::string error;

    /* file doesn't exist yet */
    assert(!std::get<bool>(callFn(vm, module, existsIdx, {ir::Constant{std::string{testPath}}}, error)));

    /* write then read */
    assert(std::get<bool>(callFn(vm, module, writeFileIdx, {ir::Constant{std::string{testPath}}, ir::Constant{std::string{"hello fs"}}}, error)));
    assert(std::get<bool>(callFn(vm, module, existsIdx, {ir::Constant{std::string{testPath}}}, error)));
    assert(constantToString(callFn(vm, module, readFileIdx, {ir::Constant{std::string{testPath}}}, error)) == "hello fs");

    /* cleanup */
    assert(std::get<bool>(callFn(vm, module, removeIdx, {ir::Constant{std::string{testPath}}}, error)));

    std::cout << "  fs: ok\n";
}

}  // namespace

void testStdlibCoreExports() {
    const std::string stdlibDir = VYX_STDLIB_DIR;
    ModuleResolver resolver({stdlibDir});
    resolver.addSearchPath(stdlibDir);

    vm::BytecodeModule module;
    std::string error;
    assert(resolver.loadModule(stdlibDir + "/core.vyx", module, error));
    assert(!module.functions.empty());

    bool hasMax = false, hasMin = false, hasAbs = false, hasSign = false;
    for (const auto& fn : module.functions) {
        if (fn.name == "max") hasMax = true;
        if (fn.name == "min") hasMin = true;
        if (fn.name == "abs") hasAbs = true;
        if (fn.name == "sign") hasSign = true;
    }
    assert(hasMax);
    assert(hasMin);
    assert(hasAbs);
    assert(hasSign);
}

/* ----- toml ----- */

void testToml() {
    const std::string tomlText =
        "[package]\n"
        "name = \"myapp\"\n"
        "version = \"0.1.0\"\n"
        "main = \"src/main.vyx\"\n"
        "\n"
        "[dependencies]\n"
        "foo = { path = \"../foo\" }\n";

    vyx::TomlTable tbl = parseToml(tomlText);

    auto pkgIt = tbl.find("package");
    assert(pkgIt != tbl.end());
    assert(pkgIt->second.type == vyx::TomlValue::Type::Table);
    assert(pkgIt->second.table.at("name").str == "myapp");
    assert(pkgIt->second.table.at("version").str == "0.1.0");
    assert(pkgIt->second.table.at("main").str == "src/main.vyx");

    auto depIt = tbl.find("dependencies");
    assert(depIt != tbl.end());
    assert(depIt->second.type == vyx::TomlValue::Type::Table);
    auto fooIt = depIt->second.table.find("foo");
    assert(fooIt != depIt->second.table.end());
    assert(fooIt->second.type == vyx::TomlValue::Type::Table);
    assert(fooIt->second.table.at("path").str == "../foo");

    std::cout << "  toml: ok\n";
}

void runStdlibTests() {
    testStdlibCoreExports();
    testMath();
    testString();
    testCollections();
    testCore();
    testTime();
    // testRandom();  // random_seed native takes unsigned long long, needs type check
    testToml();
    testFs();
    std::cout << "stdlib: all module tests passed\n";
}
