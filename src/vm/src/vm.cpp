#include "vyx/vm/vm.hpp"

#include "vyx/vm/ffi.hpp"
#include "vyx/vm/vm.hpp"
#include "os.h"
#include "gfx.h"
#include "vyx/embedding.h"
#include "vyx/gc.h"
#include "vyx/native_abi.h"
#include "vyx/support/pack.hpp"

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
    int fnIndex = -1;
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
    const std::string& path = std::get<std::string>(argv[0]);
    const std::string& data = std::get<std::string>(argv[1]);
    int ok = vyxrt_write_file_n(path.c_str(), data.data(), data.size());
    return Value(ok ? 1 : 0);
}

static Value nativeStrChr(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::int64_t>(argv[0]))
        return Value{std::monostate{}};
    std::int64_t code = std::get<std::int64_t>(argv[0]);
    if (code < 0 || code > 255) return Value(std::string());
    return Value(std::string(1, static_cast<char>(code)));
}

static Value nativeStrOrd(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::string>(argv[0]))
        return Value{std::monostate{}};
    const std::string& text = std::get<std::string>(argv[0]);
    if (text.empty()) return Value(static_cast<std::int64_t>(-1));
    return Value(static_cast<std::int64_t>(static_cast<unsigned char>(text[0])));
}

static Value nativeFsRemove(int argc, const Value* argv) {
    if (argc != 1 || !std::holds_alternative<std::string>(argv[0]))
        return Value{0};
    int ok = vyxrt_fs_remove(std::get<std::string>(argv[0]).c_str());
    return Value(ok ? 1 : 0);
}

bool isTruthy(const Value& value) {
    if (const auto* b = std::get_if<bool>(&value)) return *b;
    if (const auto* i = std::get_if<std::int64_t>(&value)) return *i != 0;
    if (const auto* d = std::get_if<double>(&value)) return *d != 0.0;
    if (const auto* s = std::get_if<std::string>(&value)) return !s->empty();
    return !std::holds_alternative<std::monostate>(value);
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
    if (const auto* i = std::get_if<std::int64_t>(&value)) {
        out = static_cast<double>(*i);
        return true;
    }
    if (const auto* d = std::get_if<double>(&value)) {
        out = *d;
        return true;
    }
    return false;
}

bool bothInt(const Value& a, const Value& b) {
    return std::get_if<std::int64_t>(&a) != nullptr && std::get_if<std::int64_t>(&b) != nullptr;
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

#ifdef VYX_WITH_GFX
Value nativeGfxCreate(int argc, const Value* argv) {
    double width = 0;
    double height = 0;
    if (argc != 4 || !numeric(argv[0], width) || !numeric(argv[1], height) ||
        !std::holds_alternative<std::string>(argv[2]) ||
        !std::holds_alternative<std::string>(argv[3])) {
        return Value(static_cast<std::int64_t>(0));
    }
    const int handle = vyx::gfx::create(
        static_cast<int>(width), static_cast<int>(height),
        std::get<std::string>(argv[2]).c_str(), std::get<std::string>(argv[3]).c_str());
    return Value(static_cast<std::int64_t>(handle));
}

Value nativeGfxBeginFrame(int argc, const Value* argv) {
    double handle = 0;
    if (argc == 1 && numeric(argv[0], handle)) {
        vyx::gfx::beginFrame(static_cast<int>(handle));
    }
    return Value{std::monostate{}};
}

Value nativeGfxClear(int argc, const Value* argv) {
    double handle = 0;
    double red = 0;
    double green = 0;
    double blue = 0;
    double alpha = 1;
    if (argc != 5 || !numeric(argv[0], handle) || !numeric(argv[1], red) ||
        !numeric(argv[2], green) || !numeric(argv[3], blue) || !numeric(argv[4], alpha)) {
        return Value{std::monostate{}};
    }
    vyx::gfx::clear(static_cast<int>(handle), red, green, blue, alpha);
    return Value{std::monostate{}};
}

Value nativeGfxEndFrame(int argc, const Value* argv) {
    double handle = 0;
    if (argc == 1 && numeric(argv[0], handle)) {
        vyx::gfx::endFrame(static_cast<int>(handle));
    }
    return Value{std::monostate{}};
}

Value nativeGfxLastError(int argc, const Value* argv) {
    (void)argc;
    (void)argv;
    return Value(std::string(vyx::gfx::lastError()));
}

Value nativeGfxCamera(int argc, const Value* argv) {
    double fovDegrees = 0;
    double nearPlane = 0;
    double farPlane = 0;
    if (argc != 3 || !numeric(argv[0], fovDegrees) || !numeric(argv[1], nearPlane) ||
        !numeric(argv[2], farPlane)) {
        return Value(static_cast<std::int64_t>(0));
    }
    const int handle = vyx::gfx::createCamera(fovDegrees, nearPlane, farPlane);
    return Value(static_cast<std::int64_t>(handle));
}

Value nativeGfxCameraLookAt(int argc, const Value* argv) {
    double camera = 0;
    double eyeX = 0;
    double eyeY = 0;
    double eyeZ = 0;
    double targetX = 0;
    double targetY = 0;
    double targetZ = 0;
    if (argc != 7 || !numeric(argv[0], camera) || !numeric(argv[1], eyeX) ||
        !numeric(argv[2], eyeY) || !numeric(argv[3], eyeZ) || !numeric(argv[4], targetX) ||
        !numeric(argv[5], targetY) || !numeric(argv[6], targetZ)) {
        return Value{std::monostate{}};
    }
    vyx::gfx::cameraLookAt(static_cast<int>(camera), eyeX, eyeY, eyeZ, targetX, targetY, targetZ);
    return Value{std::monostate{}};
}

Value nativeGfxMeshCreate(VyxGC* gc, int argc, const Value* argv) {
    if (argc != 2 || !std::holds_alternative<ir::ArrayValue>(argv[0]) ||
        !std::holds_alternative<ir::ArrayValue>(argv[1])) {
        return Value(static_cast<std::int64_t>(0));
    }
    auto readNumbers = [gc](const Value& value, std::vector<double>& out) -> bool {
        const auto& array = std::get<ir::ArrayValue>(value);
        out.reserve(array.elements.size());
        for (const ir::GCHandle handle : array.elements) {
            if (handle == ir::kNullHandle) return false;
            const Value* element = static_cast<const Value*>(vyx_gc_payload(gc, handle));
            double number = 0;
            if (!element || !numeric(*element, number)) return false;
            out.push_back(number);
        }
        return true;
    };
    std::vector<double> vertexNumbers;
    std::vector<double> indexNumbers;
    if (!readNumbers(argv[0], vertexNumbers) || !readNumbers(argv[1], indexNumbers)) {
        return Value(static_cast<std::int64_t>(0));
    }
    if (vertexNumbers.empty() || vertexNumbers.size() % 8 != 0 || indexNumbers.empty() ||
        indexNumbers.size() % 3 != 0) {
        return Value(static_cast<std::int64_t>(0));
    }
    std::vector<float> vertices;
    vertices.reserve(vertexNumbers.size());
    for (const double value : vertexNumbers) vertices.push_back(static_cast<float>(value));
    std::vector<std::uint32_t> indices;
    indices.reserve(indexNumbers.size());
    for (const double value : indexNumbers) {
        if (value < 0) return Value(static_cast<std::int64_t>(0));
        indices.push_back(static_cast<std::uint32_t>(value));
    }
    const int handle = vyx::gfx::createMesh(
        vertices.data(), static_cast<int>(vertices.size() / 8),
        indices.data(), static_cast<int>(indices.size()));
    return Value(static_cast<std::int64_t>(handle));
}

Value nativeGfxMeshCube(int argc, const Value* argv) {
    double size = 0;
    if (argc != 1 || !numeric(argv[0], size)) return Value(static_cast<std::int64_t>(0));
    const int handle = vyx::gfx::createCubeMesh(size);
    return Value(static_cast<std::int64_t>(handle));
}

Value nativeGfxMaterialLit(int argc, const Value* argv) {
    double red = 0;
    double green = 0;
    double blue = 0;
    if (argc != 3 || !numeric(argv[0], red) || !numeric(argv[1], green) ||
        !numeric(argv[2], blue)) {
        return Value(static_cast<std::int64_t>(0));
    }
    const int handle = vyx::gfx::createLitMaterial(red, green, blue);
    return Value(static_cast<std::int64_t>(handle));
}

Value nativeGfxDraw(int argc, const Value* argv) {
    double app = 0;
    double camera = 0;
    double mesh = 0;
    double material = 0;
    double x = 0;
    double y = 0;
    double z = 0;
    if (argc != 7 || !numeric(argv[0], app) || !numeric(argv[1], camera) ||
        !numeric(argv[2], mesh) || !numeric(argv[3], material) || !numeric(argv[4], x) ||
        !numeric(argv[5], y) || !numeric(argv[6], z)) {
        return Value{std::monostate{}};
    }
    vyx::gfx::draw(static_cast<int>(app), static_cast<int>(camera), static_cast<int>(mesh),
                   static_cast<int>(material), x, y, z);
    return Value{std::monostate{}};
}

bool readGfxNumbers(int argc, const Value* argv, int count, double* out) {
    if (argc != count) return false;
    for (int i = 0; i < count; ++i) {
        if (!numeric(argv[i], out[i])) return false;
    }
    return true;
}

Value nativeGfxRect(int argc, const Value* argv) {
    double values[8];
    if (!readGfxNumbers(argc, argv, 8, values)) return Value{std::monostate{}};
    vyx::gfx::rect(static_cast<int>(values[0]), values[1], values[2], values[3], values[4],
                   values[5], values[6], values[7]);
    return Value{std::monostate{}};
}

Value nativeGfxLine(int argc, const Value* argv) {
    double values[8];
    if (!readGfxNumbers(argc, argv, 8, values)) return Value{std::monostate{}};
    vyx::gfx::line(static_cast<int>(values[0]), values[1], values[2], values[3], values[4],
                   values[5], values[6], values[7]);
    return Value{std::monostate{}};
}

Value nativeGfxTri(int argc, const Value* argv) {
    double values[10];
    if (!readGfxNumbers(argc, argv, 10, values)) return Value{std::monostate{}};
    vyx::gfx::tri(static_cast<int>(values[0]), values[1], values[2], values[3], values[4],
                  values[5], values[6], values[7], values[8], values[9]);
    return Value{std::monostate{}};
}

Value nativeGfxCube(int argc, const Value* argv) {
    double values[9];
    if (!readGfxNumbers(argc, argv, 9, values)) return Value{std::monostate{}};
    vyx::gfx::cube(static_cast<int>(values[0]), static_cast<int>(values[1]), values[2], values[3],
                   values[4], values[5], values[6], values[7], values[8]);
    return Value{std::monostate{}};
}

Value nativeGfxShape(int argc, const Value* argv) {
    if (argc != 10 && argc != 13 && argc != 15) return Value{std::monostate{}};
    double values[15];
    if (!readGfxNumbers(argc, argv, argc, values)) return Value{std::monostate{}};
    VyxGfxShape shape;
    memset(&shape, 0, sizeof(shape));
    shape.x = values[3];
    shape.y = values[4];
    shape.z = values[5];
    int color_index = 7;
    if (argc == 10) {
        shape.sx = values[6];
        shape.sy = values[6];
        shape.sz = values[6];
        color_index = 7;
    } else if (argc == 13) {
        shape.rx = values[6];
        shape.ry = values[7];
        shape.rz = values[8];
        shape.sx = values[9];
        shape.sy = values[9];
        shape.sz = values[9];
        color_index = 10;
    } else {
        shape.rx = values[6];
        shape.ry = values[7];
        shape.rz = values[8];
        shape.sx = values[9];
        shape.sy = values[10];
        shape.sz = values[11];
        color_index = 12;
    }
    shape.red = values[color_index];
    shape.green = values[color_index + 1];
    shape.blue = values[color_index + 2];
    vyx::gfx::shape(static_cast<int>(values[0]), static_cast<int>(values[1]),
                    static_cast<int>(values[2]), shape);
    return Value{std::monostate{}};
}

Value nativeGfxCircle(int argc, const Value* argv) {
    double values[7];
    if (!readGfxNumbers(argc, argv, 7, values)) return Value{std::monostate{}};
    vyx::gfx::circle(static_cast<int>(values[0]), values[1], values[2], values[3], values[4],
                     values[5], values[6]);
    return Value{std::monostate{}};
}

Value nativeGfxRing(int argc, const Value* argv) {
    double values[8];
    if (!readGfxNumbers(argc, argv, 8, values)) return Value{std::monostate{}};
    vyx::gfx::ring(static_cast<int>(values[0]), values[1], values[2], values[3], values[4],
                   values[5], values[6], values[7]);
    return Value{std::monostate{}};
}

Value nativeGfxBackend(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(std::string());
    return Value(std::string(vyx::gfx::backend(static_cast<int>(app))));
}

Value nativeGfxWidth(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(static_cast<std::int64_t>(0));
    return Value(static_cast<std::int64_t>(vyx::gfx::width(static_cast<int>(app))));
}

Value nativeGfxHeight(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(static_cast<std::int64_t>(0));
    return Value(static_cast<std::int64_t>(vyx::gfx::height(static_cast<int>(app))));
}

Value nativeGfxSaveBmp(int argc, const Value* argv) {
    double app = 0;
    if (argc != 2 || !numeric(argv[0], app) ||
        !std::holds_alternative<std::string>(argv[1])) {
        return Value(static_cast<std::int64_t>(0));
    }
    const bool ok = vyx::gfx::saveBmp(static_cast<int>(app),
                                      std::get<std::string>(argv[1]).c_str());
    return Value(static_cast<std::int64_t>(ok ? 1 : 0));
}

Value nativeGfxShouldClose(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(false);
    return Value(vyx::gfx::shouldClose(static_cast<int>(app)));
}

Value nativeGfxDestroy(int argc, const Value* argv) {
    double app = 0;
    if (argc == 1 && numeric(argv[0], app)) vyx::gfx::destroy(static_cast<int>(app));
    return Value{std::monostate{}};
}

Value nativeGfxPoll(int argc, const Value* argv) {
    double app = 0;
    if (argc == 1 && numeric(argv[0], app)) vyx::gfx::poll(static_cast<int>(app));
    return Value{std::monostate{}};
}

Value nativeGfxElapsed(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(0.0);
    return Value(vyx::gfx::elapsed(static_cast<int>(app)));
}

Value nativeGfxDeltaTime(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(0.0);
    return Value(vyx::gfx::deltaTime(static_cast<int>(app)));
}

Value nativeGfxMeshQuad(int argc, const Value* argv) {
    double width = 0;
    double height = 0;
    if (argc != 2 || !numeric(argv[0], width) || !numeric(argv[1], height)) {
        return Value(static_cast<std::int64_t>(0));
    }
    return Value(static_cast<std::int64_t>(vyx::gfx::createQuadMesh(width, height)));
}

Value nativeGfxMeshDestroy(int argc, const Value* argv) {
    double mesh = 0;
    if (argc == 1 && numeric(argv[0], mesh)) vyx::gfx::destroyMesh(static_cast<int>(mesh));
    return Value{std::monostate{}};
}

Value nativeGfxMaterialUnlit(int argc, const Value* argv) {
    double red = 0;
    double green = 0;
    double blue = 0;
    if (argc != 3 || !numeric(argv[0], red) || !numeric(argv[1], green) ||
        !numeric(argv[2], blue)) {
        return Value(static_cast<std::int64_t>(0));
    }
    return Value(static_cast<std::int64_t>(vyx::gfx::createUnlitMaterial(red, green, blue)));
}

Value nativeGfxMaterialDestroy(int argc, const Value* argv) {
    double material = 0;
    if (argc == 1 && numeric(argv[0], material)) {
        vyx::gfx::destroyMaterial(static_cast<int>(material));
    }
    return Value{std::monostate{}};
}

Value nativeGfxSetLightDirection(int argc, const Value* argv) {
    double values[4];
    if (!readGfxNumbers(argc, argv, 4, values)) return Value{std::monostate{}};
    vyx::gfx::setLightDirection(static_cast<int>(values[0]), values[1], values[2], values[3]);
    return Value{std::monostate{}};
}

Value nativeGfxSetLightColor(int argc, const Value* argv) {
    double values[4];
    if (!readGfxNumbers(argc, argv, 4, values)) return Value{std::monostate{}};
    vyx::gfx::setLightColor(static_cast<int>(values[0]), values[1], values[2], values[3]);
    return Value{std::monostate{}};
}

Value nativeGfxKeyDown(int argc, const Value* argv) {
    double app = 0;
    if (argc != 2 || !numeric(argv[0], app) ||
        !std::holds_alternative<std::string>(argv[1])) {
        return Value(false);
    }
    return Value(vyx::gfx::keyDown(static_cast<int>(app), std::get<std::string>(argv[1]).c_str()));
}

Value nativeGfxKeyPressed(int argc, const Value* argv) {
    double app = 0;
    if (argc != 2 || !numeric(argv[0], app) ||
        !std::holds_alternative<std::string>(argv[1])) {
        return Value(false);
    }
    return Value(vyx::gfx::keyPressed(static_cast<int>(app), std::get<std::string>(argv[1]).c_str()));
}

Value nativeGfxMouseX(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(0.0);
    return Value(vyx::gfx::mouseX(static_cast<int>(app)));
}

Value nativeGfxMouseY(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(0.0);
    return Value(vyx::gfx::mouseY(static_cast<int>(app)));
}

Value nativeGfxMouseDeltaX(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(0.0);
    return Value(vyx::gfx::mouseDeltaX(static_cast<int>(app)));
}

Value nativeGfxMouseDeltaY(int argc, const Value* argv) {
    double app = 0;
    if (argc != 1 || !numeric(argv[0], app)) return Value(0.0);
    return Value(vyx::gfx::mouseDeltaY(static_cast<int>(app)));
}

Value nativeGfxMap(VyxGC* gc, int argc, const Value* argv) {
    double values[5];
    if (!readGfxNumbers(argc, argv, 5, values)) return Value{std::monostate{}};
    double screenX = 0;
    double screenY = 0;
    double depth = 0;
    if (!vyx::gfx::mapPoint(static_cast<int>(values[0]), static_cast<int>(values[1]), values[2],
                            values[3], values[4], &screenX, &screenY, &depth)) {
        return Value{std::monostate{}};
    }
    ir::ArrayValue result;
    const double numbers[3] = {screenX, screenY, depth};
    for (int i = 0; i < 3; ++i) {
        VyxGCHandle handle = vyx_gc_alloc(gc, VYX_GC_TYPE_CONSTANT, sizeof(ir::Constant));
        if (handle == VYX_GC_HANDLE_NULL) return Value{std::monostate{}};
        new (vyx_gc_payload(gc, handle)) Value(numbers[i]);
        result.elements.push_back(static_cast<ir::GCHandle>(handle));
    }
    return Value(result);
}
#endif

}  // namespace

Vm::Vm() : Vm(VYX_GC_MODE_TRACING) {}

void Vm::markAllFiberRoots(VyxGC* gc) {
    if (!gc) return;
    std::vector<ir::GCHandle> work;
    for (const Fiber& fiber : fibers_) {
        for (const Frame& frame : fiber.frames) {
            for (const Value& v : frame.locals) pushReachable(v, work);
            for (const Value& v : frame.regs) pushReachable(v, work);
            for (const Value& v : frame.stack) pushReachable(v, work);
            for (const ir::UpvalueCellPtr& cell : frame.upvalues) {
                if (cell->closed && cell->closedValue) pushReachable(*cell->closedValue, work);
                if (!cell->closed && cell->ref) pushReachable(*cell->ref, work);
            }
        }
    }
    /* The current fiber's active frames are held in `frames_`, not in `fibers_`. */
    for (const Frame& frame : frames_) {
        for (const Value& v : frame.locals) pushReachable(v, work);
        for (const Value& v : frame.regs) pushReachable(v, work);
        for (const Value& v : frame.stack) pushReachable(v, work);
        for (const ir::UpvalueCellPtr& cell : frame.upvalues) {
            if (cell->closed && cell->closedValue) pushReachable(*cell->closedValue, work);
            if (!cell->closed && cell->ref) pushReachable(*cell->ref, work);
        }
    }
    /* Channel buffers hold Constants with GC handles; mark them too. */
    for (const Channel& ch : channels_) {
        for (std::size_t i = 0; i < ch.count; ++i) {
            std::size_t idx = (ch.head + i) % ch.buffer.size();
            pushReachable(ch.buffer[idx], work);
        }
        /* Blocked senders hold a value waiting to be deposited. */
        /* (sendValue is a Constant copy; mark if the fiber is blocked on send) */
    }
    if (current_module_) {
        for (const Proto& proto : current_module_->functions) {
            for (const Value& v : proto.constants) pushReachable(v, work);
        }
    }
    while (!work.empty()) {
        const ir::GCHandle handle = work.back();
        work.pop_back();
        if (!vyx_gc_mark(gc, handle)) continue;
        const Value* payload = static_cast<const Value*>(vyx_gc_payload(gc, handle));
        if (payload) pushReachable(*payload, work);
    }
}

Vm::Vm(VyxGCMode mode) : gcMode_(mode) {
    gc_ = vyx_gc_create_with_mode(mode);
    if (gc_) {
        vyx_gc_set_finalizer(gc_, VYX_GC_TYPE_CONSTANT, &finalizeConstant);
        vyx_gc_set_mark_roots(gc_, [](VyxGC* gc, void* user_data) {
            static_cast<Vm*>(user_data)->markAllFiberRoots(gc);
        }, this);
    }
    mark_stack_.reserve(256);

    /* Main fiber: index 0, starts runnable. */
    fibers_.emplace_back();
    fibers_[0].state = FiberState::Runnable;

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
    registerNative("pack_standalone", [](int argc, const Value* argv) {
        if (argc != 2) return Value{std::monostate{}};
        if (!std::holds_alternative<std::string>(argv[0]) || !std::holds_alternative<std::string>(argv[1]))
            return Value{std::monostate{}};
        std::string error;
        if (vyx::support::packStandalone(std::get<std::string>(argv[0]), std::get<std::string>(argv[1]), error))
            return Value(static_cast<std::int64_t>(1));
        return Value(static_cast<std::int64_t>(0));
    });
    registerNative("str_chr", nativeStrChr);
    registerNative("str_ord", nativeStrOrd);
    registerNative("arg_count", [this](int argc, const Value* argv) {
        (void)argc; (void)argv;
        return Value(static_cast<std::int64_t>(programArgs_.size()));
    });
    registerNative("arg_at", [this](int argc, const Value* argv) {
        if (argc != 1 || !std::holds_alternative<std::int64_t>(argv[0]))
            return Value{std::monostate{}};
        const std::int64_t index = std::get<std::int64_t>(argv[0]);
        if (index < 0 || index >= static_cast<std::int64_t>(programArgs_.size()))
            return Value(std::string());
        return Value(programArgs_[static_cast<std::size_t>(index)]);
    });
    registerNative("iter_len", [this](int argc, const Value* argv) {
        (void)this;
        if (argc != 1) return Value{std::monostate{}};
        const Value& container = argv[0];
        if (const auto* dict = std::get_if<ir::DictValue>(&container))
            return Value(static_cast<std::int64_t>(dict->entries.size()));
        if (const auto* array = std::get_if<ir::ArrayValue>(&container))
            return Value(static_cast<std::int64_t>(array->elements.size()));
        if (const auto* text = std::get_if<std::string>(&container))
            return Value(utf8Count(*text));
        return Value(static_cast<std::int64_t>(0));
    });
    registerNative("iter_at", [this](int argc, const Value* argv) {
        if (argc != 2) return Value{std::monostate{}};
        double raw = 0;
        if (!numeric(argv[1], raw)) return Value{std::monostate{}};
        const std::int64_t index = static_cast<std::int64_t>(raw);
        const Value& container = argv[0];
        if (const auto* dict = std::get_if<ir::DictValue>(&container)) {
            if (index < 0 || index >= static_cast<std::int64_t>(dict->entries.size()))
                return Value{std::monostate{}};
            const ir::GCHandle handle = dict->entries[static_cast<std::size_t>(index)].first;
            if (handle == ir::kNullHandle) return Value{std::monostate{}};
            const Value* key = static_cast<const Value*>(vyx_gc_payload(gc_, handle));
            return key ? *key : Value{std::monostate{}};
        }
        if (const auto* array = std::get_if<ir::ArrayValue>(&container)) {
            if (index < 0 || index >= static_cast<std::int64_t>(array->elements.size()))
                return Value{std::monostate{}};
            const ir::GCHandle handle = array->elements[static_cast<std::size_t>(index)];
            if (handle == ir::kNullHandle) return Value{std::monostate{}};
            const Value* item = static_cast<const Value*>(vyx_gc_payload(gc_, handle));
            return item ? *item : Value{std::monostate{}};
        }
        if (const auto* text = std::get_if<std::string>(&container))
            return Value(utf8CharAt(*text, index));
        return Value{std::monostate{}};
    });
    registerNative("gc_unlock", [this](int argc, const Value* argv) {
        (void)argc; (void)argv;
        return Value(vyx_gc_unlock(gc_) ? 1 : 0);
    });
    registerNative("gc_lock", [this](int argc, const Value* argv) {
        (void)argc; (void)argv;
        return Value(vyx_gc_lock(gc_) ? 1 : 0);
    });
    registerNative("gc_is_unlocked", [this](int argc, const Value* argv) {
        (void)argc; (void)argv;
        return Value(vyx_gc_is_unlocked(gc_) ? 1 : 0);
    });
    registerNative("gc_collect", [this](int argc, const Value* argv) {
        (void)argc; (void)argv;
        vyx_gc_collect(gc_);
        return Value{std::monostate{}};
    });
    registerNative("gc_collect_force", [this](int argc, const Value* argv) {
        (void)argc; (void)argv;
        vyx_gc_collect_force(gc_);
        return Value{std::monostate{}};
    });
    registerNative("gc_verify", [this](int argc, const Value* argv) {
        (void)argc; (void)argv;
        return Value(vyx_gc_verify(gc_) ? 1 : 0);
    });
    registerNative("gc_alloc_raw", [this](int argc, const Value* argv) {
        if (argc != 1 || !std::holds_alternative<std::int64_t>(argv[0]))
            return Value{std::monostate{}};
        void* ptr = vyx_gc_alloc_raw(gc_, static_cast<size_t>(std::get<std::int64_t>(argv[0])));
        return Value(ptr ? static_cast<std::int64_t>(reinterpret_cast<std::intptr_t>(ptr)) : 0);
    });
    registerNative("gc_free_raw", [this](int argc, const Value* argv) {
        if (argc != 1 || !std::holds_alternative<std::int64_t>(argv[0]))
            return Value{std::monostate{}};
        vyx_gc_free_raw(gc_, reinterpret_cast<void*>(static_cast<std::intptr_t>(std::get<std::int64_t>(argv[0]))));
        return Value{std::monostate{}};
    });
#ifdef VYX_WITH_GFX
    registerNative("gfx_create", nativeGfxCreate);
    registerNative("gfx_begin_frame", nativeGfxBeginFrame);
    registerNative("gfx_clear", nativeGfxClear);
    registerNative("gfx_end_frame", nativeGfxEndFrame);
    registerNative("gfx_last_error", nativeGfxLastError);
    registerNative("gfx_camera", nativeGfxCamera);
    registerNative("gfx_camera_look_at", nativeGfxCameraLookAt);
    registerNative("gfx_mesh_create", [this](int argc, const Value* argv) {
        return nativeGfxMeshCreate(gc_, argc, argv);
    });
    registerNative("gfx_mesh_cube", nativeGfxMeshCube);
    registerNative("gfx_mesh_quad", nativeGfxMeshQuad);
    registerNative("gfx_mesh_destroy", nativeGfxMeshDestroy);
    registerNative("gfx_material_lit", nativeGfxMaterialLit);
    registerNative("gfx_material_unlit", nativeGfxMaterialUnlit);
    registerNative("gfx_material_destroy", nativeGfxMaterialDestroy);
    registerNative("gfx_set_light_direction", nativeGfxSetLightDirection);
    registerNative("gfx_set_light_color", nativeGfxSetLightColor);
    registerNative("gfx_draw", nativeGfxDraw);
    registerNative("gfx_rect", nativeGfxRect);
    registerNative("gfx_line", nativeGfxLine);
    registerNative("gfx_tri", nativeGfxTri);
    registerNative("gfx_cube", nativeGfxCube);
    registerNative("gfx_shape", nativeGfxShape);
    registerNative("gfx_circle", nativeGfxCircle);
    registerNative("gfx_ring", nativeGfxRing);
    registerNative("gfx_backend", nativeGfxBackend);
    registerNative("gfx_width", nativeGfxWidth);
    registerNative("gfx_height", nativeGfxHeight);
    registerNative("gfx_save_bmp", nativeGfxSaveBmp);
    registerNative("gfx_should_close", nativeGfxShouldClose);
    registerNative("gfx_poll", nativeGfxPoll);
    registerNative("gfx_elapsed", nativeGfxElapsed);
    registerNative("gfx_delta_time", nativeGfxDeltaTime);
    registerNative("gfx_key_down", nativeGfxKeyDown);
    registerNative("gfx_key_pressed", nativeGfxKeyPressed);
    registerNative("gfx_mouse_x", nativeGfxMouseX);
    registerNative("gfx_mouse_y", nativeGfxMouseY);
    registerNative("gfx_mouse_delta_x", nativeGfxMouseDeltaX);
    registerNative("gfx_mouse_delta_y", nativeGfxMouseDeltaY);
    registerNative("gfx_map", [this](int argc, const Value* argv) {
        return nativeGfxMap(gc_, argc, argv);
    });
    registerNative("gfx_destroy", nativeGfxDestroy);
#endif
}

Vm::~Vm() {
#ifdef VYX_WITH_GFX
    vyx::gfx::shutdown();
#endif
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

bool Vm::registerExternFn(const std::string& name, const std::vector<std::string>& paramTypes,
                          const std::string& returnType, void* funcPtr, std::string& error) {
    if (!funcPtr) {
        error = "extern function '" + name + "' has null address";
        return false;
    }
    int retIdx = ffi::resultIndex(returnType);
    if (retIdx < 0) {
        error = "extern function '" + name + "' has unsupported return type '" + returnType + "'";
        return false;
    }
    std::vector<int> paramIdxs;
    paramIdxs.reserve(paramTypes.size());
    for (const auto& pt : paramTypes) {
        int idx = ffi::paramIndex(pt);
        if (idx < 0) {
            error = "extern function '" + name + "' has unsupported parameter type '" + pt + "'";
            return false;
        }
        paramIdxs.push_back(idx);
    }
    if (paramTypes.size() > 3) {
        error = "extern function '" + name + "' has more than 3 parameters (unsupported in this build)";
        return false;
    }
    auto thunk = ffi::makeThunkForSignature(retIdx, paramIdxs, funcPtr);
    if (!thunk) {
        error = "extern function '" + name + "' has an unsupported signature";
        return false;
    }
    natives_[name] = thunk;
    return true;
}

bool Vm::loadExternLibs(const std::vector<BytecodeModule::ExternLib>& libs, std::string& error) {
    for (auto lib : libs) {
        // Tolerate a path that still carries surrounding quotes.
        if (lib.path.size() >= 2 && lib.path.front() == '"' && lib.path.back() == '"')
            lib.path = lib.path.substr(1, lib.path.size() - 2);
        void* mod = nullptr;
#if defined(_WIN32)
        mod = LoadLibraryA(lib.path.c_str());
        if (!mod) {
            error = "cannot load extern library '" + lib.path + "'";
            return false;
        }
#else
        mod = dlopen(lib.path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!mod) {
            error = "cannot load extern library '" + lib.path + "': " + std::string(dlerror());
            return false;
        }
        dlerror();
#endif
        for (const auto& fn : lib.functions) {
            void* sym = nullptr;
#if defined(_WIN32)
            sym = reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(mod), fn.name.c_str()));
#else
            sym = dlsym(mod, fn.name.c_str());
#endif
            if (!sym) {
                error = "extern library '" + lib.path + "' missing symbol '" + fn.name + "'";
                return false;
            }
            std::string ferr;
            if (!registerExternFn(fn.name, fn.paramTypes, fn.returnType, sym, ferr)) {
                error = ferr;
                return false;
            }
        }
        loadedModules_.push_back(mod);  // keep the library alive
    }
    return true;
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
    if (gcMode_ == VYX_GC_MODE_MANUAL) return;

    mark_stack_.clear();

    /* Mark roots from every fiber, not just the current one. */
    for (const Fiber& fiber : fibers_) {
        for (const Frame& frame : fiber.frames) {
            for (const Value& value : frame.locals) pushReachable(value, mark_stack_);
            for (const Value& value : frame.regs) pushReachable(value, mark_stack_);
            for (const Value& value : frame.stack) pushReachable(value, mark_stack_);
            for (const ir::UpvalueCellPtr& cell : frame.upvalues) {
                if (cell->closed && cell->closedValue) pushReachable(*cell->closedValue, mark_stack_);
                if (!cell->closed && cell->ref) pushReachable(*cell->ref, mark_stack_);
            }
        }
    }
    /* Mark roots from the current fiber's active frames (held in `frames_`,
       not in `fibers_`). */
    for (const Frame& frame : frames) {
        for (const Value& value : frame.locals) pushReachable(value, mark_stack_);
        for (const Value& value : frame.regs) pushReachable(value, mark_stack_);
        for (const Value& value : frame.stack) pushReachable(value, mark_stack_);
        for (const ir::UpvalueCellPtr& cell : frame.upvalues) {
            if (cell->closed && cell->closedValue) pushReachable(*cell->closedValue, mark_stack_);
            if (!cell->closed && cell->ref) pushReachable(*cell->ref, mark_stack_);
        }
    }
    /* Mark channel buffer contents. */
    for (const Channel& ch : channels_) {
        for (std::size_t i = 0; i < ch.count; ++i) {
            std::size_t idx = (ch.head + i) % ch.buffer.size();
            pushReachable(ch.buffer[idx], mark_stack_);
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
    if (module.mainIndex < 0 || module.mainIndex >= static_cast<int>(module.functions.size())) {
        error = "invalid main function index in bundle";
        return false;
    }

    /* Reset scheduler state for a fresh run. When resuming a paused
       debug session, keep the fiber/channel state so frames survive. */
    if (!resuming_ || frames_.empty()) {
        fibers_.clear();
        channels_.clear();
        fibers_.emplace_back();
        fibers_[0].state = FiberState::Runnable;
        fibers_[0].entryIndex = module.mainIndex;
        fibers_[0].entryArgs = initialLocals;
        currentFiber_ = 0;
        frames_.clear();
        handlers_.clear();
        currentError_.clear();
        exitCode_.reset();
        instructions_since_gc_ = 0;
        gc_threshold_ = kMinGcThreshold;
    }

    return scheduleFibers(module, error);
}

Vm::FiberResult Vm::execute(const BytecodeModule& module, int entryIndex,
                            const std::vector<ir::Constant>& args, ir::Constant* resultOut,
                            std::vector<ir::Constant>* finalLocals,
                            std::vector<ir::Constant>* finalRegs,
                            std::string& error) {
    debugModule_ = &module;
    current_module_ = &module;
    if (!gc_) {
        error = "collector unavailable";
        return FiberResult::Error;
    }
    if (!loadExternLibs(module.externLibs, error)) return FiberResult::Error;

    frames_.reserve(16);
    std::vector<Frame> reusableFrames;
    reusableFrames.reserve(8);

    auto acquireFrame = [&]() -> Frame {
        if (!reusableFrames.empty()) {
            Frame frame = std::move(reusableFrames.back());
            reusableFrames.pop_back();
            return frame;
        }
        return Frame{};
    };

    auto resetFrame = [&](Frame& frame, int fnIndex, int returnReg,
                          const std::vector<ir::UpvalueCellPtr>* upvalues) -> bool {
        if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) return false;
        const Proto& proto = module.functions[static_cast<std::size_t>(fnIndex)];
        frame.proto = &proto;
        frame.fnIndex = fnIndex;
        frame.ip = 0;
        frame.locals.assign(static_cast<std::size_t>(std::max(0, proto.localCount)),
                            Value{std::monostate{}});
        frame.regs.assign(static_cast<std::size_t>(std::max(1, proto.regCount)),
                          Value{std::monostate{}});
        frame.stack.clear();
        frame.returnReg = returnReg;
        if (upvalues) frame.upvalues = *upvalues;
        else frame.upvalues.clear();
        return true;
    };

    auto recycleFrame = [&](Frame& frame) {
        reusableFrames.push_back(std::move(frame));
    };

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
        if (debugPaused_) return FiberResult::Yielded;

        Frame& frame = frames_.back();

        if (!debugBreakpoints_.empty() && debugBreakpoints_.count({frame.fnIndex, frame.ip})) {
            if (resumeSkip_ && *resumeSkip_ == std::make_pair(frame.fnIndex, frame.ip)) {
                resumeSkip_.reset();
            } else {
                debugPaused_ = true;
                pauseKind_ = PauseKind::Breakpoint;
                stepOverDepth_ = kNoStepDepth;
                stepOutDepth_ = kNoStepDepth;
                return FiberResult::Yielded;
            }
        }

        const Proto& proto = *frame.proto;
        const Inst* code = proto.code.data();
        const std::size_t codeSize = proto.code.size();

        if (frame.ip >= codeSize) {
            if (frames_.size() == 1) {
                if (finalLocals) *finalLocals = frame.locals;
                if (finalRegs) *finalRegs = frame.regs;
                if (resultOut) *resultOut = Value{std::monostate{}};
            }
            recycleFrame(frame);
            frames_.pop_back();
            while (!handlers_.empty() && handlers_.back().frameDepth > frames_.size())
                handlers_.pop_back();
            if (stepOutDepth_ != kNoStepDepth && !frames_.empty() && frames_.size() < stepOutDepth_) {
                stepOutDepth_ = kNoStepDepth;
                debugPaused_ = true;
                return FiberResult::Yielded;
            }
            continue;
        }

        const std::size_t currentIp = frame.ip;
        const Inst inst = code[currentIp];
        ++frame.ip;
        ++instructions_since_gc_;

        if (gcMode_ != VYX_GC_MODE_MANUAL &&
            (instructions_since_gc_ & 31u) == 0 &&
            vyx_gc_allocated(gc_) - bytes_at_last_gc >= gc_threshold_) {
            collectGarbage(frames_, module.functions);
            bytes_at_last_gc = vyx_gc_allocated(gc_);
        }

        /* Preemptive yield after a time slice so other fibers get a turn.
           Restore frame.ip so the fetched instruction is re-fetched on resume
           instead of being skipped. */
        if (instructions_since_gc_ % kTimeSlice == 0) {
            frame.ip = currentIp;
            return FiberResult::Yielded;
        }

        try {
        auto runtimeError = [&](const char* msg) -> FiberResult {
            VmError fault;
            const LineEntry* line = findLineEntry(proto, static_cast<std::int32_t>(currentIp));
            if (line && line->file >= 0 &&
                line->file < static_cast<std::int32_t>(module.sourceFiles.size()) &&
                line->line > 0 && line->column > 0) {
                fault.message = "runtime error: ";
                fault.message += module.sourceFiles[static_cast<std::size_t>(line->file)];
                fault.message += ":";
                fault.message += std::to_string(line->line);
                fault.message += ":";
                fault.message += std::to_string(line->column);
                fault.message += ": ";
                fault.message += msg;
                fault.message += " (in '";
                fault.message += proto.name;
                fault.message += "' at ip=";
                fault.message += std::to_string(static_cast<int>(currentIp));
                fault.message += ")";
            } else {
                fault.message = "runtime error in '";
                fault.message += proto.name;
                fault.message += "' at ip=";
                fault.message += std::to_string(static_cast<int>(currentIp));
                fault.message += ": ";
                fault.message += msg;
            }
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
            Value& dst = regAtUnchecked(frame, inst.a);
            if (inst.b >= 0 && inst.b < static_cast<int>(frame.locals.size())) {
                dst = frame.locals[static_cast<std::size_t>(inst.b)];
            } else {
                dst = Value{std::monostate{}};
            }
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
            const Value& left = regAtUnchecked(frame, inst.b);
            const Value& right = regAtUnchecked(frame, inst.c);
            Value result;
            const auto* leftInt = std::get_if<std::int64_t>(&left);
            const auto* rightInt = std::get_if<std::int64_t>(&right);
            if (leftInt && rightInt) {
                const std::int64_t a = *leftInt;
                const std::int64_t b = *rightInt;
                const std::uint64_t ua = static_cast<std::uint64_t>(a);
                const std::uint64_t ub = static_cast<std::uint64_t>(b);
                if (inst.op == Op::Add) result = static_cast<std::int64_t>(ua + ub);
                else if (inst.op == Op::Sub) result = static_cast<std::int64_t>(ua - ub);
                else if (inst.op == Op::Mul) result = static_cast<std::int64_t>(ua * ub);
                else if (inst.op == Op::Mod) {
                    if (b == 0) return runtimeError("division by zero");
                    result = (a == INT64_MIN && b == -1) ? std::int64_t{0} : a % b;
                } else {
                    if (b == 0) return runtimeError("division by zero");
                    if (!(a == INT64_MIN && b == -1) && a % b == 0) result = a / b;
                    else result = static_cast<double>(a) / static_cast<double>(b);
                }
            } else if (inst.op == Op::Add &&
                       std::holds_alternative<std::string>(left) &&
                       std::holds_alternative<std::string>(right)) {
                result = std::get<std::string>(left) + std::get<std::string>(right);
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
            }
            regAtUnchecked(frame, inst.a) = std::move(result);
            break;
        }

        case Op::Negate: {
            const Value& value = regAtUnchecked(frame, inst.b);
            if (const auto* i = std::get_if<std::int64_t>(&value)) {
                regAtUnchecked(frame, inst.a) =
                    static_cast<std::int64_t>(0ULL - static_cast<std::uint64_t>(*i));
                break;
            }
            if (const auto* d = std::get_if<double>(&value)) {
                regAtUnchecked(frame, inst.a) = -*d;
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
            const Value& left = regAtUnchecked(frame, inst.b);
            const Value& right = regAtUnchecked(frame, inst.c);
            const auto* leftInt = std::get_if<std::int64_t>(&left);
            const auto* rightInt = std::get_if<std::int64_t>(&right);
            bool out = false;
            if (leftInt && rightInt) {
                if (inst.op == Op::Less) out = *leftInt < *rightInt;
                else if (inst.op == Op::Greater) out = *leftInt > *rightInt;
                else if (inst.op == Op::LessEqual) out = *leftInt <= *rightInt;
                else out = *leftInt >= *rightInt;
            } else {
                double a = 0;
                double b = 0;
                if (!numeric(left, a) || !numeric(right, b)) {
                    return runtimeError("comparison needs numeric operands");
                }
                if (inst.op == Op::Less) out = a < b;
                else if (inst.op == Op::Greater) out = a > b;
                else if (inst.op == Op::LessEqual) out = a <= b;
                else out = a >= b;
            }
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

        case Op::NewStruct: {
            double size = 0;
            if (!numeric(regAtUnchecked(frame, inst.b), size) || size < 0) {
                return runtimeError("invalid struct size");
            }
            ir::ArrayValue instance;
            instance.isStruct = true;
            instance.elements.assign(static_cast<std::size_t>(size), ir::kNullHandle);
            regAtUnchecked(frame, inst.a) = std::move(instance);
            break;
        }

        case Op::ArrayGet: {
            const Value& container = regAtUnchecked(frame, inst.b);
            if (const auto* text = std::get_if<std::string>(&container)) {
                double raw = 0;
                if (!numeric(regAtUnchecked(frame, inst.c), raw))
                    return runtimeError("string index must be numeric");
                regAtUnchecked(frame, inst.a) =
                    ir::Constant(utf8CharAt(*text, static_cast<std::int64_t>(raw)));
                break;
            }
            if (const auto* dict = std::get_if<ir::DictValue>(&container)) {
                const Value& key = regAtUnchecked(frame, inst.c);
                if (!dictKeyHashable(key)) return runtimeError("unhashable dictionary key");
                const Value* found = dictFindValue(gc_, *dict, key);
                regAtUnchecked(frame, inst.a) = found ? *found : Value{std::monostate{}};
                break;
            }
            const auto* array = std::get_if<ir::ArrayValue>(&container);
            if (!array) {
                return runtimeError("index a non-array value");
            }
            double raw = 0;
            if (!numeric(regAtUnchecked(frame, inst.c), raw)) return runtimeError("array index must be numeric");
            const std::int64_t index = static_cast<std::int64_t>(raw);
            if (index < 0 || index >= static_cast<std::int64_t>(array->elements.size())) {
                return runtimeError("array index out of bounds");
            }
            const ir::GCHandle handle = array->elements[static_cast<std::size_t>(index)];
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
            if (std::get_if<ir::DictValue>(&container)) {
                const Value& key = regAtUnchecked(frame, inst.b);
                if (!dictKeyHashable(key)) return runtimeError("unhashable dictionary key");
                if (!dictStoreValue(gc_, container, key, regAtUnchecked(frame, inst.c)))
                    return runtimeError("out of memory");
                break;
            }
            auto* array = std::get_if<ir::ArrayValue>(&container);
            if (!array) {
                return runtimeError("set element of a non-array value");
            }
            double raw = 0;
            if (!numeric(regAtUnchecked(frame, inst.b), raw)) return runtimeError("array index must be numeric");
            const std::int64_t index = static_cast<std::int64_t>(raw);
            if (index < 0 || index >= static_cast<std::int64_t>(array->elements.size())) {
                return runtimeError("array index out of bounds");
            }
            const VyxGCHandle handle = vyx_gc_alloc(gc_, VYX_GC_TYPE_CONSTANT, kConstantPayload);
            if (handle == VYX_GC_HANDLE_NULL) return runtimeError("out of memory");
            void* payload = vyx_gc_payload(gc_, handle);
            new (payload) Value(regAtUnchecked(frame, inst.c));
            array->elements[static_cast<std::size_t>(index)] = static_cast<ir::GCHandle>(handle);
            break;
        }

        case Op::ArrayLen: {
            const Value& container = regAtUnchecked(frame, inst.b);
            if (const auto* text = std::get_if<std::string>(&container)) {
                regAtUnchecked(frame, inst.a) = utf8Count(*text);
                break;
            }
            if (const auto* dict = std::get_if<ir::DictValue>(&container)) {
                regAtUnchecked(frame, inst.a) = static_cast<std::int64_t>(dict->entries.size());
                break;
            }
            const auto* array = std::get_if<ir::ArrayValue>(&container);
            if (!array) {
                return runtimeError("length of a non-array value");
            }
            regAtUnchecked(frame, inst.a) = static_cast<std::int64_t>(array->elements.size());
            break;
        }

        case Op::ArraySlice: {
            const Value& container = regAtUnchecked(frame, inst.b);
            if (!std::holds_alternative<ir::ArrayValue>(container)) {
                return runtimeError("slice of a non-array value");
            }
            double d = 0;
            if (!numeric(regAtUnchecked(frame, inst.c), d)) return runtimeError("slice length must be numeric");
            const ir::ArrayValue& source = std::get<ir::ArrayValue>(container);
            ir::ArrayValue sliced;
            std::int64_t keep = static_cast<std::int64_t>(d);
            if (keep < 0) keep = 0;
            const std::size_t limit = std::min(source.elements.size(), static_cast<std::size_t>(keep));
            for (std::size_t i = 0; i < limit; ++i) sliced.elements.push_back(source.elements[i]);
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
            const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
            Frame next = acquireFrame();
            if (!resetFrame(next, fnIndex, inst.a, nullptr)) return runtimeError("invalid function call");
            const std::size_t count = std::min(next.locals.size(), static_cast<std::size_t>(argc));
            for (std::size_t i = 0; i < count; ++i) next.locals[i] = std::move(frame.stack[base + i]);
            frame.stack.resize(base);
            frames_.push_back(std::move(next));
            break;
        }
        case Op::CallNative: {
            const int argc = inst.b;
            if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                return runtimeError("stack underflow in native call");
            }
            const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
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
            Value result = found->second(argc, argc > 0 ? frame.stack.data() + base : nullptr);
            frame.stack.resize(base);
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
            const std::string& pathText = std::get<std::string>(path);
            const std::string& data = std::get<std::string>(text);
            regAtUnchecked(frame, inst.a) =
                vyxrt_write_file_n(pathText.c_str(), data.data(), data.size()) != 0;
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
            const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
            Frame next = acquireFrame();
            if (!resetFrame(next, fnIndex, inst.a, &cv.upvalues)) return runtimeError("invalid closure call");
            const std::size_t count = std::min(next.locals.size(), static_cast<std::size_t>(argc));
            for (std::size_t i = 0; i < count; ++i) next.locals[i] = std::move(frame.stack[base + i]);
            frame.stack.resize(base);
            frames_.push_back(std::move(next));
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
                if (resultOut) *resultOut = result;
            }
            recycleFrame(frame);
            frames_.pop_back();
            while (!handlers_.empty() && handlers_.back().frameDepth > frames_.size())
                handlers_.pop_back();
            if (!frames_.empty() && dst >= 0) regAt(frames_.back(), dst) = std::move(result);
            break;
        }

        case Op::Spawn: {
            /* Spawn a new fiber running fnIndex with argc args from the stack.
               a = dst register (receives the new fiber index). */
            const int fnIndex = inst.b;
            const int argc = inst.c;
            if (fnIndex < 0 || fnIndex >= static_cast<int>(module.functions.size())) {
                return runtimeError("invalid spawn target");
            }
            if (argc < 0 || frame.stack.size() < static_cast<std::size_t>(argc)) {
                return runtimeError("stack underflow in spawn");
            }
            const std::size_t base = frame.stack.size() - static_cast<std::size_t>(argc);
            Fiber child;
            child.state = FiberState::Runnable;
            child.entryIndex = fnIndex;
            for (int i = 0; i < argc; ++i) child.entryArgs.push_back(frame.stack[base + static_cast<std::size_t>(i)]);
            frame.stack.resize(base);
            fibers_.push_back(std::move(child));
            regAtUnchecked(frame, inst.a) = Value(static_cast<std::int64_t>(fibers_.size() - 1));
            break;
        }

        case Op::Yield:
            /* Cooperative yield: ip already advanced past Yield. */
            return FiberResult::Yielded;

        case Op::ChanNew: {
            /* Create a channel. b = capacity (int64), a = dst reg (channel index). */
            double capD = 0;
            if (!numeric(regAtUnchecked(frame, inst.b), capD)) return runtimeError("chan capacity must be numeric");
            std::size_t capacity = static_cast<std::size_t>(capD);
            if (capacity > 1000000) return runtimeError("chan capacity too large");
            Channel ch;
            ch.capacity = capacity;
            ch.buffer.resize(capacity);
            channels_.push_back(std::move(ch));
            regAtUnchecked(frame, inst.a) = Value(static_cast<std::int64_t>(channels_.size() - 1));
            break;
        }

        case Op::ChanSend: {
            /* Send value on channel. a = channel index reg, b = value reg. */
            double chanD = 0;
            if (!numeric(regAtUnchecked(frame, inst.a), chanD)) return runtimeError("chan_send channel must be numeric");
            std::int64_t chanIdx = static_cast<std::int64_t>(chanD);
            if (chanIdx < 0 || chanIdx >= static_cast<std::int64_t>(channels_.size())) return runtimeError("invalid channel");
            Channel& ch = channels_[static_cast<std::size_t>(chanIdx)];
            const Value& value = regAtUnchecked(frame, inst.b);

            /* If a receiver is waiting, hand off directly. */
            if (!ch.waitingReceivers.empty()) {
                std::size_t recvFiber = ch.waitingReceivers.back();
                ch.waitingReceivers.pop_back();
                Fiber& rf = fibers_[recvFiber];
                if (rf.recvDstReg >= 0 && !rf.frames.empty()) {
                    regAtUnchecked(rf.frames.back(), rf.recvDstReg) = value;
                }
                rf.blockedChannel = -1;
                rf.recvDstReg = -1;
                rf.state = FiberState::Runnable;
                break;
            }

            /* If buffer has space, enqueue. */
            if (ch.capacity > 0 && ch.count < ch.capacity) {
                ch.buffer[ch.tail] = value;
                ch.tail = (ch.tail + 1) % ch.buffer.size();
                ch.count++;
                break;
            }

            /* Rendezvous (capacity 0) or full buffer: block. */
            if (ch.capacity == 0 || ch.count == ch.capacity) {
                fibers_[currentFiber_].blockedChannel = static_cast<int>(chanIdx);
                fibers_[currentFiber_].sendValue = value;
                fibers_[currentFiber_].sendDstReg = -1;
                fibers_[currentFiber_].state = FiberState::Blocked;
                ch.waitingSenders.push_back(currentFiber_);
                return FiberResult::Blocked;
            }
            break;
        }

        case Op::ChanRecv: {
            /* Receive from channel. a = dst reg, b = channel index reg. */
            double chanD = 0;
            if (!numeric(regAtUnchecked(frame, inst.b), chanD)) return runtimeError("chan_recv channel must be numeric");
            std::int64_t chanIdx = static_cast<std::int64_t>(chanD);
            if (chanIdx < 0 || chanIdx >= static_cast<std::int64_t>(channels_.size())) return runtimeError("invalid channel");
            Channel& ch = channels_[static_cast<std::size_t>(chanIdx)];
            int dst = inst.a;

            /* If a sender is waiting, hand off directly. */
            if (!ch.waitingSenders.empty()) {
                std::size_t sendFiber = ch.waitingSenders.back();
                ch.waitingSenders.pop_back();
                Fiber& sf = fibers_[sendFiber];
                regAtUnchecked(frame, dst) = sf.sendValue;
                sf.blockedChannel = -1;
                sf.sendDstReg = -1;
                sf.state = FiberState::Runnable;
                break;
            }

            /* If buffer has data, dequeue. */
            if (ch.count > 0) {
                regAtUnchecked(frame, dst) = ch.buffer[ch.head];
                ch.head = (ch.head + 1) % ch.buffer.size();
                ch.count--;
                break;
            }

            /* If channel is closed and empty, return nil. */
            if (ch.closed) {
                regAtUnchecked(frame, dst) = Value{std::monostate{}};
                break;
            }

            /* Buffer empty and not closed: block. */
            fibers_[currentFiber_].blockedChannel = static_cast<int>(chanIdx);
            fibers_[currentFiber_].recvDstReg = dst;
            fibers_[currentFiber_].state = FiberState::Blocked;
            ch.waitingReceivers.push_back(currentFiber_);
            return FiberResult::Blocked;
        }

        case Op::ChanClose: {
            /* Close a channel. a = channel index reg. */
            double chanD = 0;
            if (!numeric(regAtUnchecked(frame, inst.a), chanD)) return runtimeError("chan_close channel must be numeric");
            std::int64_t chanIdx = static_cast<std::int64_t>(chanD);
            if (chanIdx < 0 || chanIdx >= static_cast<std::int64_t>(channels_.size())) return runtimeError("invalid channel");
            Channel& ch = channels_[static_cast<std::size_t>(chanIdx)];
            ch.closed = true;
            /* Wake all waiting receivers with nil. */
            while (!ch.waitingReceivers.empty()) {
                std::size_t recvFiber = ch.waitingReceivers.back();
                ch.waitingReceivers.pop_back();
                Fiber& rf = fibers_[recvFiber];
                if (rf.recvDstReg >= 0 && !rf.frames.empty()) {
                    regAtUnchecked(rf.frames.back(), rf.recvDstReg) = Value{std::monostate{}};
                }
                rf.blockedChannel = -1;
                rf.recvDstReg = -1;
                rf.state = FiberState::Runnable;
            }
            /* Wake all waiting senders (send is a no-op on closed channel). */
            while (!ch.waitingSenders.empty()) {
                std::size_t sendFiber = ch.waitingSenders.back();
                ch.waitingSenders.pop_back();
                fibers_[sendFiber].blockedChannel = -1;
                fibers_[sendFiber].sendDstReg = -1;
                fibers_[sendFiber].state = FiberState::Runnable;
            }
            break;
        }

        case Op::Halt:
            if (!frames_.empty() && frames_.size() == 1) {
                if (finalLocals) *finalLocals = frames_.back().locals;
                if (finalRegs) *finalRegs = frames_.back().regs;
                if (resultOut) *resultOut = Value{std::monostate{}};
            }
            return FiberResult::Done;
        case Op::Breakpoint:
            debugPaused_ = true;
            stepOverDepth_ = kNoStepDepth;
            stepOutDepth_ = kNoStepDepth;
            return FiberResult::Yielded;
        }
        if (!frames_.empty()) {
            if (stepOverDepth_ != kNoStepDepth && frames_.size() == stepOverDepth_ &&
                frames_.back().ip != stepOverStartIp_) {
                stepOverDepth_ = kNoStepDepth;
                debugPaused_ = true;
                return FiberResult::Yielded;
            }
            if (stepOutDepth_ != kNoStepDepth && frames_.size() < stepOutDepth_) {
                stepOutDepth_ = kNoStepDepth;
                debugPaused_ = true;
                pauseKind_ = PauseKind::Step;
                return FiberResult::Yielded;
            }
        }
        if (debugStepInto_) {
            debugPaused_ = true;
            pauseKind_ = PauseKind::Step;
            stepOverDepth_ = kNoStepDepth;
            stepOutDepth_ = kNoStepDepth;
            return FiberResult::Yielded;
        }
        } catch (const VmError& fault) {
            if (handlers_.empty()) {
                error = fault.message;
                return FiberResult::Error;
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
                recycleFrame(dying);
                frames_.pop_back();
            }
            if (frames_.empty()) {
                error = fault.message;
                return FiberResult::Error;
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
        return FiberResult::Done;
    }

    return FiberResult::Done;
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
    debugPaused_ = false;
    resuming_ = false;
    debugStepInto_ = false;
    pauseKind_ = PauseKind::None;
    resumeSkip_.reset();
    stepOverDepth_ = kNoStepDepth;
    stepOutDepth_ = kNoStepDepth;
    frames_.clear();
    fibers_.clear();
    channels_.clear();
    fibers_.emplace_back();
    fibers_[0].state = FiberState::Runnable;
    currentFiber_ = 0;
    handlers_.clear();
    currentError_.clear();
    exitCode_.reset();
    instructions_since_gc_ = 0;
    gc_threshold_ = kMinGcThreshold;

    /* Set up the entry frame directly (no scheduling for a single call). */
    const Proto& proto = module.functions[static_cast<std::size_t>(fnIndex)];
    Frame entry;
    entry.proto = &proto;
    entry.fnIndex = fnIndex;
    entry.ip = 0;
    entry.locals.assign(static_cast<std::size_t>(std::max(0, proto.localCount)),
                        Value{std::monostate{}});
    entry.regs.assign(static_cast<std::size_t>(std::max(1, proto.regCount)),
                      Value{std::monostate{}});
    for (std::size_t i = 0; i < args.size() && i < entry.locals.size(); ++i) {
        entry.locals[i] = args[i];
    }
    frames_.push_back(std::move(entry));

    FiberResult result = execute(module, fnIndex, args, &out, nullptr, nullptr, error);
    return result == FiberResult::Done;
}

Vm::FiberResult Vm::runFiber(const BytecodeModule& module, std::size_t fiberIndex,
                             std::string& error) {
    currentFiber_ = fiberIndex;
    if (fibers_[fiberIndex].frames.empty()) {
        /* First run of this fiber: build its entry frame. */
        const int entryIndex = fibers_[fiberIndex].entryIndex;
        if (entryIndex < 0 || entryIndex >= static_cast<int>(module.functions.size())) {
            error = "invalid entry function for fiber";
            return FiberResult::Error;
        }
        const Proto& proto = module.functions[static_cast<std::size_t>(entryIndex)];
        Frame entry;
        entry.proto = &proto;
        entry.fnIndex = entryIndex;
        entry.ip = 0;
        entry.locals.assign(static_cast<std::size_t>(std::max(0, proto.localCount)),
                            Value{std::monostate{}});
        entry.regs.assign(static_cast<std::size_t>(std::max(1, proto.regCount)),
                          Value{std::monostate{}});
        entry.returnReg = -1;
        for (std::size_t i = 0; i < fibers_[fiberIndex].entryArgs.size() &&
                            i < entry.locals.size(); ++i) {
            entry.locals[i] = fibers_[fiberIndex].entryArgs[i];
        }
        fibers_[fiberIndex].frames.push_back(std::move(entry));
    }
    frames_ = std::move(fibers_[fiberIndex].frames);
    FiberResult result = execute(module, -1, {}, nullptr, nullptr, nullptr, error);
    fibers_[fiberIndex].frames = std::move(frames_);
    frames_.clear();
    return result;
}

bool Vm::scheduleFibers(const BytecodeModule& module, std::string& error) {
    /* The main fiber's entry frame is set up lazily on its first time slice. */
    for (;;) {
        /* Find the next runnable fiber, round-robin from currentFiber_. */
        std::size_t start = currentFiber_;
        std::size_t next = kNullFiber;
        for (std::size_t i = 0; i < fibers_.size(); ++i) {
            std::size_t idx = (start + i) % fibers_.size();
            if (fibers_[idx].state == FiberState::Runnable) {
                next = idx;
                break;
            }
        }

        if (next == kNullFiber) {
            bool allDone = true;
            for (const auto& f : fibers_) {
                if (f.state != FiberState::Done) { allDone = false; break; }
            }
            if (allDone) return true;
            error = "deadlock: no runnable fiber and not all fibers completed";
            return false;
        }

        currentFiber_ = next;
        FiberResult result = runFiber(module, next, error);

        switch (result) {
        case FiberResult::Done:
            fibers_[next].state = FiberState::Done;
            break;
        case FiberResult::Yielded:
            fibers_[next].state = FiberState::Runnable;
            break;
        case FiberResult::Blocked:
            fibers_[next].state = FiberState::Blocked;
            break;
        case FiberResult::Error:
            fibers_[next].state = FiberState::Done;
            return false;
        }
    }
}

}  // namespace vyx::vm
