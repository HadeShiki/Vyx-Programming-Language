#include "gfx.h"
#include "vyx/gc.h"
#include "vyx/sema/module_resolver.hpp"
#include "vyx/vm/bytecode.hpp"
#include "vyx/vm/vm.hpp"
#include "test_util.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <new>
#include <string>
#include <utility>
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
    "gc_unlock", "gc_lock", "gc_is_unlocked", "gc_collect", "gc_collect_force",
    "gc_verify", "gc_alloc_raw", "gc_free_raw",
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

ir::Constant intArg(std::int64_t value) { return ir::Constant{value}; }
ir::Constant doubleArg(double value) { return ir::Constant{value}; }
ir::Constant stringArg(const std::string& value) { return ir::Constant{value}; }
ir::Constant nilArg() { return ir::Constant{std::monostate{}}; }
ir::Constant boolArg(bool value) { return ir::Constant{value}; }

void checkInt(const ir::Constant& value, std::int64_t expected, const std::string& label) {
    const auto* actual = std::get_if<std::int64_t>(&value);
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

void checkNumber(const ir::Constant& value, double expected, const std::string& label) {
    double actual = 0.0;
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        actual = static_cast<double>(*integer);
    } else if (const auto* real = std::get_if<double>(&value)) {
        actual = *real;
    } else {
        testutil::check(false, label + ": not numeric");
        return;
    }
    const double tolerance = 1e-6 * (1.0 + std::fabs(expected));
    testutil::check(std::fabs(actual - expected) <= tolerance, label);
}

void checkNil(const ir::Constant& value, const std::string& label) {
    testutil::check(std::holds_alternative<std::monostate>(value), label);
}

bool isTruthyValue(const ir::Constant& value) {
    if (const auto* flag = std::get_if<bool>(&value)) return *flag;
    if (const auto* number = std::get_if<std::int64_t>(&value)) return *number != 0;
    if (const auto* real = std::get_if<double>(&value)) return *real != 0.0;
    return false;
}

ir::Constant arrayValue(vm::Vm& vm, const std::vector<ir::Constant>& values) {
    ir::ArrayValue array;
    for (const ir::Constant& value : values) {
        VyxGCHandle handle = vyx_gc_alloc(vm.gc(), VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
        testutil::check(handle != VYX_GC_HANDLE_NULL, "allocate array element");
        if (handle == VYX_GC_HANDLE_NULL) continue;
        new (vyx_gc_payload(vm.gc(), handle)) ir::Constant(value);
        array.elements.push_back(static_cast<ir::GCHandle>(handle));
    }
    return ir::Constant{array};
}

ir::Constant dictValue(vm::Vm& vm,
                       const std::vector<std::pair<std::string, ir::Constant>>& entries) {
    ir::DictValue dict;
    for (const auto& [key, value] : entries) {
        VyxGCHandle keyHandle = vyx_gc_alloc(vm.gc(), VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
        VyxGCHandle valueHandle = vyx_gc_alloc(vm.gc(), VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
        if (keyHandle == VYX_GC_HANDLE_NULL || valueHandle == VYX_GC_HANDLE_NULL) {
            testutil::check(false, "allocate dict entry");
            continue;
        }
        new (vyx_gc_payload(vm.gc(), keyHandle)) ir::Constant(key);
        new (vyx_gc_payload(vm.gc(), valueHandle)) ir::Constant(value);
        dict.entries.push_back({static_cast<ir::GCHandle>(keyHandle),
                                static_cast<ir::GCHandle>(valueHandle)});
    }
    return ir::Constant{dict};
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

void checkIntArray(vm::Vm& vm, const ir::Constant& value,
                   const std::vector<std::int64_t>& expected, const std::string& label) {
    const auto items = arrayItems(vm, value);
    testutil::check(items.size() == expected.size(), label + " length");
    if (items.size() != expected.size()) return;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        checkInt(items[i], expected[i], label + " [" + std::to_string(i) + "]");
    }
}

void checkStringArray(vm::Vm& vm, const ir::Constant& value,
                      const std::vector<std::string>& expected, const std::string& label) {
    const auto items = arrayItems(vm, value);
    testutil::check(items.size() == expected.size(), label + " length");
    if (items.size() != expected.size()) return;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        checkString(items[i], expected[i], label + " [" + std::to_string(i) + "]");
    }
}

void checkModuleFunctions(const vm::BytecodeModule& module,
                          const std::vector<std::string>& names, const std::string& moduleName) {
    for (const std::string& name : names) {
        testutil::check(findFn(module, name) >= 0, moduleName + " exports " + name);
    }
}

void testCoreNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "core", module)) return;

    vm::Vm vm;
    checkNumber(call(vm, module, findFn(module, "max3"), {intArg(1), intArg(5), intArg(3)}, "max3"), 5, "max3");
    checkNumber(call(vm, module, findFn(module, "min3"), {intArg(4), intArg(2), intArg(9)}, "min3"), 2, "min3");
    checkNumber(call(vm, module, findFn(module, "absDiff"), {intArg(2), intArg(9)}, "absDiff"), 7, "absDiff");
    checkBool(call(vm, module, findFn(module, "between"), {intArg(5), intArg(1), intArg(10)}, "between"), true, "between true");
    checkBool(call(vm, module, findFn(module, "between"), {intArg(0), intArg(1), intArg(10)}, "between"), false, "between false");
    checkBool(call(vm, module, findFn(module, "inRange"), {intArg(10), intArg(1), intArg(10)}, "inRange"), true, "inRange true");
    checkBool(call(vm, module, findFn(module, "inRange"), {intArg(11), intArg(1), intArg(10)}, "inRange"), false, "inRange false");
    checkBool(call(vm, module, findFn(module, "isPositive"), {intArg(1)}, "isPositive"), true, "isPositive true");
    checkBool(call(vm, module, findFn(module, "isPositive"), {intArg(0)}, "isPositive"), false, "isPositive false");
    checkBool(call(vm, module, findFn(module, "isNegative"), {intArg(-1)}, "isNegative"), true, "isNegative true");
    checkBool(call(vm, module, findFn(module, "isZero"), {intArg(0)}, "isZero"), true, "isZero true");
    checkNumber(call(vm, module, findFn(module, "powInt"), {intArg(2), intArg(10)}, "powInt"), 1024, "powInt");
    checkNumber(call(vm, module, findFn(module, "powInt"), {intArg(2), intArg(-1)}, "powInt"), 0, "powInt negative");
    checkNumber(call(vm, module, findFn(module, "factorial"), {intArg(6)}, "factorial"), 720, "factorial");
    checkNumber(call(vm, module, findFn(module, "factorial"), {intArg(-1)}, "factorial"), 0, "factorial negative");
    checkNumber(call(vm, module, findFn(module, "fib"), {intArg(10)}, "fib"), 55, "fib");
    checkBool(call(vm, module, findFn(module, "isPrime"), {intArg(17)}, "isPrime"), true, "isPrime true");
    checkBool(call(vm, module, findFn(module, "isPrime"), {intArg(21)}, "isPrime"), false, "isPrime false");
    checkNumber(call(vm, module, findFn(module, "digitCount"), {intArg(12345)}, "digitCount"), 5, "digitCount");
    checkNumber(call(vm, module, findFn(module, "digitCount"), {intArg(0)}, "digitCount"), 1, "digitCount zero");
    checkNumber(call(vm, module, findFn(module, "digitCount"), {intArg(-7)}, "digitCount"), 1, "digitCount negative");
    checkNumber(call(vm, module, findFn(module, "mid"), {intArg(2), intArg(5)}, "mid"), 3, "mid");
    checkNumber(call(vm, module, findFn(module, "avg"), {intArg(2), intArg(5)}, "avg"), 3, "avg");
    const ir::Constant emptyArray = arrayValue(vm, {});
    checkBool(call(vm, module, findFn(module, "isEmpty"), {emptyArray}, "isEmpty array"), true, "isEmpty empty array");
    checkBool(call(vm, module, findFn(module, "isEmpty"), {stringArg("")}, "isEmpty string"), true, "isEmpty empty string");
    checkBool(call(vm, module, findFn(module, "isEmpty"), {stringArg("x")}, "isEmpty string"), false, "isEmpty nonempty string");

    std::cout << "  core new api: ok\n";
}

void testMathNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "math", module)) return;

    vm::Vm vm;
    const double pi = 3.141592653589793;
    checkNumber(call(vm, module, findFn(module, "tan"), {doubleArg(pi * 0.25)}, "tan"), 1.0, "tan(pi/4)");
    checkNumber(call(vm, module, findFn(module, "fmin3"), {doubleArg(3.0), doubleArg(1.0), doubleArg(2.0)}, "fmin3"), 1.0, "fmin3");
    checkNumber(call(vm, module, findFn(module, "fmax3"), {doubleArg(3.0), doubleArg(1.0), doubleArg(2.0)}, "fmax3"), 3.0, "fmax3");
    checkNumber(call(vm, module, findFn(module, "clampf"), {doubleArg(5.0), doubleArg(0.0), doubleArg(3.0)}, "clampf"), 3.0, "clampf high");
    checkNumber(call(vm, module, findFn(module, "clampf"), {doubleArg(-2.0), doubleArg(0.0), doubleArg(3.0)}, "clampf"), 0.0, "clampf low");
    checkNumber(call(vm, module, findFn(module, "lerp"), {doubleArg(10.0), doubleArg(20.0), doubleArg(0.25)}, "lerp"), 12.5, "lerp");
    checkNumber(call(vm, module, findFn(module, "invLerp"), {doubleArg(10.0), doubleArg(20.0), doubleArg(15.0)}, "invLerp"), 0.5, "invLerp");
    checkNumber(call(vm, module, findFn(module, "invLerp"), {doubleArg(5.0), doubleArg(5.0), doubleArg(5.0)}, "invLerp"), 0.0, "invLerp equal");
    checkNumber(call(vm, module, findFn(module, "hypot"), {doubleArg(3.0), doubleArg(4.0)}, "hypot"), 5.0, "hypot");
    checkNumber(call(vm, module, findFn(module, "signf"), {doubleArg(2.5)}, "signf"), 1.0, "signf positive");
    checkNumber(call(vm, module, findFn(module, "signf"), {doubleArg(-2.5)}, "signf"), -1.0, "signf negative");
    checkNumber(call(vm, module, findFn(module, "signf"), {doubleArg(0.0)}, "signf"), 0.0, "signf zero");
    checkNumber(call(vm, module, findFn(module, "cube"), {intArg(3)}, "cube"), 27.0, "cube");
    checkNumber(call(vm, module, findFn(module, "favg"), {doubleArg(1.0), doubleArg(2.0)}, "favg"), 1.5, "favg");
    checkNumber(call(vm, module, findFn(module, "fmod"), {doubleArg(7.5), doubleArg(2.0)}, "fmod"), 1.5, "fmod");
    checkNumber(call(vm, module, findFn(module, "fmod"), {doubleArg(5.0), doubleArg(0.0)}, "fmod zero"), 0.0, "fmod by zero");
    checkNumber(call(vm, module, findFn(module, "deg"), {doubleArg(pi)}, "deg"), 180.0, "deg");
    checkNumber(call(vm, module, findFn(module, "rad"), {doubleArg(180.0)}, "rad"), pi, "rad");
    checkNumber(call(vm, module, findFn(module, "degrees"), {doubleArg(pi)}, "degrees"), 180.0, "degrees");
    checkNumber(call(vm, module, findFn(module, "radians"), {doubleArg(180.0)}, "radians"), pi, "radians");
    checkNumber(call(vm, module, findFn(module, "distance2D"), {doubleArg(0.0), doubleArg(0.0), doubleArg(3.0), doubleArg(4.0)}, "distance2D"), 5.0, "distance2D");
    checkNumber(call(vm, module, findFn(module, "distance3D"), {doubleArg(0.0), doubleArg(0.0), doubleArg(0.0), doubleArg(1.0), doubleArg(2.0), doubleArg(2.0)}, "distance3D"), 3.0, "distance3D");
    checkNumber(call(vm, module, findFn(module, "circleArea"), {doubleArg(2.0)}, "circleArea"), 4.0 * pi, "circleArea");
    checkNumber(call(vm, module, findFn(module, "circleLength"), {doubleArg(2.0)}, "circleLength"), 4.0 * pi, "circleLength");
    checkNumber(call(vm, module, findFn(module, "sphereVolume"), {doubleArg(1.0)}, "sphereVolume"), 4.0 * pi / 3.0, "sphereVolume");
    checkNumber(call(vm, module, findFn(module, "rectArea"), {doubleArg(3.0), doubleArg(4.0)}, "rectArea"), 12.0, "rectArea");
    checkNumber(call(vm, module, findFn(module, "triangleArea"), {doubleArg(4.0), doubleArg(5.0)}, "triangleArea"), 10.0, "triangleArea");
    checkNumber(call(vm, module, findFn(module, "halfPi"), {}, "halfPi"), pi * 0.5, "halfPi");
    checkNumber(call(vm, module, findFn(module, "tau"), {}, "tau"), 2.0 * pi, "tau");
    checkNumber(call(vm, module, findFn(module, "golden"), {}, "golden"), 1.618033988749895, "golden");

    std::cout << "  math new api: ok\n";
}

void testStringNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "string", module)) return;

    vm::Vm vm;
    checkString(call(vm, module, findFn(module, "strip"), {stringArg(" \t hi \n ")}, "strip"), "hi", "strip");
    checkString(call(vm, module, findFn(module, "trimStart"), {stringArg("  hi  ")}, "trimStart"), "hi  ", "trimStart");
    checkString(call(vm, module, findFn(module, "trimEnd"), {stringArg("  hi  ")}, "trimEnd"), "  hi", "trimEnd");
    checkString(call(vm, module, findFn(module, "strReplaceFirst"), {stringArg("a-b-c"), stringArg("-"), stringArg("+")}, "strReplaceFirst"), "a+b-c", "strReplaceFirst");
    checkString(call(vm, module, findFn(module, "strRemove"), {stringArg("a-b-c"), stringArg("-")}, "strRemove"), "abc", "strRemove");
    checkString(call(vm, module, findFn(module, "strInsert"), {stringArg("abcd"), intArg(2), stringArg("XY")}, "strInsert"), "abXYcd", "strInsert");
    checkString(call(vm, module, findFn(module, "strDelete"), {stringArg("abcdef"), intArg(1), intArg(3)}, "strDelete"), "aef", "strDelete");
    checkBool(call(vm, module, findFn(module, "startsWith"), {stringArg("hello"), stringArg("he")}, "startsWith"), true, "startsWith");
    checkBool(call(vm, module, findFn(module, "endsWith"), {stringArg("hello"), stringArg("lo")}, "endsWith"), true, "endsWith");
    checkStringArray(vm, call(vm, module, findFn(module, "chars"), {stringArg("abc")}, "chars"), {"a", "b", "c"}, "chars");
    checkString(call(vm, module, findFn(module, "strAt"), {stringArg("abc"), intArg(1)}, "strAt"), "b", "strAt");
    checkString(call(vm, module, findFn(module, "strAt"), {stringArg("abc"), intArg(9)}, "strAt"), "", "strAt out of range");
    checkString(call(vm, module, findFn(module, "strLeft"), {stringArg("hello"), intArg(2)}, "strLeft"), "he", "strLeft");
    checkString(call(vm, module, findFn(module, "strRight"), {stringArg("hello"), intArg(2)}, "strRight"), "lo", "strRight");
    checkString(call(vm, module, findFn(module, "strTake"), {stringArg("hello"), intArg(3)}, "strTake"), "hel", "strTake");
    checkString(call(vm, module, findFn(module, "strDrop"), {stringArg("hello"), intArg(2)}, "strDrop"), "llo", "strDrop");
    checkString(call(vm, module, findFn(module, "strSlice"), {stringArg("hello"), intArg(1), intArg(4)}, "strSlice"), "ell", "strSlice");
    checkString(call(vm, module, findFn(module, "strSlice"), {stringArg("hello"), intArg(-3), intArg(-1)}, "strSlice negative"), "ll", "strSlice negative");
    checkString(call(vm, module, findFn(module, "strBefore"), {stringArg("a=b=c"), stringArg("=")}, "strBefore"), "a", "strBefore");
    checkString(call(vm, module, findFn(module, "strAfter"), {stringArg("a=b=c"), stringArg("=")}, "strAfter"), "b=c", "strAfter");
    checkString(call(vm, module, findFn(module, "strBetween"), {stringArg("<tag>"), stringArg("<"), stringArg(">")}, "strBetween"), "tag", "strBetween");
    checkString(call(vm, module, findFn(module, "strPadCenter"), {stringArg("ab"), intArg(5), stringArg("0")}, "strPadCenter"), "00ab0", "strPadCenter");
    checkString(call(vm, module, findFn(module, "strRepeatChar"), {stringArg("*"), intArg(3)}, "strRepeatChar"), "***", "strRepeatChar");
    checkString(call(vm, module, findFn(module, "strTruncate"), {stringArg("hello world"), intArg(8)}, "strTruncate"), "hello...", "strTruncate long");
    checkString(call(vm, module, findFn(module, "strTruncate"), {stringArg("abc"), intArg(5)}, "strTruncate"), "abc", "strTruncate short");
    checkString(call(vm, module, findFn(module, "strTruncate"), {stringArg("hello"), intArg(3)}, "strTruncate"), "hel", "strTruncate narrow");
    checkString(call(vm, module, findFn(module, "strTitle"), {stringArg("hello world")}, "strTitle"), "Hello World", "strTitle");
    checkBool(call(vm, module, findFn(module, "strEqualsFold"), {stringArg("AbC"), stringArg("aBc")}, "strEqualsFold"), true, "strEqualsFold");
    checkBool(call(vm, module, findFn(module, "strIsUpper"), {stringArg("ABC")}, "strIsUpper"), true, "strIsUpper");
    checkBool(call(vm, module, findFn(module, "strIsUpper"), {stringArg("AbC")}, "strIsUpper"), false, "strIsUpper mixed");
    checkBool(call(vm, module, findFn(module, "strIsLower"), {stringArg("abc")}, "strIsLower"), true, "strIsLower");
    checkBool(call(vm, module, findFn(module, "strIsDigit"), {stringArg("123")}, "strIsDigit"), true, "strIsDigit");
    checkBool(call(vm, module, findFn(module, "strIsDigit"), {stringArg("12a")}, "strIsDigit"), false, "strIsDigit false");
    checkBool(call(vm, module, findFn(module, "strIsAlpha"), {stringArg("AbC")}, "strIsAlpha"), true, "strIsAlpha");
    checkBool(call(vm, module, findFn(module, "strIsAlpha"), {stringArg("abc1")}, "strIsAlpha"), false, "strIsAlpha false");
    checkBool(call(vm, module, findFn(module, "strIsSpace"), {stringArg(" \t\r\n")}, "strIsSpace"), true, "strIsSpace");
    checkBool(call(vm, module, findFn(module, "strIsSpace"), {stringArg(" a")}, "strIsSpace"), false, "strIsSpace false");
    checkStringArray(vm, call(vm, module, findFn(module, "strWords"), {stringArg("  one two\tthree ")}, "strWords"), {"one", "two", "three"}, "strWords");
    checkStringArray(vm, call(vm, module, findFn(module, "strLines"), {stringArg("a\r\nb\nc")}, "strLines"), {"a", "b", "c"}, "strLines");

    std::cout << "  string new api: ok\n";
}

void testCollectionsNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "collections", module)) return;

    vm::Vm vm;
    const ir::Constant nums = arrayValue(vm, {intArg(10), intArg(20), intArg(30)});
    checkIntArray(vm, call(vm, module, findFn(module, "init"), {nums}, "init"), {10, 20}, "init");
    checkNumber(call(vm, module, findFn(module, "head"), {nums}, "head"), 10, "head");
    checkNumber(call(vm, module, findFn(module, "at"), {nums, intArg(1)}, "at"), 20, "at");
    checkNil(call(vm, module, findFn(module, "at"), {nums, intArg(9)}, "at"), "at out of range");
    checkNumber(call(vm, module, findFn(module, "atOr"), {nums, intArg(9), intArg(99)}, "atOr"), 99, "atOr fallback");
    checkIntArray(vm, call(vm, module, findFn(module, "tail"), {nums}, "tail"), {20, 30}, "tail");

    const ir::Constant repeatedArray = arrayValue(vm, {intArg(1), intArg(2), intArg(3), intArg(2)});
    checkNumber(call(vm, module, findFn(module, "findLast"), {repeatedArray, intArg(2)}, "findLast"), 3, "findLast");
    checkNumber(call(vm, module, findFn(module, "lastIndexOf"), {repeatedArray, intArg(2)}, "lastIndexOf"), 3, "lastIndexOf");
    checkNumber(call(vm, module, findFn(module, "findLast"), {repeatedArray, intArg(9)}, "findLast missing"), -1, "findLast missing");

    checkIntArray(vm, call(vm, module, findFn(module, "repeatItem"), {intArg(7), intArg(3)}, "repeatItem"), {7, 7, 7}, "repeatItem");
    checkIntArray(vm, call(vm, module, findFn(module, "repeatArray"), {arrayValue(vm, {intArg(1), intArg(2)}), intArg(2)}, "repeatArray"), {1, 2, 1, 2}, "repeatArray");
    checkNumber(call(vm, module, findFn(module, "avgOf"), {arrayValue(vm, {intArg(1), intArg(2), intArg(3)})}, "avgOf"), 2, "avgOf");
    checkNumber(call(vm, module, findFn(module, "minOf"), {arrayValue(vm, {intArg(3), intArg(1), intArg(2)})}, "minOf"), 1, "minOf");
    checkNumber(call(vm, module, findFn(module, "maxOf"), {arrayValue(vm, {intArg(3), intArg(1), intArg(2)})}, "maxOf"), 3, "maxOf");
    checkNil(call(vm, module, findFn(module, "minOf"), {arrayValue(vm, {})}, "minOf"), "minOf empty");
    checkNil(call(vm, module, findFn(module, "maxOf"), {arrayValue(vm, {})}, "maxOf"), "maxOf empty");

    checkIntArray(vm, call(vm, module, findFn(module, "insert"), {arrayValue(vm, {intArg(1), intArg(3)}), intArg(1), intArg(2)}, "insert"), {1, 2, 3}, "insert");
    checkIntArray(vm, call(vm, module, findFn(module, "insertAll"), {arrayValue(vm, {intArg(1), intArg(4)}), intArg(1), arrayValue(vm, {intArg(2), intArg(3)})}, "insertAll"), {1, 2, 3, 4}, "insertAll");
    checkIntArray(vm, call(vm, module, findFn(module, "removeAt"), {arrayValue(vm, {intArg(1), intArg(2), intArg(3)}), intArg(1)}, "removeAt"), {1, 3}, "removeAt");
    checkIntArray(vm, call(vm, module, findFn(module, "removeItem"), {arrayValue(vm, {intArg(1), intArg(2), intArg(1)}), intArg(1)}, "removeItem"), {2, 1}, "removeItem");
    checkIntArray(vm, call(vm, module, findFn(module, "compact"), {arrayValue(vm, {intArg(1), nilArg(), intArg(2)})}, "compact"), {1, 2}, "compact");

    const ir::Constant chunks = call(vm, module, findFn(module, "chunk"), {arrayValue(vm, {intArg(1), intArg(2), intArg(3), intArg(4), intArg(5)}), intArg(2)}, "chunk");
    const auto chunkItems = arrayItems(vm, chunks);
    testutil::check(chunkItems.size() == 3, "chunk count");
    if (chunkItems.size() == 3) {
        checkIntArray(vm, chunkItems[0], {1, 2}, "chunk [0]");
        checkIntArray(vm, chunkItems[1], {3, 4}, "chunk [1]");
        checkIntArray(vm, chunkItems[2], {5}, "chunk [2]");
    }

    const ir::Constant zipped = call(vm, module, findFn(module, "zip"), {arrayValue(vm, {intArg(1), intArg(2)}), arrayValue(vm, {intArg(3), intArg(4), intArg(5)})}, "zip");
    const auto zipItems = arrayItems(vm, zipped);
    testutil::check(zipItems.size() == 2, "zip length");
    if (zipItems.size() == 2) {
        checkIntArray(vm, zipItems[0], {1, 3}, "zip [0]");
        checkIntArray(vm, zipItems[1], {2, 4}, "zip [1]");
    }

    const ir::Constant nested = arrayValue(vm, {arrayValue(vm, {intArg(1), intArg(2)}), arrayValue(vm, {intArg(3)}), arrayValue(vm, {intArg(4), intArg(5)})});
    checkIntArray(vm, call(vm, module, findFn(module, "flatten"), {nested}, "flatten"), {1, 2, 3, 4, 5}, "flatten");

    const ir::Constant original = arrayValue(vm, {intArg(1), intArg(2), intArg(3), intArg(4)});
    checkIntArray(vm, call(vm, module, findFn(module, "rotateLeft"), {original, intArg(1)}, "rotateLeft"), {2, 3, 4, 1}, "rotateLeft");
    checkIntArray(vm, call(vm, module, findFn(module, "rotateRight"), {original, intArg(1)}, "rotateRight"), {4, 1, 2, 3}, "rotateRight");
    const ir::Constant swapOriginal = arrayValue(vm, {intArg(1), intArg(2), intArg(3)});
    checkIntArray(vm, call(vm, module, findFn(module, "swap"), {swapOriginal, intArg(0), intArg(2)}, "swap"), {3, 2, 1}, "swap");
    checkIntArray(vm, swapOriginal, {1, 2, 3}, "swap does not mutate");

    std::cout << "  collections new api: ok\n";
}

void testDictNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "dict", module)) return;

    vm::Vm vm;
    const ir::Constant base = dictValue(vm, {{"a", intArg(1)}, {"b", intArg(2)}});
    checkNumber(call(vm, module, findFn(module, "dictGet"), {base, stringArg("a")}, "dictGet"), 1, "dictGet");
    checkNil(call(vm, module, findFn(module, "dictGet"), {base, stringArg("z")}, "dictGet"), "dictGet missing");
    const ir::Constant withC = call(vm, module, findFn(module, "dictSet"), {base, stringArg("c"), intArg(3)}, "dictSet");
    checkNumber(call(vm, module, findFn(module, "dictGet"), {withC, stringArg("c")}, "dictSet"), 3, "dictSet new key");
    checkNumber(call(vm, module, findFn(module, "dictGet"), {base, stringArg("b")}, "dictSet"), 2, "dictSet keeps original");
    const ir::Constant removed = call(vm, module, findFn(module, "dictDelete"), {base, stringArg("a")}, "dictDelete");
    checkBool(call(vm, module, findFn(module, "dHas"), {removed, stringArg("a")}, "dictDelete"), false, "dictDelete removes key");
    checkBool(call(vm, module, findFn(module, "dHas"), {base, stringArg("a")}, "dictDelete"), true, "dictDelete keeps original");

    const ir::Constant entries = call(vm, module, findFn(module, "dictEntries"), {base}, "dictEntries");
    const auto entryItems = arrayItems(vm, entries);
    testutil::check(entryItems.size() == 2, "dictEntries count");
    bool foundA = false;
    for (const ir::Constant& entry : entryItems) {
        const auto pair = arrayItems(vm, entry);
        if (pair.size() == 2 && std::holds_alternative<std::string>(pair[0]) &&
            std::get<std::string>(pair[0]) == "a") {
            checkNumber(pair[1], 1, "dictEntries value");
            foundA = true;
        }
    }
    testutil::check(foundA, "dictEntries contains a");

    const ir::Constant keys = arrayValue(vm, {stringArg("x"), stringArg("y")});
    const ir::Constant fromKeys = call(vm, module, findFn(module, "dictFromKeys"), {keys, intArg(0)}, "dictFromKeys");
    checkNumber(call(vm, module, findFn(module, "dSize"), {fromKeys}, "dictFromKeys"), 2, "dictFromKeys size");
    checkNumber(call(vm, module, findFn(module, "dictGetOr"), {fromKeys, stringArg("y"), intArg(9)}, "dictFromKeys"), 0, "dictFromKeys value");

    const ir::Constant updated = call(vm, module, findFn(module, "dictUpdate"), {base, dictValue(vm, {{"b", intArg(5)}, {"c", intArg(4)}})}, "dictUpdate");
    checkNumber(call(vm, module, findFn(module, "dictGet"), {updated, stringArg("a")}, "dictUpdate"), 1, "dictUpdate keeps a");
    checkNumber(call(vm, module, findFn(module, "dictGet"), {updated, stringArg("b")}, "dictUpdate"), 5, "dictUpdate overrides b");
    checkNumber(call(vm, module, findFn(module, "dictGet"), {updated, stringArg("c")}, "dictUpdate"), 4, "dictUpdate adds c");

    const ir::Constant cloned = call(vm, module, findFn(module, "dictClone"), {base}, "dictClone");
    const ir::Constant changedClone = call(vm, module, findFn(module, "dictSet"), {cloned, stringArg("a"), intArg(9)}, "dictClone");
    checkNumber(call(vm, module, findFn(module, "dictGet"), {cloned, stringArg("a")}, "dictClone"), 1, "dictClone independent");
    checkNumber(call(vm, module, findFn(module, "dictGet"), {changedClone, stringArg("a")}, "dictClone"), 9, "dictClone changed copy");

    const ir::Constant inverted = call(vm, module, findFn(module, "dictInvert"), {base}, "dictInvert");
    checkString(call(vm, module, findFn(module, "dictGet"), {inverted, intArg(1)}, "dictInvert"), "a", "dictInvert value");
    checkBool(call(vm, module, findFn(module, "dictEquals"), {base, call(vm, module, findFn(module, "dictClone"), {base}, "dictEquals")}, "dictEquals"), true, "dictEquals true");
    checkBool(call(vm, module, findFn(module, "dictEquals"), {base, changedClone}, "dictEquals"), false, "dictEquals false");

    const ir::Constant empty = call(vm, module, findFn(module, "dNew"), {}, "dNew");
    checkBool(call(vm, module, findFn(module, "dEmpty"), {empty}, "dEmpty"), true, "dEmpty");
    checkNumber(call(vm, module, findFn(module, "dSize"), {base}, "dSize"), 2, "dSize");
    checkNumber(call(vm, module, findFn(module, "dGet"), {base, stringArg("b"), intArg(0)}, "dGet"), 2, "dGet");
    checkNil(call(vm, module, findFn(module, "dGetRaw"), {base, stringArg("z")}, "dGetRaw"), "dGetRaw missing");
    checkBool(call(vm, module, findFn(module, "dHas"), {base, stringArg("a")}, "dHas"), true, "dHas");
    const ir::Constant dSet = call(vm, module, findFn(module, "dSet"), {base, stringArg("c"), intArg(3)}, "dSet");
    checkNumber(call(vm, module, findFn(module, "dGet"), {dSet, stringArg("c"), intArg(0)}, "dSet"), 3, "dSet");
    const ir::Constant dDel = call(vm, module, findFn(module, "dDel"), {base, stringArg("a")}, "dDel");
    checkBool(call(vm, module, findFn(module, "dHas"), {dDel, stringArg("a")}, "dDel"), false, "dDel");
    testutil::check(arrayItems(vm, call(vm, module, findFn(module, "dKeys"), {base}, "dKeys")).size() == 2, "dKeys");
    testutil::check(arrayItems(vm, call(vm, module, findFn(module, "dVals"), {base}, "dVals")).size() == 2, "dVals");
    testutil::check(arrayItems(vm, call(vm, module, findFn(module, "dEntries"), {base}, "dEntries")).size() == 2, "dEntries");
    checkNumber(call(vm, module, findFn(module, "dSize"), {call(vm, module, findFn(module, "dFromKeys"), {keys, intArg(0)}, "dFromKeys")}, "dFromKeys"), 2, "dFromKeys");
    const ir::Constant dMerged = call(vm, module, findFn(module, "dMerge"), {base, dictValue(vm, {{"c", intArg(3)}})}, "dMerge");
    checkNumber(call(vm, module, findFn(module, "dGet"), {dMerged, stringArg("c"), intArg(0)}, "dMerge"), 3, "dMerge");
    const ir::Constant dUpdated = call(vm, module, findFn(module, "dUpdate"), {base, dictValue(vm, {{"b", intArg(4)}})}, "dUpdate");
    checkNumber(call(vm, module, findFn(module, "dGet"), {dUpdated, stringArg("b"), intArg(0)}, "dUpdate"), 4, "dUpdate");
    testutil::check(call(vm, module, findFn(module, "dEquals"), {base, call(vm, module, findFn(module, "dClone"), {base}, "dClone")}, "dEquals").index() == 1 && isTruthyValue(call(vm, module, findFn(module, "dEquals"), {base, call(vm, module, findFn(module, "dClone"), {base}, "dClone")}, "dEquals")), "dEquals");
    const ir::Constant dInv = call(vm, module, findFn(module, "dInvert"), {base}, "dInvert");
    checkString(call(vm, module, findFn(module, "dGet"), {dInv, intArg(2), stringArg("")}, "dInvert"), "b", "dInvert");

    std::cout << "  dict new api: ok\n";
}

void testFsNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "fs", module)) return;

    vm::Vm vm;
    const std::string dir = tmpDir() + "/api";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = dir + "/a.txt";
    const std::string copyPath = dir + "/b.txt";
    const std::string movePath = dir + "/c.txt";
    const std::string emptyPath = dir + "/empty.txt";
    const std::string missingPath = dir + "/missing.txt";

    testutil::check(isTruthyValue(call(vm, module, findFn(module, "fWrite"), {stringArg(path), stringArg("hello")}, "fWrite")), "fWrite");
    testutil::check(isTruthyValue(call(vm, module, findFn(module, "fExists"), {stringArg(path)}, "fExists")), "fExists");
    checkString(call(vm, module, findFn(module, "fRead"), {stringArg(path)}, "fRead"), "hello", "fRead");
    checkString(call(vm, module, findFn(module, "readOr"), {stringArg(missingPath), stringArg("fallback")}, "readOr"), "fallback", "readOr fallback");
    testutil::check(isTruthyValue(call(vm, module, findFn(module, "appendFile"), {stringArg(path), stringArg(" world")}, "appendFile")), "appendFile");
    checkString(call(vm, module, findFn(module, "fRead"), {stringArg(path)}, "appendFile"), "hello world", "appendFile content");
    checkBool(call(vm, module, findFn(module, "isEmptyFile"), {stringArg(path)}, "isEmptyFile"), false, "isEmptyFile nonempty");
    testutil::check(isTruthyValue(call(vm, module, findFn(module, "fWrite"), {stringArg(emptyPath), stringArg("")}, "empty fWrite")), "empty fWrite");
    checkBool(call(vm, module, findFn(module, "isEmptyFile"), {stringArg(emptyPath)}, "isEmptyFile"), true, "isEmptyFile empty");
    checkBool(call(vm, module, findFn(module, "isEmptyFile"), {stringArg(missingPath)}, "isEmptyFile"), true, "isEmptyFile missing");
    const ir::Constant listing = call(vm, module, findFn(module, "fList"), {stringArg(dir)}, "fList");
    testutil::check(std::holds_alternative<std::string>(listing), "fList returns string");
    testutil::check(isTruthyValue(call(vm, module, findFn(module, "copyFile"), {stringArg(path), stringArg(copyPath)}, "copyFile")), "copyFile");
    checkString(call(vm, module, findFn(module, "fRead"), {stringArg(copyPath)}, "copyFile"), "hello world", "copyFile content");
    testutil::check(isTruthyValue(call(vm, module, findFn(module, "moveFile"), {stringArg(copyPath), stringArg(movePath)}, "moveFile")), "moveFile");
    testutil::check(!isTruthyValue(call(vm, module, findFn(module, "fExists"), {stringArg(copyPath)}, "fExists copy")), "moveFile removes source");
    testutil::check(isTruthyValue(call(vm, module, findFn(module, "fExists"), {stringArg(movePath)}, "fExists moved")), "moveFile creates target");
    testutil::check(isTruthyValue(call(vm, module, findFn(module, "fRemove"), {stringArg(movePath)}, "fRemove")), "fRemove");
    testutil::check(!isTruthyValue(call(vm, module, findFn(module, "fExists"), {stringArg(movePath)}, "fExists removed")), "fRemove removes file");
    std::filesystem::remove_all(dir);

    std::cout << "  fs new api: ok\n";
}

void testRandomNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "random", module)) return;

    vm::Vm vm;
    call(vm, module, findFn(module, "seed"), {intArg(123)}, "seed");
    const ir::Constant real = call(vm, module, findFn(module, "rand"), {}, "rand");
    const auto* realValue = std::get_if<double>(&real);
    testutil::check(realValue != nullptr && *realValue >= 0.0 && *realValue < 1.0, "rand range");
    const ir::Constant rangeRoll = call(vm, module, findFn(module, "randRange"), {intArg(1), intArg(6)}, "randRange");
    const auto* rangeValue = std::get_if<std::int64_t>(&rangeRoll);
    testutil::check(rangeValue != nullptr && *rangeValue >= 1 && *rangeValue <= 6, "randRange range");
    const ir::Constant intRoll = call(vm, module, findFn(module, "randInt"), {intArg(1), intArg(6)}, "randInt");
    const auto* intValue = std::get_if<std::int64_t>(&intRoll);
    testutil::check(intValue != nullptr && *intValue >= 1 && *intValue <= 6, "randInt range");
    const ir::Constant floatRoll = call(vm, module, findFn(module, "randFloat"), {}, "randFloat");
    const auto* floatValue = std::get_if<double>(&floatRoll);
    testutil::check(floatValue != nullptr && *floatValue >= 0.0 && *floatValue < 1.0, "randFloat range");
    testutil::check(std::holds_alternative<bool>(call(vm, module, findFn(module, "randBool"), {}, "randBool")), "randBool type");
    checkBool(call(vm, module, findFn(module, "chance"), {doubleArg(1.0)}, "chance"), true, "chance 1");
    checkBool(call(vm, module, findFn(module, "chance"), {doubleArg(0.0)}, "chance"), false, "chance 0");

    const ir::Constant values = arrayValue(vm, {intArg(10), intArg(20), intArg(30), intArg(40)});
    const ir::Constant chosen = call(vm, module, findFn(module, "choose"), {values}, "choose");
    const auto* chosenValue = std::get_if<std::int64_t>(&chosen);
    testutil::check(chosenValue != nullptr && *chosenValue >= 10 && *chosenValue <= 40, "choose value");
    const ir::Constant sample = call(vm, module, findFn(module, "sample"), {values, intArg(2)}, "sample");
    testutil::check(arrayItems(vm, sample).size() == 2, "sample length");
    const ir::Constant many = call(vm, module, findFn(module, "pickMany"), {values, intArg(9)}, "pickMany");
    testutil::check(arrayItems(vm, many).size() == 4, "pickMany clamps length");
    testutil::check(arrayItems(vm, call(vm, module, findFn(module, "sample"), {values, intArg(0)}, "sample")).empty(), "sample zero length");
    checkNil(call(vm, module, findFn(module, "choose"), {arrayValue(vm, {})}, "choose"), "choose empty is nil");

    std::cout << "  random new api: ok\n";
}

void testTimeNew() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "time", module)) return;

    vm::Vm vm;
    const ir::Constant now = call(vm, module, findFn(module, "now"), {}, "now");
    testutil::check(std::holds_alternative<double>(now), "now numeric");
    const ir::Constant millis = call(vm, module, findFn(module, "millis"), {}, "millis");
    testutil::check(std::holds_alternative<double>(millis) && std::get<double>(millis) >= 0.0, "millis nonnegative");
    const ir::Constant seconds = call(vm, module, findFn(module, "seconds"), {}, "seconds");
    testutil::check(std::holds_alternative<double>(seconds) && std::get<double>(seconds) >= 0.0, "seconds nonnegative");
    const double start = std::get<double>(millis);
    call(vm, module, findFn(module, "sleep"), {intArg(5)}, "sleep");
    const ir::Constant elapsed = call(vm, module, findFn(module, "elapsed"), {doubleArg(start)}, "elapsed");
    testutil::check(std::holds_alternative<double>(elapsed) && std::get<double>(elapsed) >= 0.0, "elapsed nonnegative");
    const ir::Constant since = call(vm, module, findFn(module, "since"), {doubleArg(start)}, "since");
    testutil::check(std::holds_alternative<double>(since) && std::get<double>(since) >= 0.0, "since nonnegative");
    call(vm, module, findFn(module, "sleep_ms"), {intArg(0)}, "sleep_ms");

    std::cout << "  time new api: ok\n";
}

void testMemoryAndIo() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule memoryModule;
    if (!loadModule(resolver, "memory", memoryModule)) return;
    vm::Vm vm;
    checkModuleFunctions(memoryModule,
                         {"collect", "collectForce", "lock", "unlock", "isUnlocked",
                          "verify", "allocRaw", "freeRaw"},
                         "memory");
    call(vm, memoryModule, findFn(memoryModule, "collect"), {}, "collect");
    call(vm, memoryModule, findFn(memoryModule, "collectForce"), {}, "collectForce");
    call(vm, memoryModule, findFn(memoryModule, "unlock"), {}, "unlock");
    testutil::check(isTruthyValue(call(vm, memoryModule, findFn(memoryModule, "isUnlocked"), {}, "isUnlocked")), "unlock disables gc");
    call(vm, memoryModule, findFn(memoryModule, "lock"), {}, "lock");
    testutil::check(!isTruthyValue(call(vm, memoryModule, findFn(memoryModule, "isUnlocked"), {}, "isUnlocked")), "lock enables gc");
    const ir::Constant verified = call(vm, memoryModule, findFn(memoryModule, "verify"), {}, "verify");
    testutil::check(std::holds_alternative<bool>(verified) || std::holds_alternative<std::int64_t>(verified), "verify returns boolean value");
    const ir::Constant raw = call(vm, memoryModule, findFn(memoryModule, "allocRaw"), {intArg(64)}, "allocRaw");
    const auto* rawValue = std::get_if<std::int64_t>(&raw);
    testutil::check(rawValue != nullptr && *rawValue != 0, "allocRaw returns pointer");
    if (rawValue) call(vm, memoryModule, findFn(memoryModule, "freeRaw"), {ir::Constant{*rawValue}}, "freeRaw");

    ModuleResolver ioResolver({VYX_STDLIB_DIR});
    vm::BytecodeModule ioModule;
    if (!loadModule(ioResolver, "io", ioModule)) return;
    checkModuleFunctions(ioModule,
                         {"println", "say", "sayLn", "blank", "divider", "banner", "kv", "printList"},
                         "io");

    std::cout << "  memory/io new api: ok\n";
}

void testGfxApiExports() {
    ModuleResolver resolver({VYX_STDLIB_DIR});
    vm::BytecodeModule module;
    if (!loadModule(resolver, "gfx", module)) return;
    checkModuleFunctions(module,
                         {"gfxCreate", "gfxOpen", "gfxPoll", "gfxElapsed", "gfxDeltaTime",
                          "gfxShouldClose", "gfxIsOpen", "gfxBackend", "gfxWidth", "gfxHeight",
                          "gfxW", "gfxH", "gfxStart", "gfxFinish", "gfxCam", "gfxCamLook",
                          "gfxLookAt", "gfxMeshCreate", "gfxMeshCube", "gfxMeshQuad",
                          "gfxMeshDestroy", "gfxMaterialLit", "gfxMaterialUnlit",
                          "gfxMaterialDestroy", "gfxSetLightDirection", "gfxSetLightColor",
                          "gfxDraw", "gfxShape", "gfxShapeEx", "gfxShapeFull", "gfxPlane",
                          "gfxSphere", "gfxCylinder", "gfxCone", "gfxTorus", "gfxPlaneEx",
                          "gfxCubeEx", "gfxSphereEx", "gfxCylinderEx", "gfxConeEx",
                          "gfxTorusEx", "gfxBox", "gfxBall", "gfxTube", "gfxRect", "gfxLine",
                          "gfxTri", "gfxCircle", "gfxRing", "gfxPixel", "gfxSquare",
                          "gfxHLine", "gfxVLine", "gfxOutline", "gfxDisk", "gfxRingLine",
                          "gfxCircleLine", "gfxKeyDown", "gfxKeyPressed", "gfxMouseX",
                          "gfxMouseY", "gfxMouseDeltaX", "gfxMouseDeltaY", "gfxMap",
                          "gfxLastError", "gfxSaveBmp"},
                         "gfx");

    std::cout << "  gfx api exports: ok\n";
}

void setHeadlessEnv(bool headless) {
#if defined(_WIN32)
    _putenv_s("VYX_GFX_HEADLESS", headless ? "1" : "");
#else
    if (headless) setenv("VYX_GFX_HEADLESS", "1", 1);
    else unsetenv("VYX_GFX_HEADLESS");
#endif
}

void testCameraLeftRight() {
    const char* previous = std::getenv("VYX_GFX_HEADLESS");
    const bool hadPrevious = previous != nullptr && previous[0] != '\0';
    setHeadlessEnv(true);

    const int app = vyx::gfx::create(320, 240, "Vyx camera test", "software");
    testutil::check(app > 0, "headless software app opens");
    if (app == 0) {
        setHeadlessEnv(hadPrevious);
        return;
    }
    testutil::check(std::strcmp(vyx::gfx::backend(app), "software") == 0, "software backend selected");
    testutil::check(vyx::gfx::width(app) == 320 && vyx::gfx::height(app) == 240, "software app size");

    vyx::gfx::poll(app);
    testutil::check(!vyx::gfx::keyDown(app, "a"), "key not down before input");
    testutil::check(!vyx::gfx::keyPressed(app, "space"), "key not pressed before input");
    testutil::check(vyx::gfx::mouseX(app) == 0.0 && vyx::gfx::mouseY(app) == 0.0, "mouse starts at origin");
    testutil::check(vyx::gfx::mouseDeltaX(app) == 0.0 && vyx::gfx::mouseDeltaY(app) == 0.0, "mouse delta starts at zero");
    testutil::check(vyx::gfx::elapsed(app) >= 0.0, "elapsed is nonnegative");

    const int camera = vyx::gfx::createCamera(60.0, 0.1, 100.0);
    testutil::check(camera > 0, "camera created");
    double leftX = 0.0;
    double leftY = 0.0;
    double leftDepth = 0.0;
    double rightX = 0.0;
    double rightY = 0.0;
    double rightDepth = 0.0;
    double topX = 0.0;
    double topY = 0.0;
    double topDepth = 0.0;
    testutil::check(vyx::gfx::mapPoint(app, camera, 1.0, 0.0, 0.0, &leftX, &leftY, &leftDepth),
                    "map world +X");
    testutil::check(vyx::gfx::mapPoint(app, camera, -1.0, 0.0, 0.0, &rightX, &rightY, &rightDepth),
                    "map world -X");
    testutil::check(vyx::gfx::mapPoint(app, camera, 0.0, 1.0, 0.0, &topX, &topY, &topDepth),
                    "map world +Y");
    testutil::check(leftX < 160.0, "world +X maps to left half of screen");
    testutil::check(rightX > 160.0, "world -X maps to right half of screen");
    testutil::check(topY < 120.0, "world +Y maps to top half of screen");
    testutil::check(std::fabs((leftX + rightX) - 320.0) < 0.01, "left and right map symmetrically");
    testutil::check(leftDepth > 0.0 && leftDepth < 1.0, "camera depth in view range");

    const int mesh = vyx::gfx::createQuadMesh(1.0, 1.0);
    const int red = vyx::gfx::createUnlitMaterial(1.0, 0.0, 0.0);
    const int blue = vyx::gfx::createUnlitMaterial(0.0, 0.0, 1.0);
    testutil::check(mesh > 0 && red > 0 && blue > 0, "quad and materials created");

    vyx::gfx::setLightDirection(app, 0.2, 1.0, -0.5);
    vyx::gfx::setLightColor(app, 1.0, 0.9, 0.8);
    vyx::gfx::beginFrame(app);
    testutil::check(vyx::gfx::deltaTime(app) >= 0.0, "delta time is nonnegative");
    vyx::gfx::clear(app, 0.0, 0.0, 0.0, 1.0);
    vyx::gfx::draw(app, camera, mesh, red, 1.0, 0.0, 0.0);
    vyx::gfx::draw(app, camera, mesh, blue, -1.0, 0.0, 0.0);
    vyx::gfx::endFrame(app);

    const uint8_t* pixels = vyx::gfx::pixels(app);
    testutil::check(pixels != nullptr, "software pixels available");
    if (pixels != nullptr) {
        const int leftPixelX = static_cast<int>(std::lround(leftX));
        const int rightPixelX = static_cast<int>(std::lround(rightX));
        const int sampleY = 120;
        const uint8_t* leftPixel = pixels + ((sampleY * 320 + leftPixelX) * 4);
        const uint8_t* rightPixel = pixels + ((sampleY * 320 + rightPixelX) * 4);
        testutil::check(leftPixel[0] > 150 && leftPixel[2] < 100,
                        "left screen pixel shows red object at world +X");
        testutil::check(rightPixel[2] > 150 && rightPixel[0] < 100,
                        "right screen pixel shows blue object at world -X");
    }

    vyx::gfx::destroyMesh(mesh);
    vyx::gfx::destroyMaterial(red);
    vyx::gfx::destroyMaterial(blue);
    vyx::gfx::destroy(app);
    setHeadlessEnv(hadPrevious);

    std::cout << "  gfx camera left/right: ok\n";
}

}  // namespace

void runStdlibApiTests() {
    testCoreNew();
    testMathNew();
    testStringNew();
    testCollectionsNew();
    testDictNew();
    testFsNew();
    testRandomNew();
    testTimeNew();
    testMemoryAndIo();
    testGfxApiExports();
    testCameraLeftRight();
    std::cout << "stdlib api tests finished\n";
}
