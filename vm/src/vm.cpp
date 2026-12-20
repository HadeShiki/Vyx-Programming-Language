#include "vyx/vm/vm.hpp"

#include "os.h"
#include "vyx/embedding.h"
#include "vyx/gc.h"
#include "vyx/native_abi.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

extern "C" {

uint32_t vyx_native_abi_version(void) {
    return VYX_NATIVE_ABI_VERSION;
}

void vyx_native_register(VyxState* state, const char* name, VyxNativeFn fn,
                         void* user_data) {
    auto* vm = reinterpret_cast<vyx::vm::Vm*>(state);
    vm->registerNativeC(name ? name : "", fn, user_data);
}

}  // extern "C"

namespace vyx::vm {

/* Execution frame. Declared in vyx::vm so the forward declaration in
   vm.hpp names the same type. */
struct Frame {
    const Proto* proto = nullptr;
    std::size_t ip = 0;
    std::vector<ir::Constant> locals;
    std::vector<ir::Constant> regs;
    std::vector<ir::Constant> stack;
    int returnReg = -1;
    /* Upvalue cells owned by this frame's closure.  shared_ptr lets the
       cells outlive the frame when a closure escapes. */
    std::vector<ir::UpvalueCellPtr> upvalues;
};

namespace {

using Value = ir::Constant;

constexpr int kMaxFormatDepth = 64;
constexpr std::uint64_t kMinGcThreshold = 10000;
constexpr std::uint64_t kMaxGcThreshold = 4'000'000;

/* Type of GC objects the VM creates: a byte buffer holding one Constant. */
constexpr size_t kConstantPayload = sizeof(ir::Constant);

void finalizeConstant(void* payload, size_t /*byteSize*/) {
    static_cast<Value*>(payload)->~Constant();
}

static Value nativeMathSqrt(int argc, const Value* argv) {
    if (argc != 1) return Value{std::monostate{}};
    double x = 0;
    if (std::holds_alternative<std::int64_t>(argv[0])) x = static_cast<double>(std::get<std::int64_t>(argv[0]));
    else if (std::holds_alternative<double>(argv[0])) x = std::get<double>(argv[0]);
    else return Value{std::monostate{}};
    return Value(vyxrt_math_sqrt(x));
}

static Value nativeMathSin(int argc, const Value* argv) {
    if (argc != 1) return Value{std::monostate{}};
    double x = 0;
    if (std::holds_alternative<std::int64_t>(argv[0])) x = static_cast<double>(std::get<std::int64_t>(argv[0]));
    else if (std::holds_alternative<double>(argv[0])) x = std::get<double>(argv[0]);
    else return Value{std::monostate{}};
    return Value(vyxrt_math_sin(x));
}

static Value nativeMathCos(int argc, const Value* argv) {
    if (argc != 1) return Value{std::monostate{}};
    double x = 0;
    if (std::holds_alternative<std::int64_t>(argv[0])) x = static_cast<double>(std::get<std::int64_t>(argv[0]));
    else if (std::holds_alternative<double>(argv[0])) x = std::get<double>(argv[0]);
    else return Value{std::monostate{}};
    return Value(vyxrt_math_cos(x));
}

static Value nativeMathPow(int argc, const Value* argv) {
    if (argc != 2) return Value{std::monostate{}};
    double x = 0, y = 0;
    if (std::holds_alternative<std::int64_t>(argv[0])) x = static_cast<double>(std::get<std::int64_t>(argv[0]));
    else if (std::holds_alternative<double>(argv[0])) x = std::get<double>(argv[0]);
    else return Value{std::monostate{}};
    if (std::holds_alternative<std::int64_t>(argv[1])) y = static_cast<double>(std::get<std::int64_t>(argv[1]));
    else if (std::holds_alternative<double>(argv[1])) y = std::get<double>(argv[1]);
    else return Value{std::monostate{}};
    return Value(vyxrt_math_pow(x, y));
}

static Value nativeMathFloor(int argc, const Value* argv) {
    if (argc != 1) return Value{std::monostate{}};
    double x = 0;
    if (std::holds_alternative<std::int64_t>(argv[0])) x = static_cast<double>(std::get<std::int64_t>(argv[0]));
    else if (std::holds_alternative<double>(argv[0])) x = std::get<double>(argv[0]);
    else return Value{std::monostate{}};
    return Value(vyxrt_math_floor(x));
}

static Value nativeMathCeil(int argc, const Value* argv) {
    if (argc != 1) return Value{std::monostate{}};
    double x = 0;
    if (std::holds_alternative<std::int64_t>(argv[0])) x = static_cast<double>(std::get<std::int64_t>(argv[0]));
    else if (std::holds_alternative<double>(argv[0])) x = std::get<double>(argv[0]);
    else return Value{std::monostate{}};
    return Value(vyxrt_math_ceil(x));
}

static Value nativeMathAbs(int argc, const Value* argv) {
    if (argc != 1) return Value{std::monostate{}};
    double x = 0;
    if (std::holds_alternative<std::int64_t>(argv[0])) x = static_cast<double>(std::get<std::int64_t>(argv[0]));
    else if (std::holds_alternative<double>(argv[0])) x = std::get<double>(argv[0]);
    else return Value{std::monostate{}};
    return Value(vyxrt_math_abs(x));
}

static Value nativeTimeNow(int argc, const Value* argv) {
    (void)argc; (void)argv;
    return Value(vyxrt_time_now());
}

static Value nativeTimeSleepMs(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::int64_t>(argv[0])) return Value{std::monostate{}};
    vyxrt_time_sleep_ms(static_cast<int>(std::get<std::int64_t>(argv[0])));
    return Value{std::monostate{}};
}

static Value nativeRandomSeed(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::int64_t>(argv[0])) return Value{std::monostate{}};
    vyxrt_random_seed(static_cast<unsigned long long>(std::get<std::int64_t>(argv[0])));
    return Value{std::monostate{}};
}

static Value nativeRandomInt(int argc, const Value* argv) {
    if (argc != 2 || !std::holds_alternative<std::int64_t>(argv[0]) || !std::holds_alternative<std::int64_t>(argv[1]))
        return Value{std::monostate{}};
    return Value(vyxrt_random_int(std::get<std::int64_t>(argv[0]), std::get<std::int64_t>(argv[1])));
}

static Value nativeRandomDouble(int argc, const Value* argv) {
    (void)argc; (void)argv;
    return Value(vyxrt_random_double());
}

static Value nativeFsExists(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::string>(argv[0]))
        return Value{std::monostate{}};
    return Value(vyxrt_fs_exists(std::get<std::string>(argv[0]).c_str()) ? 1 : 0);
}

static Value nativeFsListDir(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::string>(argv[0]))
        return Value{std::monostate{}};
    char* json = vyxrt_fs_list_dir(std::get<std::string>(argv[0]).c_str());
    Value result(json ? std::string(json) : std::string("[]"));
    std::free(json);
    return result;
}

static Value nativeFsReadFile(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::string>(argv[0]))
        return Value{std::monostate{}};
    char* text = vyxrt_read_file(std::get<std::string>(argv[0]).c_str());
    Value result(text ? std::string(text) : std::string(""));
    std::free(text);
    return result;
}

static Value nativeFsWriteFile(int argc, const Value* argv) {
    if (argc != 2 ||
        !std::holds_alternative<std::string>(argv[0]) ||
        !std::holds_alternative<std::string>(argv[1]))
        return Value{0};
    int ok = vyxrt_write_file(std::get<std::string>(argv[0]).c_str(),
                              std::get<std::string>(argv[1]).c_str());
    return Value(ok ? 1 : 0);
}

static Value nativeFsRemove(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::string>(argv[0]))
        return Value{0};
    int ok = vyxrt_fs_remove(std::get<std::string>(argv[0]).c_str());
    return Value(ok ? 1 : 0);
}

bool isTruthy(const Value& value) {
    if (std::holds_alternative<bool>(value)) return std::get<bool>(value);
    if (std::holds_alternative<std::monostate>(value)) return false;
    if (std::holds_alternative<std::int64_t>(value)) return std::get<std::int64_t>(value) != 0;
    if (std::holds_alternative<double>(value)) return std::get<double>(value) != 0.0;
    if (std::holds_alternative<ir::ArrayValue>(value)) return true;
    if (std::holds_alternative<ir::DictValue>(value)) return true;
    if (std::holds_alternative<ir::ClosureValue>(value)) return true;
    return !std::get<std::string>(value).empty();
}

struct VmError {
    std::string message;
};

struct VmExit {
    int code = 0;
};

bool valuesEqual(VyxGC* gc, const Value& a, const Value& b, int depth) {
    if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<double>(b)) {
        return static_cast<double>(std::get<std::int64_t>(a)) == std::get<double>(b);
    }
    if (std::holds_alternative<double>(a) && std::holds_alternative<std::int64_t>(b)) {
        return std::get<double>(a) == static_cast<double>(std::get<std::int64_t>(b));
    }
    if (std::holds_alternative<ir::ArrayValue>(a) && std::holds_alternative<ir::ArrayValue>(b)) {
        if (depth >= kMaxFormatDepth) return false; /* cyclic or absurdly deep */
        const auto& va = std::get<ir::ArrayValue>(a);
        const auto& vb = std::get<ir::ArrayValue>(b);
        if (va.elements.size() != vb.elements.size()) return false;
        for (std::size_t i = 0; i < va.elements.size(); ++i) {
            const ir::GCHandle ha = va.elements[i];
            const ir::GCHandle hb = vb.elements[i];
            if (ha == ir::kNullHandle || hb == ir::kNullHandle) {
                if (ha != hb) return false;
                continue;
            }
            const Value* ca = static_cast<const Value*>(vyx_gc_payload(gc, ha));
            const Value* cb = static_cast<const Value*>(vyx_gc_payload(gc, hb));
            if (!ca || !cb) return false;
            if (!valuesEqual(gc, *ca, *cb, depth + 1)) return false;
        }
        return true;
    }
    if (std::holds_alternative<ir::DictValue>(a) && std::holds_alternative<ir::DictValue>(b)) {
        if (depth >= kMaxFormatDepth) return false;
        const auto& da = std::get<ir::DictValue>(a);
        const auto& db = std::get<ir::DictValue>(b);
        if (da.entries.size() != db.entries.size()) return false;
        for (const auto& [ka, va] : da.entries) {
            const Value* keyA = static_cast<const Value*>(vyx_gc_payload(gc, ka));
            const Value* valA = static_cast<const Value*>(vyx_gc_payload(gc, va));
            bool matched = false;
            for (const auto& [kb, vb] : db.entries) {
                const Value* keyB = static_cast<const Value*>(vyx_gc_payload(gc, kb));
                if (!keyA || !keyB) continue;
                if (!valuesEqual(gc, *keyA, *keyB, depth + 1)) continue;
                const Value* valB = static_cast<const Value*>(vyx_gc_payload(gc, vb));
                if (!valA || !valB) return false;
                if (!valuesEqual(gc, *valA, *valB, depth + 1)) return false;
                matched = true;
                break;
            }
            if (!matched) return false;
        }
        return true;
    }
    return a == b;
}

bool numeric(const Value& value, double& out) {
    if (std::holds_alternative<std::int64_t>(value)) {
        out = static_cast<double>(std::get<std::int64_t>(value));
        return true;
    }
    if (std::holds_alternative<double>(value)) {
        out = std::get<double>(value);
        return true;
    }
    return false;
}

bool bothInt(const Value& a, const Value& b) {
    return std::holds_alternative<std::int64_t>(a) && std::holds_alternative<std::int64_t>(b);
}

void appendInt(std::string& out, std::int64_t value) {
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

void appendDouble(std::string& out, double value) {
    char buffer[48];
    /* general/6 mirrors the default std::ostream formatting used before. */
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                      std::chars_format::general, 6);
    if (result.ec == std::errc{}) out.append(buffer, result.ptr);
    else out.append("nan");
}

void appendValue(VyxGC* gc, const Value& value, std::string& out, int depth) {
    if (std::holds_alternative<std::monostate>(value)) {
        out.append("nil");
    } else if (std::holds_alternative<bool>(value)) {
        out.append(std::get<bool>(value) ? "true" : "false");
    } else if (std::holds_alternative<std::int64_t>(value)) {
        appendInt(out, std::get<std::int64_t>(value));
    } else if (std::holds_alternative<double>(value)) {
        appendDouble(out, std::get<double>(value));
    } else if (std::holds_alternative<std::string>(value)) {
        out.append(std::get<std::string>(value));
    } else if (std::holds_alternative<ir::DictValue>(value)) {
        const auto& dict = std::get<ir::DictValue>(value);
        if (depth >= kMaxFormatDepth) {
            out.append("{...}");
            return;
        }
        out.push_back('{');
        for (std::size_t i = 0; i < dict.entries.size(); ++i) {
            if (i) out.append(", ");
            const auto [kh, vh] = dict.entries[i];
            const Value* key = kh == ir::kNullHandle
                                   ? nullptr
                                   : static_cast<const Value*>(vyx_gc_payload(gc, kh));
            const Value* element = vh == ir::kNullHandle
                                       ? nullptr
                                       : static_cast<const Value*>(vyx_gc_payload(gc, vh));
            if (!key) out.append("nil");
            else appendValue(gc, *key, out, depth + 1);
            out.append(": ");
            if (!element) out.append("nil");
            else appendValue(gc, *element, out, depth + 1);
        }
        out.push_back('}');
    } else if (std::holds_alternative<ir::ClosureValue>(value)) {
        const auto& cv = std::get<ir::ClosureValue>(value);
        out.append("<closure fn=");
        appendInt(out, cv.fnIndex);
        out.append(" upvalues=");
        appendInt(out, static_cast<std::int64_t>(cv.upvalues.size()));
        out.push_back('>');
    } else {
        const auto& arr = std::get<ir::ArrayValue>(value);
        if (depth >= kMaxFormatDepth) {
            out.append("[...]");
            return;
        }
        out.push_back('[');
        for (std::size_t i = 0; i < arr.elements.size(); ++i) {
            if (i) out.append(", ");
            const ir::GCHandle h = arr.elements[i];
            if (h == ir::kNullHandle) {
                out.append("nil");
                continue;
            }
            const Value* element = static_cast<const Value*>(vyx_gc_payload(gc, h));
            if (!element) out.append("<collected>");
            else appendValue(gc, *element, out, depth + 1);
        }
        out.push_back(']');
    }
}

/* Push every handle reachable from `value` onto the work list. */
void pushReachable(const Value& value, std::vector<ir::GCHandle>& work) {
    if (std::holds_alternative<ir::DictValue>(value)) {
        for (const auto& [kh, vh] : std::get<ir::DictValue>(value).entries) {
            if (kh != ir::kNullHandle) work.push_back(kh);
            if (vh != ir::kNullHandle) work.push_back(vh);
        }
        return;
    }
    if (std::holds_alternative<ir::ClosureValue>(value)) {
        const auto& cv = std::get<ir::ClosureValue>(value);
        for (const auto& cell : cv.upvalues) {
            if (cell->closed && cell->closedValue) pushReachable(*cell->closedValue, work);
            if (!cell->closed && cell->ref) pushReachable(*cell->ref, work);
        }
        return;
    }
    if (!std::holds_alternative<ir::ArrayValue>(value)) return;
    for (const ir::GCHandle h : std::get<ir::ArrayValue>(value).elements) {
        if (h != ir::kNullHandle) work.push_back(h);
    }
}

const Value* dictFindValue(VyxGC* gc, const ir::DictValue& dict, const Value& key) {
    for (const auto& [kh, vh] : dict.entries) {
        const Value* existing = static_cast<const Value*>(vyx_gc_payload(gc, kh));
        if (existing && valuesEqual(gc, *existing, key, 0)) {
            return vh == ir::kNullHandle
                       ? nullptr
                       : static_cast<const Value*>(vyx_gc_payload(gc, vh));
        }
    }
    return nullptr;
}

std::size_t utf8Step(const std::string& s, std::size_t i) {
    const auto c = static_cast<unsigned char>(s[i]);
    std::size_t len = 1;
    if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (i + len > s.size()) return 1;
    for (std::size_t j = 1; j < len; ++j) {
        if ((static_cast<unsigned char>(s[i + j]) & 0xC0) != 0x80) return 1;
    }
    return len;
}

std::int64_t utf8Count(const std::string& s) {
    std::int64_t count = 0;
    for (std::size_t i = 0; i < s.size();) {
        i += utf8Step(s, i);
        ++count;
    }
    return count;
}

std::string utf8CharAt(const std::string& s, std::int64_t index) {
    if (index < 0) return "";
    std::int64_t current = 0;
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t step = utf8Step(s, i);
        if (current == index) return s.substr(i, step);
        i += step;
        ++current;
    }
    return "";
}

std::string utf8Substr(const std::string& s, std::int64_t start, std::int64_t length) {
    if (start < 0) start = 0;
    std::size_t i = 0;
    std::int64_t current = 0;
    while (i < s.size() && current < start) {
        i += utf8Step(s, i);
        ++current;
    }
    if (i >= s.size()) return "";
    const std::size_t begin = i;
    std::int64_t taken = 0;
    while (i < s.size() && (length < 0 || taken < length)) {
        i += utf8Step(s, i);
        ++taken;
    }
    return s.substr(begin, i - begin);
}

std::int64_t utf8IndexOf(const std::string& s, const std::string& needle) {
    const std::size_t found = s.find(needle);
    if (found == std::string::npos) return -1;
    return utf8Count(s.substr(0, found));
}

bool dictKeyHashable(const Value& key) {
    return !std::holds_alternative<ir::ArrayValue>(key) &&
           !std::holds_alternative<ir::DictValue>(key) &&
           !std::holds_alternative<ir::ClosureValue>(key);
}

bool dictStoreValue(VyxGC* gc, Value& dictVal, const Value& key, const Value& value) {
    VyxGCHandle valueHandle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
    if (valueHandle == VYX_GC_HANDLE_NULL) return false;
    new (vyx_gc_payload(gc, valueHandle)) Value(value);
    auto& dict = std::get<ir::DictValue>(dictVal);
    for (auto& [kh, vh] : dict.entries) {
        const Value* existing = static_cast<const Value*>(vyx_gc_payload(gc, kh));
        if (existing && valuesEqual(gc, *existing, key, 0)) {
            vh = static_cast<ir::GCHandle>(valueHandle);
            return true;
        }
    }
    VyxGCHandle keyHandle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
    if (keyHandle == VYX_GC_HANDLE_NULL) return false;
    new (vyx_gc_payload(gc, keyHandle)) Value(key);
    dict.entries.push_back(
        {static_cast<ir::GCHandle>(keyHandle), static_cast<ir::GCHandle>(valueHandle)});
    return true;
}

}  // namespace

Vm::Vm() : gc_(vyx_gc_create()) {
    if (gc_) vyx_gc_set_finalizer(gc_, VYX_GC_TYPE_CONSTANT, &finalizeConstant);
    mark_stack_.reserve(256);

    /* Register stdlib native functions callable via Op::CallNative. */
    registerNative("math_sqrt", nativeMathSqrt);
    registerNative("math_sin", nativeMathSin);
    registerNative("math_cos", nativeMathCos);
    registerNative("math_pow", nativeMathPow);
    registerNative("math_floor", nativeMathFloor);
    registerNative("math_ceil", nativeMathCeil);
    registerNative("math_abs", nativeMathAbs);
    registerNative("time_now", nativeTimeNow);
    registerNative("time_sleep_ms", nativeTimeSleepMs);
    registerNative("random_seed", nativeRandomSeed);
    registerNative("random_int", nativeRandomInt);
    registerNative("random_double", nativeRandomDouble);
    registerNative("fs_exists", nativeFsExists);
    registerNative("fs_list_dir", nativeFsListDir);
    registerNative("fs_read_file", nativeFsReadFile);
    registerNative("fs_write_file", nativeFsWriteFile);
    registerNative("fs_remove", nativeFsRemove);
}

Vm::~Vm() {
#if defined(_WIN32)
    for (void* mod : loadedModules_) FreeLibrary(static_cast<HMODULE>(mod));
#else
    for (void* mod : loadedModules_) dlclose(mod);
#endif
    if (gc_) {
        vyx_gc_destroy(gc_);
        gc_ = nullptr;
    }
}

void Vm::registerNative(const std::string& name, NativeFn fn) {
    natives_[name] = fn;
}

/* ------------------------------------------------------------------ */
/* VyxValue <-> ir::Constant conversion (C ABI bridge)                */
/* ------------------------------------------------------------------ */

namespace {

/* The VyxValue slot convention mirrors embedding.cpp's toC/fromC:
   slot 0 = type tag (VyxValueType), slot 1 = payload. */

VyxValueType constantVyType(const ir::Constant& c) {
    if (std::holds_alternative<std::monostate>(c)) return VYX_NIL;
    if (std::holds_alternative<bool>(c)) return VYX_BOOL;
    if (std::holds_alternative<std::int64_t>(c)) return VYX_INT;
    if (std::holds_alternative<double>(c)) return VYX_DOUBLE;
    if (std::holds_alternative<std::string>(c)) return VYX_STRING;
    return VYX_NIL; /* arrays, dicts, closures not yet supported via C ABI */
}

void constantToVyxValue(const ir::Constant& c, VyxValue& out) {
    out._slots[0] = static_cast<uintptr_t>(constantVyType(c));
    out._slots[1] = 0;
    out._slots[2] = 0;
    out._slots[3] = 0;
    if (std::holds_alternative<bool>(c))
        out._slots[1] = static_cast<uintptr_t>(std::get<bool>(c) ? 1 : 0);
    else if (std::holds_alternative<std::int64_t>(c))
        out._slots[1] = static_cast<uintptr_t>(std::get<std::int64_t>(c));
    else if (std::holds_alternative<double>(c))
        std::memcpy(&out._slots[1], &std::get<double>(c), sizeof(double));
    else if (std::holds_alternative<std::string>(c))
        out._slots[1] = reinterpret_cast<uintptr_t>(
            const_cast<char*>(std::get<std::string>(c).c_str()));
}

ir::Constant vyxValueToConstant(const VyxValue& v) {
    const VyxValueType type = static_cast<VyxValueType>(v._slots[0]);
    switch (type) {
        case VYX_NIL: return ir::Constant{std::monostate{}};
        case VYX_BOOL: return ir::Constant{static_cast<bool>(v._slots[1] != 0)};
        case VYX_INT: return ir::Constant{static_cast<std::int64_t>(v._slots[1])};
        case VYX_DOUBLE: {
            double d = 0.0;
            std::memcpy(&d, &v._slots[1], sizeof(double));
            return ir::Constant{d};
        }
        case VYX_STRING: {
            const char* s = reinterpret_cast<const char*>(v._slots[1]);
            return ir::Constant{s ? std::string(s) : std::string()};
        }
        default: return ir::Constant{std::monostate{}};
    }
}

}  // namespace

void Vm::registerNativeC(const std::string& name, VyxNativeFn fn, void* user_data) {
    /* Wrap the C ABI calling convention into the VM's NativeFn. */
    natives_[name] = [this, fn, user_data](int argc, const ir::Constant* argv) -> ir::Constant {
        /* Build VyxValue argument array. Arguments live in argv which points
           into VM registers/stack, valid for the duration of this call. */
        std::vector<VyxValue> cargs(static_cast<std::size_t>(argc));
        for (int i = 0; i < argc; ++i)
            constantToVyxValue(argv[static_cast<std::size_t>(i)], cargs[static_cast<std::size_t>(i)]);

        /* VyxState is just the Vm pointer cast to the opaque C type. */
        VyxValue result = fn(reinterpret_cast<VyxState*>(this), argc,
                             argc > 0 ? cargs.data() : nullptr, user_data);
        return vyxValueToConstant(result);
    };
}

bool Vm::loadNativeModule(const std::string& path, std::string& error) {
    void* mod = nullptr;
#if defined(_WIN32)
    mod = LoadLibraryA(path.c_str());
    if (!mod) {
        error = "cannot load native module '" + path + "'";
        return false;
    }
    auto init = reinterpret_cast<VyxNativeModuleInit>(
        GetProcAddress(static_cast<HMODULE>(mod), VYX_NATIVE_INIT_SYMBOL));
    if (!init) {
        FreeLibrary(static_cast<HMODULE>(mod));
        error = "native module '" + path + "' missing symbol '" VYX_NATIVE_INIT_SYMBOL "'";
        return false;
    }
#else
    mod = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!mod) {
        error = "cannot load native module '" + path + "': " + std::string(dlerror());
        return false;
    }
    dlerror(); /* clear */
    auto init = reinterpret_cast<VyxNativeModuleInit>(
        dlsym(mod, VYX_NATIVE_INIT_SYMBOL));
    const char* dlErr = dlerror();
    if (dlErr || !init) {
        dlclose(mod);
        error = "native module '" + path + "' missing symbol '" VYX_NATIVE_INIT_SYMBOL "'";
        return false;
    }
#endif

    const VyxNativeModuleTable* table = init(VYX_NATIVE_ABI_VERSION);
    if (!table) {
#if defined(_WIN32)
        FreeLibrary(static_cast<HMODULE>(mod));
#else
        dlclose(mod);
#endif
        error = "native module '" + path + "' rejected ABI version " +
                std::to_string(VYX_NATIVE_ABI_VERSION);
        return false;
    }
    if (table->abi_version != VYX_NATIVE_ABI_VERSION) {
#if defined(_WIN32)
        FreeLibrary(static_cast<HMODULE>(mod));
#else
        dlclose(mod);
#endif
        error = "native module '" + path + "' ABI version " +
                std::to_string(table->abi_version) +
                ", VM expects " + std::to_string(VYX_NATIVE_ABI_VERSION);
        return false;
    }

    for (uint32_t i = 0; i < table->entry_count; ++i) {
        const VyxNativeEntry& entry = table->entries[i];
        registerNativeC(entry.name ? entry.name : "", entry.fn, entry.user_data);
    }

    /* Keep the module loaded so registered natives remain valid. Freed in ~Vm(). */
    loadedModules_.push_back(mod);
    return true;
}

std::string Vm::format(VyxGC* gc, const ir::Constant& value) {
    std::string out;
    out.reserve(32);
    appendValue(gc, value, out, 0);
    return out;
}

void Vm::collectGarbage(std::vector<Frame>& frames,
                        const std::vector<Proto>& functions) {
    if (!gc_) return;

    mark_stack_.clear();

    for (const Frame& frame : frames) {
        for (const Value& value : frame.locals) pushReachable(value, mark_stack_);
        for (const Value& value : frame.regs) pushReachable(value, mark_stack_);
        for (const Value& value : frame.stack) pushReachable(value, mark_stack_);
        /* Upvalue cells may hold closedValue copies that are not in any
           register; mark them so their inner GC handles stay alive. */
        for (const ir::UpvalueCellPtr& cell : frame.upvalues) {
            if (cell->closed && cell->closedValue) pushReachable(*cell->closedValue, mark_stack_);
            if (!cell->closed && cell->ref) pushReachable(*cell->ref, mark_stack_);
        }
    }
    for (const Proto& proto : functions) {
        for (const Value& value : proto.constants) pushReachable(value, mark_stack_);
    }

    /* Iterative trace: vyx_gc_mark reports whether the object was newly
       marked, so cycles terminate without recursion. */
    while (!mark_stack_.empty()) {
        const ir::GCHandle handle = mark_stack_.back();
        mark_stack_.pop_back();
        if (!vyx_gc_mark(gc_, handle)) continue;
        const Value* payload = static_cast<const Value*>(vyx_gc_payload(gc_, handle));
        if (payload) pushReachable(*payload, mark_stack_);
    }

    vyx_gc_collect(gc_);
    instructions_since_gc_ = 0;

    /* Grow the interval with the live set: small heaps keep short pauses,
       large heaps avoid spending all their time in the collector. */
    const std::uint64_t live = static_cast<std::uint64_t>(vyx_gc_count(gc_));
    const std::uint64_t bytes = static_cast<std::uint64_t>(vyx_gc_allocated(gc_));
    std::uint64_t next = kMinGcThreshold + live * 8 + bytes / 16;
    if (next < kMinGcThreshold) next = kMinGcThreshold;
    if (next > kMaxGcThreshold) next = kMaxGcThreshold;
    gc_threshold_ = next;
}

bool Vm::run(const BytecodeModule& module, std::string& error) {
    return runSession(module, {}, nullptr, nullptr, error);
}

bool Vm::runSession(const BytecodeModule& module,
                    const std::vector<ir::Constant>& initialLocals,
                    std::vector<ir::Constant>* finalLocals,
                    std::vector<ir::Constant>* finalRegs,
                    std::string& error) {
    debugModule_ = &module;
    if (module.mainIndex < 0 || module.mainIndex >= static_cast<int>(module.functions.size())) {
        error = "invalid main function index in bundle";
        return false;
    }
    if (!gc_) {
        error = "collector unavailable";
        return false;
    }

    frames_.reserve(16);

    auto pushFrame = [&](int fnIndex, std::vector<Value> args, int returnReg,
                         std::vector<ir::UpvalueCellPtr> upvalues = {}) -> bool {
        if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) return false;
        const Proto& proto = module.functions[static_cast<std::size_t>(fnIndex)];
        Frame frame;
        frame.proto = &proto;
        frame.locals.assign(static_cast<std::size_t>(std::max(0, proto.localCount)),
                            Value{std::monostate{}});
        /* At least one register so regAt() always has a valid fallback. */
        frame.regs.assign(static_cast<std::size_t>(std::max(1, proto.regCount)),
                          Value{std::monostate{}});
        for (std::size_t i = 0; i < args.size() && i < frame.locals.size(); ++i) {
            frame.locals[i] = std::move(args[i]);
        }
        frame.returnReg = returnReg;
        frame.upvalues = std::move(upvalues);
        frames_.push_back(std::move(frame));
        return true;
    };

    const bool keepFrames = resuming_ && !frames_.empty();
    if (!debugPaused_ && !keepFrames) {
        frames_.clear();
        if (!pushFrame(module.mainIndex, {}, -1)) {
            error = "invalid main function";
            return false;
        }
    }
    for (std::size_t i = 0; i < initialLocals.size() && i < frames_.back().locals.size(); ++i) {
        frames_.back().locals[i] = initialLocals[i];
    }

    auto regAt = [](Frame& frame, int index) -> Value& {
        /* Never resizes: the register file is sized from the proto up front.
           Out-of-range indices clamp so a malformed bundle cannot dangle. */
        if (index < 0) index = 0;
        const int last = static_cast<int>(frame.regs.size()) - 1;
        if (index > last) index = last;
        return frame.regs[static_cast<std::size_t>(index)];
    };

    /* Unchecked register access: the compiler only emits valid register
       indices, so skip the clamping bounds check in hot paths. */
    auto regAtUnchecked = [](Frame& frame, int index) -> Value& {
        return frame.regs[static_cast<std::size_t>(index)];
    };

    handlers_.clear();
    currentError_.clear();
    exitCode_.reset();
    instructions_since_gc_ = 0;
    gc_threshold_ = kMinGcThreshold;
    std::uint64_t bytes_at_last_gc = vyx_gc_allocated(gc_);

    try {
    while (!frames_.empty()) {
        if (debugPaused_) return true;

        Frame& frame = frames_.back();

        /* Check breakpoint at the instruction about to execute. */
        int fnIndex = -1;
        for (std::size_t i = 0; i < module.functions.size(); ++i) {
            if (&module.functions[i] == frame.proto) {
                fnIndex = static_cast<int>(i);
                break;
            }
        }
        if (fnIndex >= 0 && debugBreakpoints_.count({fnIndex, frame.ip})) {
            if (resumeSkip_ && *resumeSkip_ == std::make_pair(fnIndex, frame.ip)) {
                resumeSkip_.reset();
            } else {
                debugPaused_ = true;
                pauseKind_ = PauseKind::Breakpoint;
                stepOverDepth_ = kNoStepDepth;
                stepOutDepth_ = kNoStepDepth;
                return true;
            }
        }

        const Proto& proto = *frame.proto;
        const Inst* code = proto.code.data();
        const std::size_t codeSize = proto.code.size();

        if (frame.ip >= codeSize) {
            if (frames_.size() == 1) {
                if (finalLocals) *finalLocals = frame.locals;
                if (finalRegs) *finalRegs = frame.regs;
            }
            frames_.pop_back();
            while (!handlers_.empty() && handlers_.back().frameDepth > frames_.size())
                handlers_.pop_back();
            if (stepOutDepth_ != kNoStepDepth && !frames_.empty() && frames_.size() < stepOutDepth_) {
                stepOutDepth_ = kNoStepDepth;
                debugPaused_ = true;
                return true;
            }
            continue;
        }

        const std::size_t currentIp = frame.ip;
        const Inst inst = code[currentIp];
        ++frame.ip;
        ++instructions_since_gc_;

        if (vyx_gc_allocated(gc_) - bytes_at_last_gc >= gc_threshold_) {
            collectGarbage(frames_, module.functions);
            bytes_at_last_gc = vyx_gc_allocated(gc_);
        }

        try {
        auto runtimeError = [&](const char* msg) -> bool {
            VmError fault;
            fault.message = "runtime error in '";
            fault.message += proto.name;
            fault.message += "' at ip=";
            fault.message += std::to_string(static_cast<int>(currentIp));
            fault.message += ": ";
            fault.message += msg;
            throw fault;
        };

        switch (inst.op) {
        case Op::PushConst:
            if (inst.b < 0 || inst.b >= static_cast<int>(proto.constants.size())) {
                return runtimeError("constant pool index out of range");
            }
            regAtUnchecked(frame, inst.a) = proto.constants[static_cast<std::size_t>(inst.b)];
            break;

        case Op::PushReg:
            frame.stack.push_back(regAtUnchecked(frame, inst.a));
            break;

        case Op::LoadLocal: {
            Value value = std::monostate{};
            if (inst.b >= 0 && inst.b < static_cast<int>(frame.locals.size())) {
                value = frame.locals[static_cast<std::size_t>(inst.b)];
            }
            regAtUnchecked(frame, inst.a) = std::move(value);
            break;
        }

        case Op::StoreLocal:
            if (inst.b >= 0) {
                if (inst.b >= static_cast<int>(frame.locals.size())) {
                    frame.locals.resize(static_cast<std::size_t>(inst.b + 1),
                                        Value{std::monostate{}});
                }
                frame.locals[static_cast<std::size_t>(inst.b)] = regAtUnchecked(frame, inst.a);
            }
            break;

        case Op::Add:
        case Op::Sub:
        case Op::Mul:
        case Op::Div:
        case Op::Mod: {
            Value left = regAtUnchecked(frame, inst.b);
            Value right = regAtUnchecked(frame, inst.c);
            Value result;
            if (inst.op == Op::Add && std::holds_alternative<std::string>(left) &&
                std::holds_alternative<std::string>(right)) {
                result = std::get<std::string>(left) + std::get<std::string>(right);
            } else if (bothInt(left, right) && inst.op != Op::Div) {
                const std::int64_t a = std::get<std::int64_t>(left);
                const std::int64_t b = std::get<std::int64_t>(right);
                const std::uint64_t ua = static_cast<std::uint64_t>(a);
                const std::uint64_t ub = static_cast<std::uint64_t>(b);
                if (inst.op == Op::Add) result = static_cast<std::int64_t>(ua + ub);
                else if (inst.op == Op::Sub) result = static_cast<std::int64_t>(ua - ub);
                else if (inst.op == Op::Mul) result = static_cast<std::int64_t>(ua * ub);
                else {
                    if (b == 0) return runtimeError("division by zero");
                    result = (a == INT64_MIN && b == -1)
                                 ? std::int64_t{0}
                                 : a % b;
                }
            } else {
                double a = 0;
                double b = 0;
                if (!numeric(left, a) || !numeric(right, b)) {
                    return runtimeError("numeric operand expected");
                }
                if (inst.op == Op::Add) result = a + b;
                else if (inst.op == Op::Sub) result = a - b;
                else if (inst.op == Op::Mul) result = a * b;
                else if (inst.op == Op::Div) {
                    if (b == 0.0) return runtimeError("division by zero");
                    result = a / b;
                } else {
                    if (b == 0.0) return runtimeError("division by zero");
                    result = std::fmod(a, b);
                }
                /* Integer / integer that divides exactly stays an integer. */
                if (bothInt(left, right) && inst.op == Op::Div) {
                    const std::int64_t ia = std::get<std::int64_t>(left);
                    const std::int64_t ib = std::get<std::int64_t>(right);
                    if (ib != 0 && !(ia == INT64_MIN && ib == -1) && ia % ib == 0)
                        result = ia / ib;
                }
            }
            regAtUnchecked(frame, inst.a) = std::move(result);
            break;
        }

        case Op::Negate: {
            const Value& value = regAtUnchecked(frame, inst.b);
            if (std::holds_alternative<std::int64_t>(value)) {
                regAtUnchecked(frame, inst.a) =
                    static_cast<std::int64_t>(0ULL - static_cast<std::uint64_t>(std::get<std::int64_t>(value)));
                break;
            }
            if (std::holds_alternative<double>(value)) {
                regAtUnchecked(frame, inst.a) = -std::get<double>(value);
                break;
            }
            return runtimeError("cannot negate value");
        }

        case Op::Not:
            regAtUnchecked(frame, inst.a) = !isTruthy(regAtUnchecked(frame, inst.b));
            break;

        case Op::Equal:
            regAtUnchecked(frame, inst.a) = valuesEqual(gc_, regAtUnchecked(frame, inst.b), regAtUnchecked(frame, inst.c), 0);
            break;

        case Op::NotEqual:
            regAtUnchecked(frame, inst.a) = !valuesEqual(gc_, regAtUnchecked(frame, inst.b), regAtUnchecked(frame, inst.c), 0);
            break;

        case Op::Less:
        case Op::Greater:
        case Op::LessEqual:
        case Op::GreaterEqual: {
            double a = 0;
            double b = 0;
            if (!numeric(regAtUnchecked(frame, inst.b), a) || !numeric(regAtUnchecked(frame, inst.c), b)) {
                return runtimeError("comparison needs numeric operands");
            }
            bool out = false;
            if (inst.op == Op::Less) out = a < b;
            else if (inst.op == Op::Greater) out = a > b;
            else if (inst.op == Op::LessEqual) out = a <= b;
            else out = a >= b;
            regAtUnchecked(frame, inst.a) = out;
            break;
        }

        case Op::And:
            regAtUnchecked(frame, inst.a) = isTruthy(regAtUnchecked(frame, inst.b)) && isTruthy(regAtUnchecked(frame, inst.c));
            break;

        case Op::Or:
            regAtUnchecked(frame, inst.a) = isTruthy(regAtUnchecked(frame, inst.b)) || isTruthy(regAtUnchecked(frame, inst.c));
            break;

        case Op::NewArray: {
            double size = 0;
            if (!numeric(regAtUnchecked(frame, inst.b), size) || size < 0) {
                return runtimeError("invalid array size");
            }
            ir::ArrayValue array;
            array.elements.assign(static_cast<std::size_t>(size), ir::kNullHandle);
            regAtUnchecked(frame, inst.a) = std::move(array);
            break;
        }

        case Op::ArrayGet: {
            const Value& container = regAtUnchecked(frame, inst.b);
            if (std::holds_alternative<ir::DictValue>(container)) {
                const Value& key = regAtUnchecked(frame, inst.c);
                if (!dictKeyHashable(key)) return runtimeError("unhashable dictionary key");
                const Value* found =
                    dictFindValue(gc_, std::get<ir::DictValue>(container), key);
                regAtUnchecked(frame, inst.a) = found ? *found : Value{std::monostate{}};
                break;
            }
            if (!std::holds_alternative<ir::ArrayValue>(container)) {
                return runtimeError("index a non-array value");
            }
            const auto& array = std::get<ir::ArrayValue>(container);
            double raw = 0;
            if (!numeric(regAtUnchecked(frame, inst.c), raw)) return runtimeError("array index must be numeric");
            const std::int64_t index = static_cast<std::int64_t>(raw);
            if (index < 0 || index >= static_cast<std::int64_t>(array.elements.size())) {
                return runtimeError("array index out of bounds");
            }
            const ir::GCHandle handle = array.elements[static_cast<std::size_t>(index)];
            if (handle == ir::kNullHandle) {
                regAtUnchecked(frame, inst.a) = Value{std::monostate{}};
            } else {
                const Value* element = static_cast<const Value*>(vyx_gc_payload(gc_, handle));
                if (!element) return runtimeError("array element has been collected");
                regAtUnchecked(frame, inst.a) = *element;
            }
            break;
        }

        case Op::ArraySet: {
            Value& container = regAtUnchecked(frame, inst.a);
            if (std::holds_alternative<ir::DictValue>(container)) {
                const Value& key = regAtUnchecked(frame, inst.b);
                if (!dictKeyHashable(key)) return runtimeError("unhashable dictionary key");
                if (!dictStoreValue(gc_, container, key, regAtUnchecked(frame, inst.c)))
                    return runtimeError("out of memory");
                break;
            }
            if (!std::holds_alternative<ir::ArrayValue>(container)) {
                return runtimeError("set element of a non-array value");
            }
            auto& array = std::get<ir::ArrayValue>(container);
            double raw = 0;
            if (!numeric(regAtUnchecked(frame, inst.b), raw)) return runtimeError("array index must be numeric");
            const std::int64_t index = static_cast<std::int64_t>(raw);
            if (index < 0 || index >= static_cast<std::int64_t>(array.elements.size())) {
                return runtimeError("array index out of bounds");
            }
            const VyxGCHandle handle = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, kConstantPayload);
            if (handle == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
            void* payload = vyx_gc_payload(gc_, handle);
            new (payload) Value(regAtUnchecked(frame, inst.c));
            array.elements[static_cast<std::size_t>(index)] = static_cast<ir::GCHandle>(handle);
            break;
        }

        case Op::ArrayLen: {
            const Value& container = regAtUnchecked(frame, inst.b);
            if (std::holds_alternative<std::string>(container)) {
                regAtUnchecked(frame, inst.a) = utf8Count(std::get<std::string>(container));
                break;
            }
            if (!std::holds_alternative<ir::ArrayValue>(container)) {
                return runtimeError("length of a non-array value");
            }
            regAtUnchecked(frame, inst.a) =
                static_cast<std::int64_t>(std::get<ir::ArrayValue>(container).elements.size());
            break;
        }

        case Op::ArraySlice: {
            const Value& container = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<ir::ArrayValue>(container)) {
                return runtimeError("slice of a non-array value");
            }
            double d = 0;
            if (!numeric(regAtUnchecked(frame, inst.c), d)) return runtimeError("slice length must be numeric");
            ir::ArrayValue sliced = std::get<ir::ArrayValue>(container);
            std::int64_t keep = static_cast<std::int64_t>(d);
            if (keep < 0) keep = 0;
            if (keep < static_cast<std::int64_t>(sliced.elements.size()))
                sliced.elements.resize(static_cast<std::size_t>(keep));
            regAtUnchecked(frame, inst.a) = std::move(sliced);
            break;
        }

        case Op::GetField: {
            const Value& container = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<ir::ArrayValue>(container)) {
                return runtimeError("field access on non-struct value");
            }
            const auto& array = std::get<ir::ArrayValue>(container);
            const std::int64_t index = inst.c;
            if (index < 0 || index >= static_cast<std::int64_t>(array.elements.size())) {
                return runtimeError("struct field index out of bounds");
            }
            const ir::GCHandle handle = array.elements[static_cast<std::size_t>(index)];
            if (handle == ir::kNullHandle) {
                regAtUnchecked(frame, inst.a) = Value{std::monostate{}};
            } else {
                const Value* field = static_cast<const Value*>(vyx_gc_payload(gc_, handle));
                if (!field) return runtimeError("struct field has been collected");
                regAtUnchecked(frame, inst.a) = *field;
            }
            break;
        }

        case Op::SetField: {
            Value& container = regAtUnchecked(frame, inst.a);
            if (!std::holds_alternative<ir::ArrayValue>(container)) {
                return runtimeError("field assignment on non-struct value");
            }
            auto& array = std::get<ir::ArrayValue>(container);
            const std::int64_t index = inst.b;
            if (index < 0 || index >= static_cast<std::int64_t>(array.elements.size())) {
                return runtimeError("struct field index out of bounds");
            }
            const VyxGCHandle handle = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, kConstantPayload);
            if (handle == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
            void* payload = vyx_gc_payload(gc_, handle);
            new (payload) Value(regAtUnchecked(frame, inst.c));
            array.elements[static_cast<std::size_t>(index)] = static_cast<ir::GCHandle>(handle);
            break;
        }

        case Op::Jump:
            frame.ip = static_cast<std::size_t>(std::max(0, inst.a));
            break;

        case Op::JumpIfFalse:
            if (!isTruthy(regAtUnchecked(frame, inst.a))) frame.ip = static_cast<std::size_t>(std::max(0, inst.b));
            break;

        case Op::JumpIfTrue:
            if (isTruthy(regAtUnchecked(frame, inst.a))) frame.ip = static_cast<std::size_t>(std::max(0, inst.b));
            break;

        case Op::Call: {
            const int fnIndex = inst.b;
            const int argc = inst.c;
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) {
                return runtimeError("invalid function call");
            }
            if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                return runtimeError("stack underflow in call");
            }
            if (frames_.size() >= 8192) {
                return runtimeError("call stack overflow");
            }
            std::vector<Value> args;
            args.reserve(static_cast<std::size_t>(argc));
            const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
            for (int i = 0; i < argc; ++i) args.push_back(std::move(frame.stack[base + static_cast<std::size_t>(i)]));
            frame.stack.resize(base);
            const int dst = inst.a;
            if (!pushFrame(fnIndex, std::move(args), dst)) return runtimeError("invalid function call");
            break;
        }
        case Op::CallNative: {
            const int argc = inst.b;
            if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                return runtimeError("stack underflow in native call");
            }
            const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
            std::vector<Value> args;
            args.reserve(static_cast<std::size_t>(argc));
            for (int i = 0; i < argc; ++i) args.push_back(std::move(frame.stack[base + static_cast<std::size_t>(i)]));
            frame.stack.resize(base);
            const int nameIndex = inst.a;
            if (nameIndex < 0 || nameIndex >= static_cast<int>(proto.constants.size())) {
                return runtimeError("invalid native function name");
            }
            const Value& nameVal = proto.constants[static_cast<std::size_t>(nameIndex)];
            if (!std::holds_alternative<std::string>(nameVal)) {
                return runtimeError("native function name must be a string");
            }
            const std::string& name = std::get<std::string>(nameVal);
            auto found = natives_.find(name);
            if (found == natives_.end()) {
                std::string msg = "native function not found: " + name;
                return runtimeError(msg.c_str());
            }
            const int dst = inst.c;
            Value result = found->second(static_cast<int>(args.size()), args.data());
            regAtUnchecked(frame, dst) = std::move(result);
            break;
        }

        case Op::Print: {
            const Value& value = regAtUnchecked(frame, inst.a);
            if (std::holds_alternative<std::string>(value)) {
                vyxrt_print_str(std::get<std::string>(value).c_str());
            } else if (std::holds_alternative<std::int64_t>(value)) {
                vyxrt_print_int(std::get<std::int64_t>(value));
            } else if (std::holds_alternative<double>(value)) {
                vyxrt_print_double(std::get<double>(value));
            } else if (std::holds_alternative<bool>(value)) {
                vyxrt_print_int(std::get<bool>(value) ? 1 : 0);
            } else if (std::holds_alternative<ir::ArrayValue>(value) ||
                       std::holds_alternative<ir::DictValue>(value)) {
                vyxrt_print_str(format(gc_, value).c_str());
            } else {
                vyxrt_print_str("nil");
            }
            break;
        }

        case Op::ReadLine: {
            char* line = vyxrt_read_line();
            regAtUnchecked(frame, inst.a) = ir::Constant(line ? std::string(line) : std::string());
            std::free(line);
            break;
        }

        case Op::ReadInt:
            regAtUnchecked(frame, inst.a) = static_cast<std::int64_t>(vyxrt_read_int());
            break;

        case Op::ReadDouble:
            regAtUnchecked(frame, inst.a) = vyxrt_read_double();
            break;

        case Op::ReadFile: {
            const Value& path = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<std::string>(path))
                return runtimeError("readFile path must be a string");
            char* contents = vyxrt_read_file(std::get<std::string>(path).c_str());
            regAtUnchecked(frame, inst.a) =
                ir::Constant(contents ? std::string(contents) : std::string());
            std::free(contents);
            break;
        }

        case Op::WriteFile: {
            const Value& path = regAtUnchecked(frame, inst.b);
            const Value& text = regAtUnchecked(frame, inst.c);
            if (!std::holds_alternative<std::string>(path) ||
                !std::holds_alternative<std::string>(text))
                return runtimeError("writeFile arguments must be strings");
            regAtUnchecked(frame, inst.a) = vyxrt_write_file(std::get<std::string>(path).c_str(),
                                                     std::get<std::string>(text).c_str()) != 0;
            break;
        }

        case Op::Closure: {
            const int fnIndex = inst.b;
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) {
                return runtimeError("invalid closure target");
            }
            const Proto& proto = module.functions[static_cast<std::size_t>(fnIndex)];
            ir::ClosureValue cv;
            cv.fnIndex = fnIndex;
            cv.upvalues.reserve(proto.upvalues.size());
            for (const ir::Upvalue& desc : proto.upvalues) {
                ir::UpvalueCellPtr cell = std::make_shared<ir::UpvalueCell>();
                if (desc.isLocal) {
                    if (static_cast<std::size_t>(desc.regOrSlot) >= frame.locals.size()) {
                        return runtimeError("invalid upvalue reference");
                    }
                    cell->ref = &frame.locals[static_cast<std::size_t>(desc.regOrSlot)];
                } else {
                    if (static_cast<std::size_t>(desc.regOrSlot) < frame.upvalues.size()) {
                        cell = frame.upvalues[static_cast<std::size_t>(desc.regOrSlot)];
                    } else {
                        return runtimeError("invalid upvalue reference");
                    }
                }
                cv.upvalues.push_back(cell);
                frame.upvalues.push_back(cell);
            }
            regAtUnchecked(frame, inst.a) = ir::Constant(std::move(cv));
            break;
        }

        case Op::GetUpvalue: {
            const std::size_t idx = static_cast<std::size_t>(inst.b);
            if (idx >= frame.upvalues.size()) {
                return runtimeError("upvalue index out of range");
            }
            const ir::UpvalueCellPtr& cell = frame.upvalues[idx];
            if (cell->closed) {
                regAtUnchecked(frame, inst.a) =
                    cell->closedValue ? *cell->closedValue : Value{std::monostate{}};
            } else if (cell->ref) {
                regAtUnchecked(frame, inst.a) = *cell->ref;
            } else {
                regAtUnchecked(frame, inst.a) = Value{std::monostate{}};
            }
            break;
        }

        case Op::SetUpvalue: {
            const std::size_t idx = static_cast<std::size_t>(inst.a);
            if (idx >= frame.upvalues.size()) {
                return runtimeError("upvalue index out of range");
            }
            const ir::UpvalueCellPtr& cell = frame.upvalues[idx];
            const Value& val = regAtUnchecked(frame, inst.b);
            if (cell->closed) {
                if (cell->closedValue) *cell->closedValue = val;
                else cell->closedValue = new Value(val);
            } else if (cell->ref) {
                *cell->ref = val;
            }
            break;
        }

        case Op::CloseUpvalue: {
            for (ir::UpvalueCellPtr& cell : frame.upvalues) {
                if (!cell->closed && cell->ref) {
                    cell->closedValue = new Value(*cell->ref);
                    cell->closed = true;
                    cell->ref = nullptr;
                }
            }
            break;
        }

        case Op::CallClosure: {
            const Value& closureVal = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<ir::ClosureValue>(closureVal)) {
                return runtimeError("call on non-closure value");
            }
            const ir::ClosureValue& cv = std::get<ir::ClosureValue>(closureVal);
            const int fnIndex = cv.fnIndex;
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) {
                return runtimeError("invalid closure function");
            }
            const int argc = inst.c;
            if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                return runtimeError("stack underflow in call");
            }
            if (frames_.size() >= 8192) {
                return runtimeError("call stack overflow");
            }
            std::vector<Value> args;
            args.reserve(static_cast<std::size_t>(argc));
            const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
            for (int i = 0; i < argc; ++i) args.push_back(std::move(frame.stack[base + static_cast<std::size_t>(i)]));
            frame.stack.resize(base);
            const int dst = inst.a;
            if (!pushFrame(fnIndex, std::move(args), dst, cv.upvalues)) return runtimeError("invalid closure call");
            break;
        }

        case Op::Move:
            regAtUnchecked(frame, inst.a) = regAtUnchecked(frame, inst.b);
            break;

        case Op::StrLen: {
            const Value& v = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<std::string>(v)) return runtimeError("strLen on non-string");
            regAtUnchecked(frame, inst.a) = utf8Count(std::get<std::string>(v));
            break;
        }

        case Op::StrCharAt: {
            const Value& v = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<std::string>(v)) return runtimeError("strCharAt on non-string");
            double d = 0;
            if (!numeric(regAtUnchecked(frame, inst.c), d)) return runtimeError("strCharAt index must be numeric");
            const std::string& s = std::get<std::string>(v);
            std::int64_t idx = static_cast<std::int64_t>(d);
            regAtUnchecked(frame, inst.a) =
                ir::Constant(utf8CharAt(s, idx));
            break;
        }

        case Op::StrSubstr: {
            const int argc = inst.b;
            if (argc != 3 || frame.stack.size() < 3) return runtimeError("stack underflow in strSubstr");
            const std::size_t base = frame.stack.size() - 3;
            Value sVal = std::move(frame.stack[base]);
            Value startVal = std::move(frame.stack[base + 1]);
            Value lenVal = std::move(frame.stack[base + 2]);
            frame.stack.resize(base);
            if (!std::holds_alternative<std::string>(sVal)) return runtimeError("strSubstr on non-string");
            double sd = 0, ld = 0;
            if (!numeric(startVal, sd) || !numeric(lenVal, ld)) return runtimeError("strSubstr bounds must be numeric");
            const std::string& s = std::get<std::string>(sVal);
            std::int64_t start = static_cast<std::int64_t>(sd);
            std::int64_t len = static_cast<std::int64_t>(ld);
            regAtUnchecked(frame, inst.a) =
                ir::Constant(utf8Substr(s, start, len));
            break;
        }

        case Op::StrContains: {
            const Value& a = regAtUnchecked(frame, inst.b);
            const Value& b = regAtUnchecked(frame, inst.c);
            if (!std::holds_alternative<std::string>(a) || !std::holds_alternative<std::string>(b))
                return runtimeError("strContains on non-string");
            regAtUnchecked(frame, inst.a) = std::get<std::string>(a).find(std::get<std::string>(b)) != std::string::npos;
            break;
        }

        case Op::StrIndexOf: {
            const Value& a = regAtUnchecked(frame, inst.b);
            const Value& b = regAtUnchecked(frame, inst.c);
            if (!std::holds_alternative<std::string>(a) || !std::holds_alternative<std::string>(b))
                return runtimeError("strIndexOf on non-string");
            regAtUnchecked(frame, inst.a) =
                utf8IndexOf(std::get<std::string>(a), std::get<std::string>(b));
            break;
        }

        case Op::StrSplit: {
            const Value& a = regAtUnchecked(frame, inst.b);
            const Value& b = regAtUnchecked(frame, inst.c);
            if (!std::holds_alternative<std::string>(a) || !std::holds_alternative<std::string>(b))
                return runtimeError("strSplit on non-string");
            const std::string& s = std::get<std::string>(a);
            const std::string& sep = std::get<std::string>(b);
            std::vector<std::string> parts;
            if (sep.empty()) {
                parts.push_back(s);
            } else {
                std::size_t pos = 0;
                for (;;) {
                    std::size_t found = s.find(sep, pos);
                    if (found == std::string::npos) {
                        parts.push_back(s.substr(pos));
                        break;
                    }
                    parts.push_back(s.substr(pos, found - pos));
                    pos = found + sep.size();
                }
            }
            ir::ArrayValue arr;
            arr.elements.reserve(parts.size());
            for (const std::string& part : parts) {
                VyxGCHandle h = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                if (h == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                new (vyx_gc_payload(gc_, h)) ir::Constant(part);
                arr.elements.push_back(static_cast<ir::GCHandle>(h));
            }
            regAtUnchecked(frame, inst.a) = std::move(arr);
            break;
        }

        case Op::DictNew:
            regAtUnchecked(frame, inst.a) = ir::DictValue{};
            break;

        case Op::DictGet: {
            const Value& dictVal = regAtUnchecked(frame, inst.b);
            const Value& key = regAtUnchecked(frame, inst.c);
            if (!std::holds_alternative<ir::DictValue>(dictVal))
                return runtimeError("dictGet on non-dict value");
            if (!dictKeyHashable(key)) return runtimeError("unhashable dictionary key");
            const Value* found = dictFindValue(gc_, std::get<ir::DictValue>(dictVal), key);
            regAtUnchecked(frame, inst.a) = found ? *found : Value{std::monostate{}};
            break;
        }

        case Op::DictHas: {
            const Value& dictVal = regAtUnchecked(frame, inst.b);
            const Value& key = regAtUnchecked(frame, inst.c);
            if (!std::holds_alternative<ir::DictValue>(dictVal))
                return runtimeError("dictHas on non-dict value");
            if (!dictKeyHashable(key)) return runtimeError("unhashable dictionary key");
            regAtUnchecked(frame, inst.a) =
                dictFindValue(gc_, std::get<ir::DictValue>(dictVal), key) != nullptr;
            break;
        }

        case Op::DictLen: {
            const Value& dictVal = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<ir::DictValue>(dictVal))
                return runtimeError("dictLen on non-dict value");
            regAtUnchecked(frame, inst.a) =
                static_cast<std::int64_t>(std::get<ir::DictValue>(dictVal).entries.size());
            break;
        }

        case Op::DictKeys: {
            const Value& dictVal = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<ir::DictValue>(dictVal))
                return runtimeError("dictKeys on non-dict value");
            ir::ArrayValue arr;
            for (const auto& [kh, vh] : std::get<ir::DictValue>(dictVal).entries) {
                (void)vh;
                arr.elements.push_back(kh);
            }
            regAtUnchecked(frame, inst.a) = std::move(arr);
            break;
        }

        case Op::DictSet: {
            Value& dictVal = regAtUnchecked(frame, inst.a);
            const Value& key = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<ir::DictValue>(dictVal))
                return runtimeError("dictSet on non-dict value");
            if (!dictKeyHashable(key)) return runtimeError("unhashable dictionary key");
            VyxGCHandle valueHandle =
                vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
            if (valueHandle == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
            new (vyx_gc_payload(gc_, valueHandle)) Value(regAtUnchecked(frame, inst.c));
            auto& dict = std::get<ir::DictValue>(dictVal);
            bool replaced = false;
            for (auto& [kh, vh] : dict.entries) {
                const Value* existing = static_cast<const Value*>(vyx_gc_payload(gc_, kh));
                if (existing && valuesEqual(gc_, *existing, key, 0)) {
                    vh = static_cast<ir::GCHandle>(valueHandle);
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                VyxGCHandle keyHandle =
                    vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                if (keyHandle == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                new (vyx_gc_payload(gc_, keyHandle)) Value(key);
                dict.entries.push_back(
                    {static_cast<ir::GCHandle>(keyHandle), static_cast<ir::GCHandle>(valueHandle)});
            }
            break;
        }

        case Op::PushHandler:
            handlers_.push_back(Handler{frames_.size(),
                                         static_cast<std::size_t>(std::max(0, inst.a)),
                                         frame.stack.size()});
            break;

        case Op::PopHandler:
            if (!handlers_.empty()) handlers_.pop_back();
            break;

        case Op::LoadError:
            regAtUnchecked(frame, inst.a) = ir::Constant(currentError_);
            break;

        case Op::ExitCall: {
            double d = 0;
            if (!numeric(regAtUnchecked(frame, inst.a), d)) return runtimeError("exit code must be numeric");
            throw VmExit{static_cast<int>(d)};
        }

        case Op::Return: {
            /* Close upvalues that point into this frame's registers so
               closures that escape keep seeing the captured values. */
            for (ir::UpvalueCellPtr& cell : frame.upvalues) {
                if (!cell->closed && cell->ref) {
                    cell->closedValue = new Value(*cell->ref);
                    cell->closed = true;
                    cell->ref = nullptr;
                }
            }
            Value result = inst.a >= 0 ? regAtUnchecked(frame, inst.a) : Value{std::monostate{}};
            const int dst = frame.returnReg;
            if (frames_.size() == 1) {
                if (finalLocals) *finalLocals = frame.locals;
                if (finalRegs) *finalRegs = frame.regs;
            }
            frames_.pop_back();
            while (!handlers_.empty() && handlers_.back().frameDepth > frames_.size())
                handlers_.pop_back();
            if (!frames_.empty() && dst >= 0) regAt(frames_.back(), dst) = std::move(result);
            break;
        }

        case Op::Halt:
            if (!frames_.empty() && frames_.size() == 1) {
                if (finalLocals) *finalLocals = frames_.back().locals;
                if (finalRegs) *finalRegs = frames_.back().regs;
            }
            return true;
        case Op::Breakpoint:
            debugPaused_ = true;
            stepOverDepth_ = kNoStepDepth;
            stepOutDepth_ = kNoStepDepth;
            return true;
        }
        if (!frames_.empty()) {
            if (stepOverDepth_ != kNoStepDepth && frames_.size() == stepOverDepth_ &&
                frames_.back().ip != stepOverStartIp_) {
                stepOverDepth_ = kNoStepDepth;
                debugPaused_ = true;
                return true;
            }
            if (stepOutDepth_ != kNoStepDepth && frames_.size() < stepOutDepth_) {
                stepOutDepth_ = kNoStepDepth;
                debugPaused_ = true;
                pauseKind_ = PauseKind::Step;
                return true;
            }
        }
        if (debugStepInto_) {
            debugPaused_ = true;
            pauseKind_ = PauseKind::Step;
            stepOverDepth_ = kNoStepDepth;
            stepOutDepth_ = kNoStepDepth;
            return true;
        }
        } catch (const VmError& fault) {
            if (handlers_.empty()) {
                error = fault.message;
                return false;
            }
            Handler handler = handlers_.back();
            handlers_.pop_back();
            while (frames_.size() > handler.frameDepth) {
                Frame& dying = frames_.back();
                for (auto& cell : dying.upvalues) {
                    if (!cell->closed && cell->ref) {
                        cell->closedValue = new Value(*cell->ref);
                        cell->closed = true;
                        cell->ref = nullptr;
                    }
                }
                frames_.pop_back();
            }
            if (frames_.empty()) {
                error = fault.message;
                return false;
            }
            Frame& target = frames_.back();
            target.stack.resize(handler.stackSize);
            target.ip = handler.catchIp;
            currentError_ = fault.message;
        }
    }
    } catch (const VmExit& quit) {
        exitCode_ = quit.code;
        if (!frames_.empty()) {
            if (finalLocals) *finalLocals = frames_.front().locals;
            if (finalRegs) *finalRegs = frames_.front().regs;
        }
        return true;
    }

    return true;
}

void Vm::setBreakpoint(int fnIndex, std::size_t ip) {
    debugBreakpoints_.emplace(fnIndex, ip);
}

void Vm::clearBreakpoint(int fnIndex, std::size_t ip) {
    debugBreakpoints_.erase({fnIndex, ip});
}

void Vm::clearAllBreakpoints() {
    debugBreakpoints_.clear();
}

void Vm::setStepInto(bool enabled) {
    debugStepInto_ = enabled;
    if (!enabled) {
        stepOverDepth_ = kNoStepDepth;
        stepOutDepth_ = kNoStepDepth;
    }
}

void Vm::setStepOver(bool enabled) {
    if (enabled) {
        debugStepInto_ = false;
        stepOverDepth_ = frames_.empty() ? kNoStepDepth : frames_.size();
        stepOverStartIp_ = frames_.empty() ? 0 : frames_.back().ip;
        stepOutDepth_ = kNoStepDepth;
    } else {
        stepOverDepth_ = kNoStepDepth;
    }
}

void Vm::setStepOut(bool enabled) {
    if (enabled) {
        debugStepInto_ = false;
        stepOverDepth_ = kNoStepDepth;
        stepOutDepth_ = frames_.empty() ? kNoStepDepth : frames_.size();
    } else {
        stepOutDepth_ = kNoStepDepth;
    }
}

bool Vm::isDebugPaused() const {
    return debugPaused_;
}

void Vm::attachDebugModule(const BytecodeModule& module) {
    debugModule_ = &module;
}

bool Vm::debugResume(std::string& error) {
    resuming_ = true;
    debugPaused_ = false;
    if (!debugModule_) {
        resuming_ = false;
        error = "no module to resume";
        return false;
    }
    if (pauseKind_ == PauseKind::Breakpoint && !frames_.empty()) {
        int fnIndex = -1;
        for (int i = 0; i < static_cast<int>(debugModule_->functions.size()); ++i) {
            if (&debugModule_->functions[i] == frames_.back().proto) {
                fnIndex = i;
                break;
            }
        }
        if (fnIndex >= 0) resumeSkip_ = std::make_pair(fnIndex, frames_.back().ip);
    } else {
        resumeSkip_.reset();
    }
    pauseKind_ = PauseKind::None;
    const bool ok = runSession(*debugModule_, {}, nullptr, nullptr, error);
    resuming_ = false;
    return ok;
}

std::size_t Vm::getStackFrameCount() const {
    return frames_.size();
}

std::string Vm::getFrameName(std::size_t frameIndex) const {
    if (frameIndex >= frames_.size()) return "<unknown>";
    if (frames_[frameIndex].proto) return frames_[frameIndex].proto->name;
    return "<unknown>";
}

const std::vector<ir::Constant>* Vm::getFrameLocals(std::size_t frameIndex) const {
    if (frameIndex >= frames_.size()) return nullptr;
    return &frames_[frameIndex].locals;
}

const std::vector<ir::Constant>* Vm::getFrameRegs(std::size_t frameIndex) const {
    if (frameIndex >= frames_.size()) return nullptr;
    return &frames_[frameIndex].regs;
}

std::size_t Vm::getFrameIp(std::size_t frameIndex) const {
    if (frameIndex >= frames_.size()) return 0;
    return frames_[frameIndex].ip;
}

const Proto* Vm::getFrameProto(std::size_t frameIndex) const {
    if (frameIndex >= frames_.size()) return nullptr;
    return frames_[frameIndex].proto;
}

bool Vm::runFunction(const BytecodeModule& module, int fnIndex,
                     const std::vector<ir::Constant>& args,
                     ir::Constant& out, std::string& error) {
    if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) {
        error = "invalid function index";
        return false;
    }
    if (!gc_) {
        error = "collector unavailable";
        return false;
    }

    std::vector<Frame> frames;
    frames.reserve(16);

    auto pushFrame = [&](int fnIndex, std::vector<Value> fargs, int returnReg,
                         std::vector<ir::UpvalueCellPtr> upvalues = {}) -> bool {
        if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) return false;
        const Proto& proto = module.functions[static_cast<std::size_t>(fnIndex)];
        Frame frame;
        frame.proto = &proto;
        frame.locals.assign(static_cast<std::size_t>(std::max(0, proto.localCount)),
                            Value{std::monostate{}});
        frame.regs.assign(static_cast<std::size_t>(std::max(1, proto.regCount)),
                          Value{std::monostate{}});
        for (std::size_t i = 0; i < fargs.size() && i < frame.locals.size(); ++i) {
            frame.locals[i] = std::move(fargs[i]);
        }
        frame.returnReg = returnReg;
        frame.upvalues = std::move(upvalues);
        frames.push_back(std::move(frame));
        return true;
    };

    if (!pushFrame(fnIndex, std::vector<Value>(args.begin(), args.end()), 0)) {
        error = "invalid function";
        return false;
    }

    auto regAt = [](Frame& frame, int index) -> Value& {
        if (index < 0) index = 0;
        const int last = static_cast<int>(frame.regs.size()) - 1;
        if (index > last) index = last;
        return frame.regs[static_cast<std::size_t>(index)];
    };

    auto regAtUnchecked = [](Frame& frame, int index) -> Value& {
        return frame.regs[static_cast<std::size_t>(index)];
    };

    handlers_.clear();
    currentError_.clear();
    exitCode_.reset();
    instructions_since_gc_ = 0;
    gc_threshold_ = kMinGcThreshold;
    std::uint64_t bytes_at_last_gc = vyx_gc_allocated(gc_);

    try {
        auto runtimeError = [&](const char* msg) -> bool {
            VmError fault;
            fault.message = msg;
            throw fault;
        };
        auto compareLess = [&](VyxGC* gc, const Value& a, const Value& b) -> bool {
            (void)gc;
            if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<std::int64_t>(b))
                return std::get<std::int64_t>(a) < std::get<std::int64_t>(b);
            if (std::holds_alternative<double>(a) && std::holds_alternative<double>(b))
                return std::get<double>(a) < std::get<double>(b);
            if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<double>(b))
                return static_cast<double>(std::get<std::int64_t>(a)) < std::get<double>(b);
            if (std::holds_alternative<double>(a) && std::holds_alternative<std::int64_t>(b))
                return std::get<double>(a) < static_cast<double>(std::get<std::int64_t>(b));
            if (std::holds_alternative<std::string>(a) && std::holds_alternative<std::string>(b))
                return std::get<std::string>(a) < std::get<std::string>(b);
            return false;
        };
    while (!frames.empty()) {
        Frame& frame = frames.back();
        const Proto& proto = *frame.proto;
        const Inst* code = proto.code.data();
        const std::size_t codeSize = proto.code.size();

        if (frame.ip >= codeSize) {
            if (frames.size() == 1) {
                out = regAt(frame, 0);
            }
            frames.pop_back();
            while (!handlers_.empty() && handlers_.back().frameDepth > frames.size())
                handlers_.pop_back();
            continue;
        }

        const Inst& inst = code[frame.ip++];
        (void)inst;

        switch (inst.op) {
            case Op::PushConst: {
                if (inst.a < 0 || inst.a >= static_cast<int>(proto.constants.size()))
                    return runtimeError("constant index out of range");
                regAtUnchecked(frame, inst.b) = proto.constants[static_cast<std::size_t>(inst.a)];
                break;
            }
            case Op::PushReg: {
                frame.stack.push_back(regAtUnchecked(frame, inst.a));
                break;
            }
            case Op::LoadLocal: {
                if (inst.b < 0 || inst.b >= static_cast<int>(frame.locals.size()))
                    return runtimeError("local index out of range");
                regAtUnchecked(frame, inst.a) = frame.locals[static_cast<std::size_t>(inst.b)];
                break;
            }
            case Op::StoreLocal: {
                if (inst.b < 0 || inst.b >= static_cast<int>(frame.locals.size()))
                    return runtimeError("local index out of range");
                frame.locals[static_cast<std::size_t>(inst.b)] = regAtUnchecked(frame, inst.a);
                break;
            }
            case Op::Add: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<std::int64_t>(b))
                    regAtUnchecked(frame, inst.a) = std::get<std::int64_t>(a) + std::get<std::int64_t>(b);
                else if (std::holds_alternative<double>(a) && std::holds_alternative<double>(b))
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) + std::get<double>(b);
                else if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<double>(b))
                    regAtUnchecked(frame, inst.a) = static_cast<double>(std::get<std::int64_t>(a)) + std::get<double>(b);
                else if (std::holds_alternative<double>(a) && std::holds_alternative<std::int64_t>(b))
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) + static_cast<double>(std::get<std::int64_t>(b));
                else if (std::holds_alternative<std::string>(a) && std::holds_alternative<std::string>(b))
                    regAtUnchecked(frame, inst.a) = std::get<std::string>(a) + std::get<std::string>(b);
                else
                    return runtimeError("type mismatch in addition");
                break;
            }
            case Op::Sub: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<std::int64_t>(b))
                    regAtUnchecked(frame, inst.a) = std::get<std::int64_t>(a) - std::get<std::int64_t>(b);
                else if (std::holds_alternative<double>(a) && std::holds_alternative<double>(b))
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) - std::get<double>(b);
                else if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<double>(b))
                    regAtUnchecked(frame, inst.a) = static_cast<double>(std::get<std::int64_t>(a)) - std::get<double>(b);
                else if (std::holds_alternative<double>(a) && std::holds_alternative<std::int64_t>(b))
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) - static_cast<double>(std::get<std::int64_t>(b));
                else
                    return runtimeError("type mismatch in subtraction");
                break;
            }
            case Op::Mul: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<std::int64_t>(b))
                    regAtUnchecked(frame, inst.a) = std::get<std::int64_t>(a) * std::get<std::int64_t>(b);
                else if (std::holds_alternative<double>(a) && std::holds_alternative<double>(b))
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) * std::get<double>(b);
                else if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<double>(b))
                    regAtUnchecked(frame, inst.a) = static_cast<double>(std::get<std::int64_t>(a)) * std::get<double>(b);
                else if (std::holds_alternative<double>(a) && std::holds_alternative<std::int64_t>(b))
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) * static_cast<double>(std::get<std::int64_t>(b));
                else
                    return runtimeError("type mismatch in multiplication");
                break;
            }
            case Op::Div: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<std::int64_t>(b)) {
                    if (std::get<std::int64_t>(b) == 0) return runtimeError("division by zero");
                    regAtUnchecked(frame, inst.a) = std::get<std::int64_t>(a) / std::get<std::int64_t>(b);
                } else if (std::holds_alternative<double>(a) && std::holds_alternative<double>(b)) {
                    if (std::get<double>(b) == 0.0) return runtimeError("division by zero");
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) / std::get<double>(b);
                } else if (std::holds_alternative<std::int64_t>(a) && std::holds_alternative<double>(b)) {
                    if (std::get<double>(b) == 0.0) return runtimeError("division by zero");
                    regAtUnchecked(frame, inst.a) = static_cast<double>(std::get<std::int64_t>(a)) / std::get<double>(b);
                } else if (std::holds_alternative<double>(a) && std::holds_alternative<std::int64_t>(b)) {
                    if (std::get<std::int64_t>(b) == 0) return runtimeError("division by zero");
                    regAtUnchecked(frame, inst.a) = std::get<double>(a) / static_cast<double>(std::get<std::int64_t>(b));
                } else {
                    return runtimeError("type mismatch in division");
                }
                break;
            }
            case Op::Mod: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<std::int64_t>(a) || !std::holds_alternative<std::int64_t>(b))
                    return runtimeError("modulo requires integers");
                if (std::get<std::int64_t>(b) == 0) return runtimeError("modulo by zero");
                regAtUnchecked(frame, inst.a) = std::get<std::int64_t>(a) % std::get<std::int64_t>(b);
                break;
            }
            case Op::Negate: {
                const Value& v = regAtUnchecked(frame, inst.b);
                if (std::holds_alternative<std::int64_t>(v))
                    regAtUnchecked(frame, inst.a) = -std::get<std::int64_t>(v);
                else if (std::holds_alternative<double>(v))
                    regAtUnchecked(frame, inst.a) = -std::get<double>(v);
                else
                    return runtimeError("negate on non-numeric");
                break;
            }
            case Op::Not: {
                const Value& v = regAtUnchecked(frame, inst.b);
                bool truthy = isTruthy(v);
                regAtUnchecked(frame, inst.a) = !truthy;
                break;
            }
            case Op::Equal: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = valuesEqual(gc_, a, b, 0);
                break;
            }
            case Op::NotEqual: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = !valuesEqual(gc_, a, b, 0);
                break;
            }
            case Op::Less: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = compareLess(gc_, a, b);
                break;
            }
            case Op::Greater: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = compareLess(gc_, b, a);
                break;
            }
            case Op::LessEqual: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = !compareLess(gc_, b, a);
                break;
            }
            case Op::GreaterEqual: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = !compareLess(gc_, a, b);
                break;
            }
            case Op::And: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = isTruthy(a) && isTruthy(b);
                break;
            }
            case Op::Or: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                regAtUnchecked(frame, inst.a) = isTruthy(a) || isTruthy(b);
                break;
            }
            case Op::NewArray: {
                const int len = inst.b;
                if (len < 0) return runtimeError("negative array length");
                ir::ArrayValue arr;
                arr.elements.reserve(static_cast<std::size_t>(len));
                for (int i = 0; i < len; ++i) {
                    VyxGCHandle h = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                    if (h == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                    new (vyx_gc_payload(gc_, h)) ir::Constant(regAtUnchecked(frame, inst.c + i));
                    arr.elements.push_back(static_cast<ir::GCHandle>(h));
                }
                regAtUnchecked(frame, inst.a) = std::move(arr);
                break;
            }
            case Op::ArrayGet: {
                const Value& arrVal = regAtUnchecked(frame, inst.b);
                const Value& idxVal = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<ir::ArrayValue>(arrVal)) return runtimeError("index on non-array");
                if (!std::holds_alternative<std::int64_t>(idxVal)) return runtimeError("array index must be integer");
                const auto& arr = std::get<ir::ArrayValue>(arrVal);
                const std::int64_t idx = std::get<std::int64_t>(idxVal);
                if (idx < 0 || idx >= static_cast<std::int64_t>(arr.elements.size()))
                    return runtimeError("array index out of range");
                const Value* el = static_cast<const Value*>(vyx_gc_payload(gc_, arr.elements[static_cast<std::size_t>(idx)]));
                if (!el) return runtimeError("collected array element");
                regAtUnchecked(frame, inst.a) = *el;
                break;
            }
            case Op::ArraySet: {
                Value& arrVal = regAtUnchecked(frame, inst.a);
                const Value& idxVal = regAtUnchecked(frame, inst.b);
                const Value& val = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<ir::ArrayValue>(arrVal)) return runtimeError("set on non-array");
                if (!std::holds_alternative<std::int64_t>(idxVal)) return runtimeError("array index must be integer");
                auto& arr = std::get<ir::ArrayValue>(arrVal);
                const std::int64_t idx = std::get<std::int64_t>(idxVal);
                if (idx < 0 || idx >= static_cast<std::int64_t>(arr.elements.size()))
                    return runtimeError("array index out of range");
                VyxGCHandle h = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                if (h == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                new (vyx_gc_payload(gc_, h)) ir::Constant(val);
                arr.elements[static_cast<std::size_t>(idx)] = h;
                break;
            }
            case Op::ArrayLen: {
                const Value& arrVal = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<ir::ArrayValue>(arrVal)) return runtimeError("len on non-array");
                regAtUnchecked(frame, inst.a) = static_cast<std::int64_t>(std::get<ir::ArrayValue>(arrVal).elements.size());
                break;
            }
            case Op::GetField: {
                const Value& obj = regAtUnchecked(frame, inst.b);
                const Value& key = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<ir::DictValue>(obj)) return runtimeError("field access on non-dict");
                const Value* found = dictFindValue(gc_, std::get<ir::DictValue>(obj), key);
                regAtUnchecked(frame, inst.a) = found ? *found : ir::Constant{std::monostate{}};
                break;
            }
            case Op::SetField: {
                Value& obj = regAtUnchecked(frame, inst.a);
                const Value& key = regAtUnchecked(frame, inst.b);
                const Value& val = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<ir::DictValue>(obj)) return runtimeError("field set on non-dict");
                auto& dict = std::get<ir::DictValue>(obj);
                bool replaced = false;
                for (auto& [kh, vh] : dict.entries) {
                    const Value* existing = static_cast<const Value*>(vyx_gc_payload(gc_, kh));
                    if (existing && valuesEqual(gc_, *existing, key, 0)) {
                        vyx_gc_release(gc_, vh);
                        VyxGCHandle nh = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                        if (nh == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                        new (vyx_gc_payload(gc_, nh)) ir::Constant(val);
                        vh = nh;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) {
                    VyxGCHandle kh = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                    VyxGCHandle vh = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                    if (kh == VYX_GC_HANDLE_NULL || vh == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                    new (vyx_gc_payload(gc_, kh)) ir::Constant(key);
                    new (vyx_gc_payload(gc_, vh)) ir::Constant(val);
                    dict.entries.emplace_back(kh, vh);
                }
                break;
            }
            case Op::Jump: {
                frame.ip = inst.a;
                break;
            }
            case Op::JumpIfFalse: {
                if (!isTruthy(regAtUnchecked(frame, inst.b))) frame.ip = inst.a;
                break;
            }
            case Op::JumpIfTrue: {
                if (isTruthy(regAtUnchecked(frame, inst.b))) frame.ip = inst.a;
                break;
            }
            case Op::Call: {
                const int calleeIndex = inst.b;
                const int argc = inst.c;
                if (calleeIndex < 0 || calleeIndex >= static_cast<int>(module.functions.size())) {
                    return runtimeError("invalid function call");
                }
                if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                    return runtimeError("stack underflow in call");
                }
                if (frames.size() >= 8192) {
                    return runtimeError("call stack overflow");
                }
                std::vector<Value> fargs;
                fargs.reserve(static_cast<std::size_t>(argc));
                const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
                for (int i = 0; i < argc; ++i) fargs.push_back(std::move(frame.stack[base + static_cast<std::size_t>(i)]));
                frame.stack.resize(base);
                const int dst = inst.a;
                if (!pushFrame(calleeIndex, std::move(fargs), dst)) return runtimeError("invalid function call");
                break;
            }
            case Op::CallNative: {
                const int argc = inst.b;
                if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                    return runtimeError("stack underflow in native call");
                }
                const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
                std::vector<Value> args;
                args.reserve(static_cast<std::size_t>(argc));
                for (int i = 0; i < argc; ++i) args.push_back(std::move(frame.stack[base + static_cast<std::size_t>(i)]));
                frame.stack.resize(base);
                const int nameIndex = inst.a;
                if (nameIndex < 0 || nameIndex >= static_cast<int>(proto.constants.size())) {
                    return runtimeError("invalid native function name");
                }
                const Value& nameVal = proto.constants[static_cast<std::size_t>(nameIndex)];
                if (!std::holds_alternative<std::string>(nameVal)) {
                    return runtimeError("native function name must be a string");
                }
                const std::string& name = std::get<std::string>(nameVal);
                auto found = natives_.find(name);
                if (found == natives_.end()) {
                    std::string msg = "native function not found: " + name;
                    return runtimeError(msg.c_str());
                }
                const int dst = inst.c;
                Value result = found->second(static_cast<int>(args.size()), args.data());
                regAtUnchecked(frame, dst) = std::move(result);
                break;
            }
            case Op::Print: {
                const Value& value = regAtUnchecked(frame, inst.a);
                if (std::holds_alternative<std::string>(value)) {
                    vyxrt_print_str(std::get<std::string>(value).c_str());
                } else if (std::holds_alternative<std::int64_t>(value)) {
                    vyxrt_print_int(std::get<std::int64_t>(value));
                } else if (std::holds_alternative<double>(value)) {
                    vyxrt_print_double(std::get<double>(value));
                } else if (std::holds_alternative<bool>(value)) {
                    vyxrt_print_int(std::get<bool>(value) ? 1 : 0);
                } else if (std::holds_alternative<ir::ArrayValue>(value) ||
                           std::holds_alternative<ir::DictValue>(value)) {
                    vyxrt_print_str(format(gc_, value).c_str());
                } else {
                    vyxrt_print_str("nil");
                }
                break;
            }
            case Op::Return: {
                for (ir::UpvalueCellPtr& cell : frame.upvalues) {
                    if (!cell->closed && cell->ref) {
                        cell->closedValue = new Value(*cell->ref);
                        cell->closed = true;
                        cell->ref = nullptr;
                    }
                }
                Value result = inst.a >= 0 ? regAtUnchecked(frame, inst.a) : Value{std::monostate{}};
                if (frames.size() == 1) out = std::move(result);
                frames.pop_back();
                while (!handlers_.empty() && handlers_.back().frameDepth > frames.size())
                    handlers_.pop_back();
                if (!frames.empty() && frame.returnReg >= 0) regAt(frames.back(), frame.returnReg) = std::move(result);
                break;
            }
            case Op::Halt:
                return true;
            case Op::ReadLine: {
                char* line = vyxrt_read_line();
                regAtUnchecked(frame, inst.a) = ir::Constant(line ? std::string(line) : std::string());
                std::free(line);
                break;
            }
            case Op::ReadInt:
                regAtUnchecked(frame, inst.a) = static_cast<std::int64_t>(vyxrt_read_int());
                break;
            case Op::ReadDouble:
                regAtUnchecked(frame, inst.a) = vyxrt_read_double();
                break;
            case Op::StrLen: {
                const Value& v = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<std::string>(v)) return runtimeError("strlen on non-string");
                regAtUnchecked(frame, inst.a) = utf8Count(std::get<std::string>(v));
                break;
            }
            case Op::StrCharAt: {
                const Value& v = regAtUnchecked(frame, inst.b);
                const Value& idx = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<std::string>(v)) return runtimeError("charAt on non-string");
                if (!std::holds_alternative<std::int64_t>(idx)) return runtimeError("charAt index must be integer");
                regAtUnchecked(frame, inst.a) = utf8CharAt(std::get<std::string>(v), std::get<std::int64_t>(idx));
                break;
            }
            case Op::StrSubstr: {
                const int argc = inst.b;
                if (argc != 3 || frame.stack.size() < 3) return runtimeError("stack underflow in strSubstr");
                const std::size_t base = frame.stack.size() - 3;
                Value sVal = std::move(frame.stack[base]);
                Value startVal = std::move(frame.stack[base + 1]);
                Value lenVal = std::move(frame.stack[base + 2]);
                frame.stack.resize(base);
                if (!std::holds_alternative<std::string>(sVal)) return runtimeError("strSubstr on non-string");
                double sd = 0, ld = 0;
                if (!numeric(startVal, sd) || !numeric(lenVal, ld)) return runtimeError("strSubstr bounds must be numeric");
                const std::string& s = std::get<std::string>(sVal);
                std::int64_t start = static_cast<std::int64_t>(sd);
                std::int64_t len = static_cast<std::int64_t>(ld);
                regAtUnchecked(frame, inst.a) =
                    ir::Constant(utf8Substr(s, start, len));
                break;
            }
            case Op::StrContains: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<std::string>(a) || !std::holds_alternative<std::string>(b))
                    return runtimeError("strContains on non-string");
                regAtUnchecked(frame, inst.a) = std::get<std::string>(a).find(std::get<std::string>(b)) != std::string::npos;
                break;
            }
            case Op::StrIndexOf: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<std::string>(a) || !std::holds_alternative<std::string>(b))
                    return runtimeError("strIndexOf on non-string");
                regAtUnchecked(frame, inst.a) =
                    utf8IndexOf(std::get<std::string>(a), std::get<std::string>(b));
                break;
            }
            case Op::StrSplit: {
                const Value& a = regAtUnchecked(frame, inst.b);
                const Value& b = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<std::string>(a) || !std::holds_alternative<std::string>(b))
                    return runtimeError("strSplit on non-string");
                const std::string& s = std::get<std::string>(a);
                const std::string& sep = std::get<std::string>(b);
                std::vector<std::string> parts;
                if (sep.empty()) {
                    parts.push_back(s);
                } else {
                    std::size_t pos = 0;
                    for (;;) {
                        std::size_t found = s.find(sep, pos);
                        if (found == std::string::npos) {
                            parts.push_back(s.substr(pos));
                            break;
                        }
                        parts.push_back(s.substr(pos, found - pos));
                        pos = found + sep.size();
                    }
                }
                ir::ArrayValue arr;
                arr.elements.reserve(parts.size());
                for (const std::string& part : parts) {
                    VyxGCHandle h = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                    if (h == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                    new (vyx_gc_payload(gc_, h)) ir::Constant(part);
                    arr.elements.push_back(static_cast<ir::GCHandle>(h));
                }
                regAtUnchecked(frame, inst.a) = std::move(arr);
                break;
            }
            case Op::Move: {
                regAtUnchecked(frame, inst.a) = regAtUnchecked(frame, inst.b);
                break;
            }
            case Op::DictNew: {
                regAtUnchecked(frame, inst.a) = ir::DictValue{};
                break;
            }
            case Op::DictGet: {
                const Value& obj = regAtUnchecked(frame, inst.b);
                const Value& key = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<ir::DictValue>(obj)) return runtimeError("dict get on non-dict");
                const Value* found = dictFindValue(gc_, std::get<ir::DictValue>(obj), key);
                regAtUnchecked(frame, inst.a) = found ? *found : ir::Constant{std::monostate{}};
                break;
            }
            case Op::DictSet: {
                Value& obj = regAtUnchecked(frame, inst.a);
                const Value& key = regAtUnchecked(frame, inst.b);
                const Value& val = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<ir::DictValue>(obj)) return runtimeError("dict set on non-dict");
                auto& dict = std::get<ir::DictValue>(obj);
                bool replaced = false;
                for (auto& [kh, vh] : dict.entries) {
                    const Value* existing = static_cast<const Value*>(vyx_gc_payload(gc_, kh));
                    if (existing && valuesEqual(gc_, *existing, key, 0)) {
                        vyx_gc_release(gc_, vh);
                        VyxGCHandle nh = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                        if (nh == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                        new (vyx_gc_payload(gc_, nh)) ir::Constant(val);
                        vh = nh;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) {
                    VyxGCHandle kh = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                    VyxGCHandle vh = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
                    if (kh == VYX_GC_HANDLE_NULL || vh == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
                    new (vyx_gc_payload(gc_, kh)) ir::Constant(key);
                    new (vyx_gc_payload(gc_, vh)) ir::Constant(val);
                    dict.entries.emplace_back(kh, vh);
                }
                break;
            }
            case Op::DictHas: {
                const Value& obj = regAtUnchecked(frame, inst.b);
                const Value& key = regAtUnchecked(frame, inst.c);
                if (!std::holds_alternative<ir::DictValue>(obj)) return runtimeError("dict has on non-dict");
                const Value* found = dictFindValue(gc_, std::get<ir::DictValue>(obj), key);
                regAtUnchecked(frame, inst.a) = found != nullptr;
                break;
            }
            case Op::DictLen: {
                const Value& obj = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<ir::DictValue>(obj)) return runtimeError("dict len on non-dict");
                regAtUnchecked(frame, inst.a) = static_cast<std::int64_t>(std::get<ir::DictValue>(obj).entries.size());
                break;
            }
            case Op::DictKeys: {
                const Value& obj = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<ir::DictValue>(obj)) return runtimeError("dict keys on non-dict");
                const auto& dict = std::get<ir::DictValue>(obj);
                ir::ArrayValue arr;
                arr.elements.reserve(dict.entries.size());
                for (const auto& [kh, vh] : dict.entries) {
                    arr.elements.push_back(kh);
                }
                regAtUnchecked(frame, inst.a) = std::move(arr);
                break;
            }
            case Op::PushHandler: {
                handlers_.push_back(Handler{frames.size(), static_cast<std::size_t>(inst.a), frame.stack.size()});
                break;
            }
            case Op::PopHandler: {
                if (!handlers_.empty()) handlers_.pop_back();
                break;
            }
            case Op::LoadError: {
                regAtUnchecked(frame, inst.a) = ir::Constant(currentError_);
                break;
            }
            case Op::ExitCall: {
                double d = 0;
                if (!numeric(regAtUnchecked(frame, inst.a), d)) return runtimeError("exit code must be numeric");
                throw VmExit{static_cast<int>(d)};
            }
            case Op::ReadFile: {
                const Value& path = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<std::string>(path)) return runtimeError("readFile path must be a string");
                char* text = vyxrt_read_file(std::get<std::string>(path).c_str());
                regAtUnchecked(frame, inst.a) = ir::Constant(text ? std::string(text) : std::string());
                std::free(text);
                break;
            }
            case Op::WriteFile: {
                const Value& path = regAtUnchecked(frame, inst.a);
                const Value& text = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<std::string>(path) || !std::holds_alternative<std::string>(text))
                    return runtimeError("writeFile arguments must be strings");
                if (!vyxrt_write_file(std::get<std::string>(path).c_str(), std::get<std::string>(text).c_str()))
                    return runtimeError("writeFile failed");
                break;
            }
            case Op::Closure: {
                const int calleeIndex = inst.b;
                if (calleeIndex < 0 || calleeIndex >= static_cast<int>(module.functions.size()))
                    return runtimeError("invalid closure");
                const Proto& target = module.functions[static_cast<std::size_t>(calleeIndex)];
                ir::ClosureValue cv;
                cv.fnIndex = calleeIndex;
                cv.upvalues.reserve(target.upvalues.size());
                for (const ir::Upvalue& uv : target.upvalues) {
                    auto cell = std::make_shared<ir::UpvalueCell>();
                    if (uv.isLocal) {
                        cell->ref = &regAtUnchecked(frame, uv.regOrSlot);
                        cell->closed = false;
                        cell->closedValue = nullptr;
                    } else {
                        const Value& upval = regAtUnchecked(frame, uv.regOrSlot);
                        if (std::holds_alternative<ir::ClosureValue>(upval)) {
                            const auto& parentCv = std::get<ir::ClosureValue>(upval);
                            if (uv.index < 0 || uv.index >= static_cast<int>(parentCv.upvalues.size()))
                                return runtimeError("invalid upvalue index");
                            cell = parentCv.upvalues[static_cast<std::size_t>(uv.index)];
                        } else {
                            return runtimeError("capture of non-closure upvalue");
                        }
                    }
                    cv.upvalues.push_back(std::move(cell));
                }
                regAtUnchecked(frame, inst.a) = std::move(cv);
                break;
            }
            case Op::GetUpvalue: {
                const Value& cv = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<ir::ClosureValue>(cv)) return runtimeError("get upvalue on non-closure");
                const auto& closure = std::get<ir::ClosureValue>(cv);
                if (inst.c < 0 || inst.c >= static_cast<int>(closure.upvalues.size()))
                    return runtimeError("upvalue index out of range");
                const auto& cell = closure.upvalues[static_cast<std::size_t>(inst.c)];
                if (cell->closed) {
                    regAtUnchecked(frame, inst.a) = cell->closedValue ? *cell->closedValue : ir::Constant{std::monostate{}};
                } else if (cell->ref) {
                    regAtUnchecked(frame, inst.a) = *cell->ref;
                } else {
                    regAtUnchecked(frame, inst.a) = ir::Constant{std::monostate{}};
                }
                break;
            }
            case Op::SetUpvalue: {
                const Value& cv = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<ir::ClosureValue>(cv)) return runtimeError("set upvalue on non-closure");
                const auto& closure = std::get<ir::ClosureValue>(cv);
                if (inst.c < 0 || inst.c >= static_cast<int>(closure.upvalues.size()))
                    return runtimeError("upvalue index out of range");
                const auto& cell = closure.upvalues[static_cast<std::size_t>(inst.c)];
                const Value& val = regAtUnchecked(frame, inst.a);
                if (cell->closed) {
                    if (cell->closedValue) *cell->closedValue = val;
                } else if (cell->ref) {
                    *cell->ref = val;
                }
                break;
            }
            case Op::CloseUpvalue: {
                const Value& cv = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<ir::ClosureValue>(cv)) return runtimeError("close upvalue on non-closure");
                const auto& closure = std::get<ir::ClosureValue>(cv);
                for (const auto& cell : closure.upvalues) {
                    if (!cell->closed && cell->ref) {
                        const Value* ref = cell->ref;
                        // Allocate a heap copy
                        cell->closedValue = new Value(*ref);
                        cell->closed = true;
                        cell->ref = nullptr;
                    }
                }
                break;
            }
            case Op::CallClosure: {
                const Value& cv = regAtUnchecked(frame, inst.b);
                if (!std::holds_alternative<ir::ClosureValue>(cv)) return runtimeError("call on non-closure");
                const auto& closure = std::get<ir::ClosureValue>(cv);
                const int argc = inst.c;
                if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                    return runtimeError("stack underflow in call");
                }
                if (frames.size() >= 8192) {
                    return runtimeError("call stack overflow");
                }
                std::vector<Value> fargs;
                fargs.reserve(static_cast<std::size_t>(argc));
                const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
                for (int i = 0; i < argc; ++i) fargs.push_back(std::move(frame.stack[base + static_cast<std::size_t>(i)]));
                frame.stack.resize(base);
                const int dst = inst.a;
                if (!pushFrame(closure.fnIndex, std::move(fargs), dst, closure.upvalues))
                    return runtimeError("invalid closure call");
                break;
            }
            default:
                return runtimeError("unknown opcode");
        }

        ++instructions_since_gc_;
        if (instructions_since_gc_ >= gc_threshold_) {
            collectGarbage(frames, module.functions);
        }
    }
    } catch (const VmError& fault) {
        if (handlers_.empty()) {
            error = fault.message;
            return false;
        }
        Handler handler = handlers_.back();
        handlers_.pop_back();
        while (frames.size() > handler.frameDepth) {
            Frame& dying = frames.back();
            for (auto& cell : dying.upvalues) {
                if (!cell->closed && cell->ref) {
                    cell->closedValue = new Value(*cell->ref);
                    cell->closed = true;
                    cell->ref = nullptr;
                }
            }
            frames.pop_back();
        }
        if (frames.empty()) {
            error = fault.message;
            return false;
        }
        Frame& target = frames.back();
        target.stack.resize(handler.stackSize);
        target.ip = handler.catchIp;
        currentError_ = fault.message;
    } catch (const VmExit& quit) {
        exitCode_ = quit.code;
        return true;
    }

    return true;
}

}  // namespace vyx::vm
