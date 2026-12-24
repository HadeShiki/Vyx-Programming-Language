#include "vyx/embedding.h"

#include "vyx/ir/ir.hpp"
#include "vyx/sema/module_resolver.hpp"
#include "vyx/vm/bytecode.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/vm.hpp"

#include <cstring>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

/* Internal representation of a VyxValue, mapped onto VyxValue._slots[4]. */
struct EmbValue {
    VyxValueType type = VYX_NIL;
    union {
        int boolVal;
        long long intVal;
        double doubleVal;
        char* stringVal;
        uint32_t gcHandle;
    } data{};

    ~EmbValue() {
        if (type == VYX_STRING && data.stringVal) {
            std::free(data.stringVal);
        }
    }
};

/* Copy an EmbValue into a VyxValue struct. */
void toC(const EmbValue& e, VyxValue& out) {
    out._slots[0] = static_cast<uintptr_t>(e.type);
    switch (e.type) {
        case VYX_BOOL:   out._slots[1] = static_cast<uintptr_t>(e.data.boolVal); break;
        case VYX_INT:    out._slots[1] = static_cast<uintptr_t>(e.data.intVal); break;
        case VYX_DOUBLE: std::memcpy(&out._slots[1], &e.data.doubleVal, sizeof(double)); break;
        case VYX_STRING: out._slots[1] = reinterpret_cast<uintptr_t>(e.data.stringVal); break;
        default:         out._slots[1] = static_cast<uintptr_t>(e.data.gcHandle); break;
    }
    out._slots[2] = 0;
    out._slots[3] = 0;
}

/* Copy a VyxValue struct into an EmbValue (allocating heap for strings). */
EmbValue fromC(const VyxValue& v) {
    EmbValue e;
    e.type = static_cast<VyxValueType>(v._slots[0]);
    switch (e.type) {
        case VYX_BOOL:   e.data.boolVal = static_cast<int>(v._slots[1]); break;
        case VYX_INT:    e.data.intVal = static_cast<long long>(v._slots[1]); break;
        case VYX_DOUBLE: std::memcpy(&e.data.doubleVal, &v._slots[1], sizeof(double)); break;
        case VYX_STRING: e.data.stringVal = reinterpret_cast<char*>(v._slots[1]); break;
        default:         e.data.gcHandle = static_cast<uint32_t>(v._slots[1]); break;
    }
    return e;
}

/* Convert an ir::Constant to an EmbValue.  GC-managed types allocate a
   handle and store the Constant in GC memory. */
EmbValue constantToValue(vyx::vm::Vm& vm, const vyx::ir::Constant& c) {
    EmbValue e;
    if (std::holds_alternative<std::monostate>(c)) {
        e.type = VYX_NIL;
    } else if (std::holds_alternative<bool>(c)) {
        e.type = VYX_BOOL;
        e.data.boolVal = std::get<bool>(c);
    } else if (std::holds_alternative<std::int64_t>(c)) {
        e.type = VYX_INT;
        e.data.intVal = std::get<std::int64_t>(c);
    } else if (std::holds_alternative<double>(c)) {
        e.type = VYX_DOUBLE;
        e.data.doubleVal = std::get<double>(c);
    } else if (std::holds_alternative<std::string>(c)) {
        e.type = VYX_STRING;
        const std::string& s = std::get<std::string>(c);
        e.data.stringVal = static_cast<char*>(std::malloc(s.size() + 1));
        if (e.data.stringVal) {
            std::memcpy(e.data.stringVal, s.data(), s.size());
            e.data.stringVal[s.size()] = '\0';
        }
    } else {
        /* GC-managed: array, dict, closure.  Store a copy of the Constant
           in GC memory and keep the handle. */
        VyxGCHandle h = vyx_gc_alloc(vm.gc(), VYX_GC_TYPE_CONSTANT, sizeof(vyx::ir::Constant));
        if (h == VYX_GC_HANDLE_NULL) {
            e.type = VYX_NIL;
            return e;
        }
        new (vyx_gc_payload(vm.gc(), h)) vyx::ir::Constant(c);
        e.type = VYX_NIL; /* placeholder, set below */
        if (std::holds_alternative<vyx::ir::ArrayValue>(c)) e.type = VYX_ARRAY;
        else if (std::holds_alternative<vyx::ir::DictValue>(c)) e.type = VYX_DICT;
        else if (std::holds_alternative<vyx::ir::ClosureValue>(c)) e.type = VYX_CLOSURE;
        e.data.gcHandle = h;
    }
    return e;
}

/* Convert an EmbValue to an ir::Constant.  For GC-managed types, the handle
   is dereferenced to read the Constant from GC memory. */
vyx::ir::Constant valueToConstant(vyx::vm::Vm& vm, const EmbValue& e) {
    switch (e.type) {
        case VYX_NIL: return vyx::ir::Constant{std::monostate{}};
        case VYX_BOOL: return vyx::ir::Constant(e.data.boolVal);
        case VYX_INT: return vyx::ir::Constant(e.data.intVal);
        case VYX_DOUBLE: return vyx::ir::Constant(e.data.doubleVal);
        case VYX_STRING: return vyx::ir::Constant(std::string(e.data.stringVal ? e.data.stringVal : ""));
        case VYX_ARRAY:
        case VYX_DICT:
        case VYX_CLOSURE: {
            const void* payload = vyx_gc_payload(vm.gc(), e.data.gcHandle);
            if (!payload) return vyx::ir::Constant{std::monostate{}};
            return *static_cast<const vyx::ir::Constant*>(payload);
        }
        default: return vyx::ir::Constant{std::monostate{}};
    }
}

/* The VM state owned by an embedder. */
struct EmbState {
    vyx::vm::Vm vm;
    vyx::ModuleResolver resolver;
    vyx::vm::BytecodeModule module;
    std::optional<vyx::ir::Module> loadedIr;
    std::string lastError;
    std::unordered_map<std::string, std::pair<VyxNativeFn, void*>> natives;

    EmbState() : resolver({}), vm(VYX_GC_MODE_TRACING) {}
    explicit EmbState(VyxGCMode mode) : resolver({}), vm(mode) {
        resolver.registerNative("math_sqrt");
        resolver.registerNative("math_sin");
        resolver.registerNative("math_cos");
        resolver.registerNative("math_pow");
        resolver.registerNative("math_floor");
        resolver.registerNative("math_ceil");
        resolver.registerNative("math_abs");
        resolver.registerNative("time_now");
        resolver.registerNative("time_sleep_ms");
        resolver.registerNative("random_seed");
        resolver.registerNative("random_int");
        resolver.registerNative("random_double");
        resolver.registerNative("fs_exists");
        resolver.registerNative("fs_list_dir");
        resolver.registerNative("gfx_create");
        resolver.registerNative("gfx_destroy");
        resolver.registerNative("gfx_should_close");
        resolver.registerNative("gfx_poll");
        resolver.registerNative("gfx_begin_frame");
        resolver.registerNative("gfx_end_frame");
        resolver.registerNative("gfx_clear");
        resolver.registerNative("gfx_elapsed");
        resolver.registerNative("gfx_delta_time");
        resolver.registerNative("gfx_camera");
        resolver.registerNative("gfx_camera_look_at");
        resolver.registerNative("gfx_mesh_create");
        resolver.registerNative("gfx_mesh_cube");
        resolver.registerNative("gfx_mesh_quad");
        resolver.registerNative("gfx_mesh_destroy");
        resolver.registerNative("gfx_material_lit");
        resolver.registerNative("gfx_material_unlit");
        resolver.registerNative("gfx_material_destroy");
        resolver.registerNative("gfx_set_light_direction");
        resolver.registerNative("gfx_set_light_color");
        resolver.registerNative("gfx_draw");
        resolver.registerNative("gfx_rect");
        resolver.registerNative("gfx_line");
        resolver.registerNative("gfx_tri");
        resolver.registerNative("gfx_cube");
        resolver.registerNative("gfx_shape");
        resolver.registerNative("gfx_circle");
        resolver.registerNative("gfx_ring");
        resolver.registerNative("gfx_backend");
        resolver.registerNative("gfx_width");
        resolver.registerNative("gfx_height");
        resolver.registerNative("gfx_save_bmp");
        resolver.registerNative("gfx_key_down");
        resolver.registerNative("gfx_key_pressed");
        resolver.registerNative("gfx_mouse_x");
        resolver.registerNative("gfx_mouse_y");
        resolver.registerNative("gfx_mouse_delta_x");
        resolver.registerNative("gfx_mouse_delta_y");
        resolver.registerNative("gfx_map");
        resolver.registerNative("gfx_last_error");
    }
};

}  // namespace

/* ----- State lifecycle ----- */

extern "C" {

VyxState* vyx_state_create(void) {
    return reinterpret_cast<VyxState*>(new EmbState());
}

VyxState* vyx_state_create_with_mode(VyxGCMode mode) {
    return reinterpret_cast<VyxState*>(new EmbState(mode));
}

void vyx_state_destroy(VyxState* s) {
    delete reinterpret_cast<EmbState*>(s);
}

const char* vyx_state_last_error(const VyxState* s) {
    const EmbState* st = reinterpret_cast<const EmbState*>(s);
    return st->lastError.empty() ? nullptr : st->lastError.c_str();
}

/* ----- Compilation ----- */

int vyx_compile(VyxState* s, const char* source, const char* filename) {
    EmbState* st = reinterpret_cast<EmbState*>(s);
    st->lastError.clear();
    if (!source || !filename) {
        st->lastError = "invalid arguments to vyx_compile";
        return 0;
    }
    if (st->loadedIr.has_value()) {
        st->module = vyx::emitBytecode(*st->loadedIr);
        st->loadedIr.reset();
        return 1;
    }
    if (!st->resolver.compileSource(source, filename, st->module, st->lastError)) {
        return 0;
    }
    return 1;
}

int vyx_load_source(VyxState* s, const char* source, const char* filename) {
    EmbState* st = reinterpret_cast<EmbState*>(s);
    st->lastError.clear();
    if (!source || !filename) {
        st->lastError = "invalid arguments to vyx_load_source";
        return 0;
    }
    st->loadedIr.reset();
    vyx::ir::Module irModule;
    if (!st->resolver.lowerSourceToIr(source, filename, irModule, st->lastError)) {
        return 0;
    }
    st->loadedIr = std::move(irModule);
    return 1;
}

/* ----- Execution ----- */

int vyx_run(VyxState* s) {
    EmbState* st = reinterpret_cast<EmbState*>(s);
    st->lastError.clear();
    std::string error;
    if (!st->vm.run(st->module, error)) {
        st->lastError = error;
        return 0;
    }
    return 1;
}

/* ----- Simple (Python-like) API ----- */

int vyx_exec(VyxState* s, const char* source, const char* filename) {
    EmbState* st = reinterpret_cast<EmbState*>(s);
    st->lastError.clear();
    if (!source || !filename) {
        st->lastError = "invalid arguments to vyx_exec";
        return 0;
    }
    if (!st->resolver.compileSource(source, filename, st->module, st->lastError)) {
        return 0;
    }
    std::string error;
    if (!st->vm.run(st->module, error)) {
        st->lastError = error;
        return 0;
    }
    return 1;
}

int vyx_eval(VyxState* s, const char* source, const char* filename,
             VyxValue* out) {
    EmbState* st = reinterpret_cast<EmbState*>(s);
    st->lastError.clear();
    if (!source || !filename || !out) {
        st->lastError = "invalid arguments to vyx_eval";
        return 0;
    }
    if (!st->resolver.compileSource(source, filename, st->module, st->lastError)) {
        return 0;
    }
    int mainIndex = -1;
    for (std::size_t i = 0; i < st->module.functions.size(); ++i) {
        if (st->module.functions[i].name == "main") {
            mainIndex = static_cast<int>(i);
            break;
        }
    }
    if (mainIndex < 0) {
        st->lastError = "program has no 'main'";
        return 0;
    }
    std::vector<vyx::ir::Constant> args;
    vyx::ir::Constant result;
    if (!st->vm.runFunction(st->module, mainIndex, args, result, st->lastError)) {
        return 0;
    }
    toC(constantToValue(st->vm, result), *out);
    return 1;
}

const char* vyx_str(VyxValue* v) {
    return reinterpret_cast<const char*>(v->_slots[1]);
}

long long vyx_int(VyxValue* v) {
    return static_cast<long long>(v->_slots[1]);
}

double vyx_num(VyxValue* v) {
    double d = 0;
    std::memcpy(&d, &v->_slots[1], sizeof(double));
    return d;
}

int vyx_bool(VyxValue* v) {
    return static_cast<int>(v->_slots[1]);
}

int vyx_call(VyxState* s, const char* name, int argc, const VyxValue* argv,
             VyxValue* out) {
    EmbState* st = reinterpret_cast<EmbState*>(s);
    st->lastError.clear();
    if (!name || !out) {
        st->lastError = "invalid arguments to vyx_call";
        return 0;
    }

    /* Native function? */
    auto nativeIt = st->natives.find(name);
    if (nativeIt != st->natives.end()) {
        /* Convert arguments to EmbValue. */
        std::vector<EmbValue> embArgs;
        embArgs.reserve(static_cast<std::size_t>(argc));
        for (int i = 0; i < argc; ++i) {
            embArgs.push_back(fromC(argv[i]));
        }

        /* Build a temporary VyxValue array for the callback (pass by pointer). */
        std::vector<VyxValue> cArgs(argc);
        for (int i = 0; i < argc; ++i) {
            toC(embArgs[i], cArgs[i]);
        }

        VyxValue result = nativeIt->second.first(reinterpret_cast<VyxState*>(st), argc, cArgs.data(), nativeIt->second.second);
        *out = result;
        /* The callback owns `result`; the caller will release `*out`. */
        return 1;
    }

    /* Vyx function: find index by name. */
    int fnIndex = -1;
    for (std::size_t i = 0; i < st->module.functions.size(); ++i) {
        if (st->module.functions[i].name == name) {
            fnIndex = static_cast<int>(i);
            break;
        }
    }
    if (fnIndex < 0) {
        st->lastError = "function '" + std::string(name) + "' not found";
        return 0;
    }

    /* Convert arguments to ir::Constant. */
    std::vector<vyx::ir::Constant> args;
    args.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        args.push_back(valueToConstant(st->vm, fromC(argv[i])));
    }

    vyx::ir::Constant result;
    if (!st->vm.runFunction(st->module, fnIndex, args, result, st->lastError)) {
        return 0;
    }

    toC(constantToValue(st->vm, result), *out);
    return 1;
}

/* ----- Native registration ----- */

void vyx_register_native(VyxState* s, const char* name, VyxNativeFn fn,
                         void* user_data) {
    EmbState* st = reinterpret_cast<EmbState*>(s);
    st->natives[std::string(name)] = {fn, user_data};
}

/* ----- Value inspection ----- */

VyxValueType vyx_value_type(const VyxValue* v) {
    return static_cast<VyxValueType>(v->_slots[0]);
}

int vyx_value_is_nil(const VyxValue* v) {
    return v->_slots[0] == static_cast<uintptr_t>(VYX_NIL) ? 1 : 0;
}

int vyx_value_get_bool(const VyxValue* v) {
    return static_cast<int>(v->_slots[1]);
}

long long vyx_value_get_int(const VyxValue* v) {
    return static_cast<long long>(v->_slots[1]);
}

double vyx_value_get_double(const VyxValue* v) {
    double d = 0;
    std::memcpy(&d, &v->_slots[1], sizeof(double));
    return d;
}

const char* vyx_value_get_string(const VyxValue* v) {
    return reinterpret_cast<const char*>(v->_slots[1]);
}

int vyx_value_get_array_len(const VyxValue* v) {
    return 0;
}

/* ----- Value creation ----- */

VyxValue vyx_value_nil(void) {
    VyxValue v;
    v._slots[0] = static_cast<uintptr_t>(VYX_NIL);
    v._slots[1] = 0;
    v._slots[2] = 0;
    v._slots[3] = 0;
    return v;
}

VyxValue vyx_value_bool(int b) {
    VyxValue v;
    v._slots[0] = static_cast<uintptr_t>(VYX_BOOL);
    v._slots[1] = b ? 1 : 0;
    v._slots[2] = 0;
    v._slots[3] = 0;
    return v;
}

VyxValue vyx_value_int(long long v) {
    VyxValue val;
    val._slots[0] = static_cast<uintptr_t>(VYX_INT);
    val._slots[1] = static_cast<uintptr_t>(v);
    val._slots[2] = 0;
    val._slots[3] = 0;
    return val;
}

VyxValue vyx_value_double(double v) {
    VyxValue val;
    val._slots[0] = static_cast<uintptr_t>(VYX_DOUBLE);
    std::memcpy(&val._slots[1], &v, sizeof(double));
    val._slots[2] = 0;
    val._slots[3] = 0;
    return val;
}

VyxValue vyx_value_string(const char* s) {
    VyxValue v;
    v._slots[0] = static_cast<uintptr_t>(VYX_STRING);
    if (s) {
        char* copy = static_cast<char*>(std::malloc(std::strlen(s) + 1));
        if (copy) {
            std::strcpy(copy, s);
            v._slots[1] = reinterpret_cast<uintptr_t>(copy);
        } else {
            v._slots[1] = 0;
        }
    } else {
        v._slots[1] = 0;
    }
    v._slots[2] = 0;
    v._slots[3] = 0;
    return v;
}

/* ----- Value ownership ----- */

void vyx_value_release(VyxValue* v) {
    if (v->_slots[0] == static_cast<uintptr_t>(VYX_STRING) && v->_slots[1]) {
        std::free(reinterpret_cast<void*>(v->_slots[1]));
        v->_slots[1] = 0;
    }
    v->_slots[0] = static_cast<uintptr_t>(VYX_NIL);
}

}  // extern "C"
