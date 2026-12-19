# Vyx Embedding API

C ABI for host applications to embed and run Vyx programs. One `VyxState` per thread; not thread-safe.

## Header

`runtime/include/vyx/embedding.h` — the complete public API in a single C header.

## Types

### VyxState

Opaque handle to a Vyx VM state. Created with `vyx_state_create()`, destroyed with `vyx_state_destroy()`.

### VyxValue

Opaque value handle returned by value. Caller owns every `VyxValue` received and must call `vyx_value_release()` when done. Primitives (nil, bool, int, double) release is a no-op. Strings own a heap-allocated copy that `vyx_value_release()` frees.

```c
typedef struct VyxValue {
    uintptr_t _slots[4];
} VyxValue;
```

### VyxValueType

```c
typedef enum {
    VYX_NIL = 0,
    VYX_BOOL = 1,
    VYX_INT = 2,
    VYX_DOUBLE = 3,
    VYX_STRING = 4,
    VYX_ARRAY = 5,
    VYX_DICT = 6,
    VYX_CLOSURE = 7,
} VyxValueType;
```

### VyxNativeFn

C function callable from Vyx as a native.

```c
typedef VyxValue (*VyxNativeFn)(VyxState* state, int argc, VyxValue* argv, void* user_data);
```

### VyxError

Structured error codes.

```c
typedef enum {
    VYX_ERROR_NONE = 0,
    VYX_ERROR_INVALID_ARGUMENT,
    VYX_ERROR_COMPILE,
    VYX_ERROR_RUNTIME,
    VYX_ERROR_NOT_FOUND,
    VYX_ERROR_OUT_OF_MEMORY,
} VyxError;
```

Errors are currently surfaced via `vyx_state_last_error()` (string message). `VyxError` is defined for future structured-error support.

## State Lifecycle

### vyx_state_create

```c
VyxState* vyx_state_create(void);
```

Create a new Vyx state. Returns NULL on allocation failure. Pre-registers runtime natives (math, time, random, fs).

### vyx_state_destroy

```c
void vyx_state_destroy(VyxState* state);
```

Destroy a state and release all resources. Safe to call with NULL.

### vyx_state_last_error

```c
const char* vyx_state_last_error(const VyxState* state);
```

Return the last error message, or NULL if none. Valid until the next API call on this state.

## Compilation & Execution

### vyx_load_source

```c
int vyx_load_source(VyxState* state, const char* source, const char* filename);
```

Parse + sema-check Vyx source text into an internal IR module, without emitting bytecode. A subsequent `vyx_compile()` call will emit bytecode from the loaded IR. Returns 1 on success, 0 on error. No imports are resolved; `filename` is used only for diagnostics.

### vyx_compile

```c
int vyx_compile(VyxState* state, const char* source, const char* filename);
```

Compile Vyx source text into the state. If source was previously loaded via `vyx_load_source`, emits bytecode from the loaded IR; otherwise parses, sema-checks, lowers, optimizes, verifies, and emits in one step. `filename` is used only for diagnostics. Returns 1 on success, 0 on error.

### vyx_run

```c
int vyx_run(VyxState* state);
```

Run the compiled program's `main` function. Returns 1 on success, 0 on error.

### vyx_exec

```c
int vyx_exec(VyxState* state, const char* source, const char* filename);
```

Convenience: compile + run in one call. Equivalent to `vyx_compile` followed by `vyx_run`.

### vyx_eval

```c
int vyx_eval(VyxState* state, const char* source, const char* filename,
             VyxValue* out);
```

Convenience: compile + run `main` + capture the return value in `out`. `out` must be released with `vyx_value_release()`. Requires the source to define a `main` function.

## Calling Vyx Functions

### vyx_call

```c
int vyx_call(VyxState* state, const char* name, int argc,
             const VyxValue* argv, VyxValue* out);
```

Call a named Vyx function or registered native. Returns 1 on success, 0 on error. `out` must be released with `vyx_value_release()`.

If `name` matches a registered native, the native callback is invoked. Otherwise the named Vyx function is looked up in the compiled module and executed.

## Native Registration

### vyx_register_native

```c
void vyx_register_native(VyxState* state, const char* name,
                         VyxNativeFn fn, void* user_data);
```

Register a C function callable from Vyx bytecode as `name`. `user_data` is passed through to the callback.

## Value Inspection

```c
VyxValueType vyx_value_type(const VyxValue* v);
int vyx_value_is_nil(const VyxValue* v);
int vyx_value_get_bool(const VyxValue* v);
long long vyx_value_get_int(const VyxValue* v);
double vyx_value_get_double(const VyxValue* v);
const char* vyx_value_get_string(const VyxValue* v);
int vyx_value_get_array_len(const VyxValue* v);
```

Convenience accessors (pointer valid until next API call on this state):

```c
const char* vyx_str(VyxValue* v);
long long vyx_int(VyxValue* v);
double vyx_num(VyxValue* v);
int vyx_bool(VyxValue* v);
```

## Value Creation

```c
VyxValue vyx_value_nil(void);
VyxValue vyx_value_bool(int b);
VyxValue vyx_value_int(long long v);
VyxValue vyx_value_double(double v);
VyxValue vyx_value_string(const char* s);
```

`vyx_value_string` makes a heap-allocated copy of the string; release with `vyx_value_release()`.

## Value Ownership

```c
void vyx_value_release(VyxValue* v);
```

Release a value. For strings, frees the heap-allocated copy. For primitives, no-op. After release, the value is nil.

## Example

See `embedding/example.c` for a complete C host program demonstrating compile, run, call, native registration, and value inspection.

## Thread Safety

Not thread-safe. One `VyxState` per thread; do not share state across threads without external synchronization.
