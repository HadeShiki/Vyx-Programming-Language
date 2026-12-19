# Embedding API

**Status:** Documented current C ABI (verified) + target API markers.  
**Audience:** Embedders, runtime engineers.

---

## 1. Current C ABI (verified, C17)

All runtime functions are `extern "C"` in `runtime/alloc.h` and `runtime/os.h`.

### 1.1 Memory (`alloc.h`)

```c
void* vyxrt_alloc(size_t size);
void  vyxrt_free(void* ptr);     // no-op in current implementation
void  vyxrt_reset(void);
```

### 1.2 I/O (`os.h`)

```c
void vyxrt_print_int(long long value);
void vyxrt_print_double(double value);
void vyxrt_print_str(const char* text);
void vyxrt_sleep_ms(int ms);

char* vyxrt_read_line(void);
long long vyxrt_read_int(void);
double vyxrt_read_double(void);

char* vyxrt_read_file(const char* path);
int vyxrt_write_file(const char* path, const char* text);
int vyxrt_fs_remove(const char* path);
int vyxrt_fs_exists(const char* path);
char* vyxrt_fs_list_dir(const char* path);

double vyxrt_math_sqrt(double x);
double vyxrt_math_sin(double x);
double vyxrt_math_cos(double x);
double vyxrt_math_pow(double x, double y);
double vyxrt_math_floor(double x);
double vyxrt_math_ceil(double x);
double vyxrt_math_abs(double x);

double vyxrt_time_now(void);
void vyxrt_time_sleep_ms(int ms);

void vyxrt_random_seed(unsigned long long seed);
long long vyxrt_random_int(long long min, long long max);
double vyxrt_random_double(void);

char* vyxrt_concat(const char* left, const char* right);
char* vyxrt_int_to_str(long long value);
char* vyxrt_double_to_str(double value);
```

### 1.3 C++ compiler-as-library API

No stable `vyx/cpp.hpp` or `vyx.h` public compiler API exists yet. The `driver/` CLI is the primary interface. Blueprint mentions `vyx/cpp.hpp` (compiler-as-library) and `vyx.h` (C ABI for embedding) but neither is implemented.

### 1.4 What an embedder can do today

- Link `vyxrt` (static) into a C/C++ application.
- Call `vyxrt_print_int` / `vyxrt_print_str` / `vyxrt_sleep_ms` from Vyx code via `print`.
- Call `vyxrt_alloc` / `vyxrt_free` / `vyxrt_reset` directly (but `free` is a no-op).

### 1.5 What an embedder cannot do today

- Create/destroy a Vyx runtime state (no `vyx_state_create` / `vyx_state_destroy`).
- Load/compile/execute Vyx source from C (no `vyx_compile` / `vyx_run` C API).
- Call Vyx functions from C/C++ (no function lookup or invocation API).
- Register native functions callable from Vyx (no `vyx_register_native` API).
- Pass structured values between host and Vyx (no value get/set API).
- Handle runtime errors from C (no error out-parameter or callback API).
- Manage memory safely across the host/Vy boundary (no ownership documentation).

---

## 2. Target Embedding API (proposed)

Per the master prompt (Section 4.5), the embedding API should provide:

| Capability | Proposed C API | Status |
|------------|---------------|--------|
| Create/destroy state | `vyx_state* vyx_state_create(void); void vyx_state_destroy(vyx_state*);` | Not implemented |
| Load source | `vyx_error_t vyx_load_source(vyx_state*, const char* path, ...);` | Not implemented |
| Compile | `vyx_error_t vyx_compile(vyx_state*, const char* source, ...);` | Not implemented |
| Execute | `vyx_error_t vyx_run(vyx_state*, const char* entry, ...);` | Not implemented |
| Call Vyx function | `vyx_error_t vyx_call(vyx_state*, const char* name, vyx_value* args, int argc, vyx_value* out);` | Not implemented |
| Register native | `vyx_error_t vyx_register_native(vyx_state*, const char* name, vyx_native_fn fn, void* userdata);` | Not implemented |
| Value access | `vyx_value` type with type tag + getters (int/float/string/bool/nil) | Not implemented |
| Error handling | `vyx_error_t` out-parameter or callback; located diagnostics | Not implemented |
| Memory | `vyx_alloc`/`vyx_free` with ownership documentation | Not implemented |

### 2.2 Value type (proposed)

```c
typedef struct vyx_value vyx_value;
typedef enum { VYX_NIL, VYX_BOOL, VYX_INT, VYX_FLOAT, VYX_STRING, VYX_ARRAY } vyx_value_type;
vyx_value_type vyx_value_type_of(vyx_value);
bool           vyx_value_get_bool(vyx_value);
int64_t        vyx_value_get_int(vyx_value);
double         vyx_value_get_float(vyx_value);
const char*    vyx_value_get_string(vyx_value);
```

### 2.3 Ownership and lifetime (to be documented)

- Who owns `vyx_value` memory after `vyx_call` returns?
- Are strings null-terminated and UTF-8?
- Does the host or Vyx free strings returned from calls?
- Thread-safety guarantees for concurrent `vyx_state` use.

These must be documented before the embedding API is considered stable.

---

## 3. Relationship to Runtime

The embedding API builds on `runtime/` (alloc + os). The host links `vyxrt` and provides platform `os.c`. Native functions registered by the host can call `vyxrt_*` functions but must respect Vyx memory rules (no freeing Vyx-allocated memory with host `free`, etc.).

---

## 4. Gaps

1. No `vyx_state` type — no isolated runtime instances.
2. No C API for compile/run — CLI only.
3. No native function registration — Vyx cannot call host code (except `print`).
4. No `vyx_value` type — no host↔Vy value exchange.
5. No error API — errors go to stderr only.
6. No ownership documentation — unsafe for embedding.
