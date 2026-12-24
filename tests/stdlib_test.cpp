#include "vyx/vm/bytecode.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "vyx/support/toml.hpp"
#include "vyx/vm/vm.hpp"
#include "test_util.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace vyx;

#ifndef VYX_STDLIB_DIR
#define VYX_STDLIB_DIR "."
#endif

namespace {

const char* const kNativeNames[] = {
    "math_sqrt", "math_sin", "math_cos", "math_pow",
    "math_floor", "math_ceil", "math_abs",
    "time_now", "time_sleep_ms",
    "random_seed", "random_int", "random_double",
    "fs_exists", "fs_list_dir", "fs_read_file", "fs_write_file", "fs_remove",
    "gfx_create", "gfx_destroy", "gfx_should_close", "gfx_poll",
    "gfx_begin_frame", "gfx_end_frame", "gfx_clear", "gfx_elapsed", "gfx_delta_time",
    "gfx_camera", "gfx_camera_look_at", "gfx_mesh_create", "gfx_mesh_cube",
    "gfx_mesh_quad", "gfx_mesh_destroy", "gfx_material_lit", "gfx_material_unlit",
    "gfx_material_destroy", "gfx_set_light_direction", "gfx_set_light_color", "gfx_draw",
    "gfx_rect", "gfx_line", "gfx_tri", "gfx_cube",
    "gfx_shape", "gfx_circle", "gfx_ring",
    "gfx_backend", "gfx_width", "gfx_height", "gfx_save_bmp",
    "gfx_key_down", "gfx_key_pressed", "gfx_mouse_x", "gfx_mouse_y",
    "gfx_mouse_delta_x", "gfx_mouse_delta_y", "gfx_map", "gfx_last_error",
};

std::string tmpDir() {
    const char* tmp = std::getenv("TEMP");
    if (!tmp || tmp[0] == '\0') tmp = "/tmp";
    return std::string(tmp) + "/vyx-stdlib-test";
}

void registerNatives(ModuleResolver& resolver) {
    for (const char* name : kNativeNames) resolver.registerNative(name);
}

bool loadModule(ModuleResolver& resolver, const std::string& name,
                vm::BytecodeModule& out) {
    registerNatives(resolver);
    const std::string path = std::string(VYX_STDLIB_DIR) + "/" + name + ".vyx";
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        testutil::check(false, "module file missing: " + path);
        return false;
    }
    std::string source((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    const bool ok = resolver.compileSource(source, name + ".vyx", out, error);
    if (!ok) testutil::check(false, "compile " + name + ": " + error);
    return ok;
}

int findFn(const vm::BytecodeModule& module, const std::string& name) {
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        if (module.functions[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

ir::Constant call(vm::Vm& vm, const vm::BytecodeModule& module, int fnIndex,
                  std::vector<ir::Constant> args, const std::string& label) {
    ir::Constant result;
    if (fnIndex < 0) {
        testutil::check(false, label + ": function not found");
        return result;
    }
    std::string error;
    if (!vm.runFunction(module, fnIndex, args, result, error)) {
        testutil::check(false, label + ": " + error);
    }
    return result;
}

ir::Constant intArg(std::int64_t value) {
    return ir::Constant{value};
}

ir::Constant doubleArg(double value) {
    return ir::Constant{value};
}

ir::Constant stringArg(const std::string& value) {
    return ir::Constant{value};
}

void checkInt(const ir::Constant& value, std::int64_t expected, const std::string& label) {
    const auto* actual = std::get_if<std::int64_t>(&value);
    testutil::check(actual != nullptr && *actual == expected, label);
}

void checkDouble(const ir::Constant& value, double expected, const std::string& label) {
    const auto* actual = std::get_if<double>(&value);
    testutil::check(actual != nullptr && *actual == expected, label);
}

void checkBool(const ir::Constant& value, bool expected, const std::string& label) {
    const auto* actual = std::get_if<bool>(&value);
    testutil::check(actual != nullptr && *actual == expected, label);
}

void checkString(const ir::Constant& value, const std::string& expected, const std::string& label) {
    const auto* actual = std::get_if<std::string>(&value);
    testutil::check(actual != nullptr && *actual == expected, label);
}

bool isTruthyValue(const ir::Constant& value) {
    if (const auto* flag = std::get_if<bool>(&value)) return *flag;
    if (const auto* number = std::get_if<std::int64_t>(&value)) return *number != 0;
    if (const auto* real = std::get_if<double>(&value)) return *real != 0.0;
    return false;
}

std::vector<ir::Constant> arrayItems(vm::Vm& vm, const ir::Constant& value) {
    std::vector<ir::Constant> items;
    const auto* array = std::get_if<ir::ArrayValue>(&value);
    if (!array) return items;
    for (ir::GCHandle handle : array->elements) {
        const auto* item = static_cast<const ir::Constant*>(vyx_gc_payload(vm.gc(), handle));
        if (item) items.push_back(*item);
    }
    return items;
}

void testMath() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "math", module)) return;

    vm::Vm vm;
    checkDouble(call(vm, module, findFn(module, "sqrt"), {intArg(16)}, "sqrt"), 4.0, "sqrt(16)");
    checkDouble(call(vm, module, findFn(module, "floor"), {doubleArg(3.7)}, "floor"), 3.0, "floor(3.7)");
    checkDouble(call(vm, module, findFn(module, "ceil"), {doubleArg(3.2)}, "ceil"), 4.0, "ceil(3.2)");
    checkDouble(call(vm, module, findFn(module, "pow"), {intArg(2), intArg(3)}, "pow"), 8.0, "pow(2,3)");
    checkDouble(call(vm, module, findFn(module, "fabs"), {intArg(-7)}, "fabs"), 7.0, "fabs(-7)");
    checkDouble(call(vm, module, findFn(module, "round"), {doubleArg(2.4)}, "round"), 2.0, "round(2.4)");
    checkDouble(call(vm, module, findFn(module, "round"), {doubleArg(2.5)}, "round"), 3.0, "round(2.5)");
    checkDouble(call(vm, module, findFn(module, "round"), {doubleArg(-2.5)}, "round"), -3.0, "round(-2.5)");
    checkDouble(call(vm, module, findFn(module, "fmin"), {doubleArg(1.5), doubleArg(2.5)}, "fmin"), 1.5, "fmin");
    checkDouble(call(vm, module, findFn(module, "fmax"), {doubleArg(1.5), doubleArg(2.5)}, "fmax"), 2.5, "fmax");
    checkInt(call(vm, module, findFn(module, "square"), {intArg(5)}, "square"), 25, "square(5)");
    checkDouble(call(vm, module, findFn(module, "pi"), {}, "pi"), 3.141592653589793, "pi()");
    checkDouble(call(vm, module, findFn(module, "euler"), {}, "euler"), 2.718281828459045, "euler()");

    std::cout << "  math: ok\n";
}

void testString() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "string", module)) return;

    vm::Vm vm;
    checkString(call(vm, module, findFn(module, "upper"), {stringArg("hello")}, "upper"), "HELLO", "upper");
    checkString(call(vm, module, findFn(module, "lower"), {stringArg("HELLO")}, "lower"), "hello", "lower");
    checkString(call(vm, module, findFn(module, "trim"), {stringArg(" \t hi \n")}, "trim"), "hi", "trim");
    checkString(call(vm, module, findFn(module, "strTrimLeft"), {stringArg("  hi  ")}, "strTrimLeft"), "hi  ", "strTrimLeft");
    checkString(call(vm, module, findFn(module, "strTrimRight"), {stringArg("  hi  ")}, "strTrimRight"), "  hi", "strTrimRight");
    checkString(call(vm, module, findFn(module, "replace"),
                     {stringArg("a-b-c"), stringArg("-"), stringArg("+")}, "replace"), "a+b+c", "replace");
    checkString(call(vm, module, findFn(module, "replace"),
                     {stringArg("abc"), stringArg(""), stringArg("x")}, "replace empty"), "abc", "replace empty");
    checkBool(call(vm, module, findFn(module, "strStartsWith"),
                   {stringArg("hello"), stringArg("he")}, "startsWith"), true, "strStartsWith true");
    checkBool(call(vm, module, findFn(module, "strStartsWith"),
                   {stringArg("hello"), stringArg("hi")}, "startsWith"), false, "strStartsWith false");
    checkBool(call(vm, module, findFn(module, "strEndsWith"),
                   {stringArg("hello"), stringArg("lo")}, "endsWith"), true, "strEndsWith true");
    checkBool(call(vm, module, findFn(module, "strEndsWith"),
                   {stringArg("hello"), stringArg("hi")}, "endsWith"), false, "strEndsWith false");
    checkBool(call(vm, module, findFn(module, "strIsEmpty"), {stringArg("")}, "strIsEmpty"), true, "strIsEmpty empty");
    checkBool(call(vm, module, findFn(module, "strIsEmpty"), {stringArg("x")}, "strIsEmpty"), false, "strIsEmpty nonempty");
    checkString(call(vm, module, findFn(module, "strReverse"), {stringArg("abc")}, "strReverse"), "cba", "strReverse");
    checkInt(call(vm, module, findFn(module, "strCount"),
                  {stringArg("banana"), stringArg("an")}, "strCount"), 2, "strCount");
    checkInt(call(vm, module, findFn(module, "strCount"),
                  {stringArg("abc"), stringArg("")}, "strCount empty"), 0, "strCount empty needle");
    checkString(call(vm, module, findFn(module, "strPadLeft"),
                     {stringArg("7"), intArg(3), stringArg("0")}, "strPadLeft"), "007", "strPadLeft");
    checkString(call(vm, module, findFn(module, "strPadRight"),
                     {stringArg("7"), intArg(3), stringArg("0")}, "strPadRight"), "700", "strPadRight");
    checkString(call(vm, module, findFn(module, "strCapitalize"), {stringArg("hello")}, "strCapitalize"), "Hello", "strCapitalize");

    const int splitIdx = findFn(module, "strSplit");
    ir::Constant parts = call(vm, module, splitIdx, {stringArg("a,b,,c"), stringArg(",")}, "strSplit");
    auto items = arrayItems(vm, parts);
    testutil::check(items.size() == 4, "strSplit count");
    if (items.size() == 4) {
        checkString(items[0], "a", "strSplit [0]");
        checkString(items[1], "b", "strSplit [1]");
        checkString(items[2], "", "strSplit [2]");
        checkString(items[3], "c", "strSplit [3]");
    }
    auto only = arrayItems(vm, call(vm, module, splitIdx, {stringArg("abc"), stringArg("")}, "strSplit empty sep"));
    testutil::check(only.size() == 1 && std::holds_alternative<std::string>(only[0]) &&
                    std::get<std::string>(only[0]) == "abc", "strSplit empty separator");
    auto trail = arrayItems(vm, call(vm, module, splitIdx, {stringArg("a,"), stringArg(",")}, "strSplit trailing"));
    testutil::check(trail.size() == 2 && std::holds_alternative<std::string>(trail[1]) &&
                    std::get<std::string>(trail[1]).empty(), "strSplit trailing separator");

    std::cout << "  string: ok\n";
}

void testCollections() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "collections", module)) return;

    vm::Vm vm;
    const int pushIdx = findFn(module, "push");
    const int popIdx = findFn(module, "pop");
    const int findIdx = findFn(module, "find");
    const int sliceIdx = findFn(module, "slice");
    const int concatIdx = findFn(module, "concat");

    ir::Constant arr{ir::ArrayValue{}};
    arr = call(vm, module, pushIdx, {arr, intArg(10)}, "push 10");
    arr = call(vm, module, pushIdx, {arr, intArg(20)}, "push 20");
    arr = call(vm, module, pushIdx, {arr, intArg(30)}, "push 30");

    auto items = arrayItems(vm, arr);
    testutil::check(items.size() == 3, "push length");
    if (items.size() == 3) {
        checkInt(items[0], 10, "push [0]");
        checkInt(items[1], 20, "push [1]");
        checkInt(items[2], 30, "push [2]");
    }

    checkInt(call(vm, module, findIdx, {arr, intArg(20)}, "find"), 1, "find");
    checkInt(call(vm, module, popIdx, {arr}, "pop"), 30, "pop");
    checkInt(call(vm, module, findFn(module, "count"), {arr, intArg(20)}, "count"), 1, "count");

    auto shorter = arrayItems(vm, call(vm, module, findFn(module, "dropLast"), {arr}, "dropLast"));
    testutil::check(shorter.size() == 2, "dropLast length");
    if (shorter.size() == 2) checkInt(shorter[1], 20, "dropLast [1]");

    auto ranged = arrayItems(vm, call(vm, module, findFn(module, "range"), {intArg(4)}, "range"));
    testutil::check(ranged.size() == 4, "range length");
    if (ranged.size() == 4) {
        checkInt(ranged[0], 0, "range [0]");
        checkInt(ranged[3], 3, "range [3]");
    }

    auto taken = arrayItems(vm, call(vm, module, findFn(module, "take"), {arr, intArg(2)}, "take"));
    testutil::check(taken.size() == 2, "take length");
    auto dropped = arrayItems(vm, call(vm, module, findFn(module, "drop"), {arr, intArg(2)}, "drop"));
    testutil::check(dropped.size() == 1, "drop length");
    if (!dropped.empty()) checkInt(dropped[0], 30, "drop [0]");

    const int uniqueIdx = findFn(module, "unique");
    ir::Constant duplicates{ir::ArrayValue{}};
    duplicates = call(vm, module, pushIdx, {duplicates, intArg(1)}, "push dup 1");
    duplicates = call(vm, module, pushIdx, {duplicates, intArg(2)}, "push dup 2");
    duplicates = call(vm, module, pushIdx, {duplicates, intArg(1)}, "push dup 3");
    auto uniq = arrayItems(vm, call(vm, module, uniqueIdx, {duplicates}, "unique"));
    testutil::check(uniq.size() == 2, "unique length");
    if (uniq.size() == 2) checkInt(uniq[1], 2, "unique [1]");

    ir::Constant empty{ir::ArrayValue{}};
    testutil::check(std::holds_alternative<std::monostate>(call(vm, module, popIdx, {empty}, "pop empty")),
                    "pop empty is nil");
    testutil::check(std::holds_alternative<std::monostate>(call(vm, module, findFn(module, "first"), {empty}, "first empty")),
                    "first empty is nil");
    testutil::check(std::holds_alternative<std::monostate>(call(vm, module, findFn(module, "last"), {empty}, "last empty")),
                    "last empty is nil");

    auto sliced = arrayItems(vm, call(vm, module, sliceIdx, {arr, intArg(1), intArg(3)}, "slice"));
    testutil::check(sliced.size() == 2, "slice length");
    if (sliced.size() == 2) {
        checkInt(sliced[0], 20, "slice [0]");
        checkInt(sliced[1], 30, "slice [1]");
    }
    auto joined = arrayItems(vm, call(vm, module, concatIdx, {arr, arr}, "concat"));
    testutil::check(joined.size() == 6, "concat length");
    if (joined.size() == 6) {
        checkInt(joined[0], 10, "concat [0]");
        checkInt(joined[5], 30, "concat [5]");
    }

    std::cout << "  collections: ok\n";
}

void testCore() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "core", module)) return;

    vm::Vm vm;
    checkInt(call(vm, module, findFn(module, "max"), {intArg(3), intArg(5)}, "max"), 5, "max");
    checkInt(call(vm, module, findFn(module, "min"), {intArg(3), intArg(5)}, "min"), 3, "min");
    checkInt(call(vm, module, findFn(module, "abs"), {intArg(-7)}, "abs"), 7, "abs");
    checkInt(call(vm, module, findFn(module, "sign"), {intArg(0)}, "sign"), 0, "sign(0)");
    checkInt(call(vm, module, findFn(module, "sign"), {intArg(-3)}, "sign"), -1, "sign(-3)");
    checkInt(call(vm, module, findFn(module, "sign"), {intArg(4)}, "sign"), 1, "sign(4)");
    checkInt(call(vm, module, findFn(module, "clamp"), {intArg(10), intArg(0), intArg(5)}, "clamp"), 5, "clamp high");
    checkInt(call(vm, module, findFn(module, "clamp"), {intArg(-1), intArg(0), intArg(5)}, "clamp"), 0, "clamp low");
    checkBool(call(vm, module, findFn(module, "isEven"), {intArg(4)}, "isEven"), true, "isEven(4)");
    checkBool(call(vm, module, findFn(module, "isOdd"), {intArg(3)}, "isOdd"), true, "isOdd(3)");
    checkInt(call(vm, module, findFn(module, "gcd"), {intArg(12), intArg(18)}, "gcd"), 6, "gcd(12,18)");
    checkInt(call(vm, module, findFn(module, "gcd"), {intArg(0), intArg(5)}, "gcd"), 5, "gcd(0,5)");
    checkInt(call(vm, module, findFn(module, "gcd"), {intArg(-12), intArg(18)}, "gcd"), 6, "gcd(-12,18)");
    checkInt(call(vm, module, findFn(module, "lcm"), {intArg(4), intArg(6)}, "lcm"), 12, "lcm(4,6)");
    checkInt(call(vm, module, findFn(module, "lcm"), {intArg(0), intArg(5)}, "lcm"), 0, "lcm(0,5)");
    checkString(call(vm, module, findFn(module, "strRepeat"), {stringArg("ab"), intArg(3)}, "strRepeat"), "ababab", "strRepeat");

    ir::Constant arr{ir::ArrayValue{}};
    checkBool(call(vm, module, findFn(module, "contains"), {arr, intArg(1)}, "contains"), false, "contains empty");
    checkInt(call(vm, module, findFn(module, "indexOf"), {arr, intArg(1)}, "indexOf"), -1, "indexOf empty");

    std::cout << "  core: ok\n";
}

void testTime() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "time", module)) return;

    vm::Vm vm;
    ir::Constant now = call(vm, module, findFn(module, "now"), {}, "now");
    testutil::check(std::holds_alternative<double>(now), "now returns double");
    call(vm, module, findFn(module, "sleep_ms"), {intArg(0)}, "sleep_ms");

    std::cout << "  time: ok\n";
}

void testRandom() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "random", module)) return;

    vm::Vm vm;
    const int seedIdx = findFn(module, "seed");
    const int rndIntIdx = findFn(module, "rnd_int");
    const int rndDoubleIdx = findFn(module, "rnd_double");

    call(vm, module, seedIdx, {intArg(42)}, "seed");
    ir::Constant roll = call(vm, module, rndIntIdx, {intArg(1), intArg(100)}, "rnd_int");
    const auto* rollValue = std::get_if<std::int64_t>(&roll);
    testutil::check(rollValue != nullptr && *rollValue >= 1 && *rollValue <= 100, "rnd_int range");

    ir::Constant real = call(vm, module, rndDoubleIdx, {}, "rnd_double");
    const auto* realValue = std::get_if<double>(&real);
    testutil::check(realValue != nullptr && *realValue >= 0.0 && *realValue < 1.0, "rnd_double range");

    ir::Constant flag = call(vm, module, findFn(module, "rnd_bool"), {}, "rnd_bool");
    testutil::check(std::holds_alternative<bool>(flag), "rnd_bool type");

    call(vm, module, seedIdx, {intArg(7)}, "seed 7");
    ir::Constant firstRoll = call(vm, module, rndIntIdx, {intArg(0), intArg(1000)}, "rnd_int first");
    call(vm, module, seedIdx, {intArg(7)}, "seed 7 again");
    ir::Constant secondRoll = call(vm, module, rndIntIdx, {intArg(0), intArg(1000)}, "rnd_int second");
    checkInt(secondRoll, std::get<std::int64_t>(firstRoll), "seed makes sequence repeatable");

    ir::Constant empty{ir::ArrayValue{}};
    testutil::check(std::holds_alternative<std::monostate>(
                        call(vm, module, findFn(module, "pick"), {empty}, "pick empty")),
                    "pick empty is nil");
    auto shuffled = arrayItems(vm, call(vm, module, findFn(module, "shuffle"), {empty}, "shuffle empty"));
    testutil::check(shuffled.empty(), "shuffle empty stays empty");

    std::cout << "  random: ok\n";
}

void testFs() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "fs", module)) return;

    vm::Vm vm;
    const int existsIdx = findFn(module, "exists");
    const int writeFileIdx = findFn(module, "write_file");
    const int readFileIdx = findFn(module, "read_file");
    const int removeIdx = findFn(module, "remove");

    std::filesystem::create_directories(tmpDir());
    const std::string testPath = tmpDir() + "/testfile.txt";
    std::filesystem::remove(testPath);

    testutil::check(!isTruthyValue(call(vm, module, existsIdx, {stringArg(testPath)}, "exists before")),
                    "file absent before write");
    testutil::check(isTruthyValue(call(vm, module, writeFileIdx,
                                      {stringArg(testPath), stringArg("hello fs")}, "write_file")),
                    "write_file");
    testutil::check(isTruthyValue(call(vm, module, existsIdx, {stringArg(testPath)}, "exists after")),
                    "file present after write");
    checkString(call(vm, module, readFileIdx, {stringArg(testPath)}, "read_file"), "hello fs", "read_file");
    testutil::check(isTruthyValue(call(vm, module, removeIdx, {stringArg(testPath)}, "remove")), "remove");

    std::cout << "  fs: ok\n";
}

void testDict() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "dict", module)) return;

    vm::Vm vm;
    ir::Constant empty{ir::DictValue{}};
    checkBool(call(vm, module, findFn(module, "dictIsEmpty"), {empty}, "dictIsEmpty"), true, "dictIsEmpty");
    checkInt(call(vm, module, findFn(module, "dictGetOr"),
                  {empty, stringArg("x"), intArg(9)}, "dictGetOr"), 9, "dictGetOr fallback");

    auto values = arrayItems(vm, call(vm, module, findFn(module, "dictValues"), {empty}, "dictValues"));
    testutil::check(values.empty(), "dictValues empty");

    ir::Constant merged = call(vm, module, findFn(module, "dictMerge"), {empty, empty}, "dictMerge");
    const auto* mergedDict = std::get_if<ir::DictValue>(&merged);
    testutil::check(mergedDict != nullptr && mergedDict->entries.empty(), "dictMerge empty");

    std::cout << "  dict: ok\n";
}

void testStdlibCoreExports() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "core", module)) return;

    testutil::check(!module.functions.empty(), "core module has functions");
    for (const char* name : {"max", "min", "abs", "sign", "clamp", "gcd", "lcm"}) {
        testutil::check(findFn(module, name) >= 0, std::string("core exports ") + name);
    }
}

void testGfxModule() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "gfx", module)) return;
    for (const char* name : {"gfxCreate", "gfxBeginFrame", "gfxClear", "gfxEndFrame", "gfxLastError",
                            "gfxRect", "gfxLine", "gfxTri", "gfxCube", "gfxOpen",
                            "gfxShape", "gfxShapeEx", "gfxShapeFull", "gfxPlane",
                            "gfxSphere", "gfxCylinder", "gfxCone", "gfxTorus",
                            "gfxCircle", "gfxRing", "gfxMap",
                            "gfxBackend", "gfxWidth", "gfxHeight", "gfxSaveBmp"}) {
        testutil::check(findFn(module, name) >= 0, std::string("gfx exports ") + name);
    }
    std::cout << "  gfx: ok\n";
}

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
    testutil::check(pkgIt != tbl.end(), "toml package table");
    if (pkgIt == tbl.end()) return;
    testutil::check(pkgIt->second.type == vyx::TomlValue::Type::Table, "toml package type");
    testutil::check(pkgIt->second.table.at("name").str == "myapp", "toml package name");
    testutil::check(pkgIt->second.table.at("version").str == "0.1.0", "toml package version");
    testutil::check(pkgIt->second.table.at("main").str == "src/main.vyx", "toml package main");

    auto depIt = tbl.find("dependencies");
    testutil::check(depIt != tbl.end(), "toml dependencies table");
    if (depIt == tbl.end()) return;
    auto fooIt = depIt->second.table.find("foo");
    testutil::check(fooIt != depIt->second.table.end(), "toml dependency entry");
    if (fooIt == depIt->second.table.end()) return;
    testutil::check(fooIt->second.type == vyx::TomlValue::Type::Table, "toml dependency type");
    testutil::check(fooIt->second.table.at("path").str == "../foo", "toml dependency path");

    std::cout << "  toml: ok\n";
}

}

void runStdlibTests() {
    testStdlibCoreExports();
    testMath();
    testString();
    testCollections();
    testCore();
    testTime();
    testRandom();
    testDict();
    testGfxModule();
    testToml();
    testFs();
    std::cout << "stdlib: module tests finished\n";
}
