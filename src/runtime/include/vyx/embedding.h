#pragma once

#include <stddef.h>
#include <stdint.h>

#include "vyx/gc.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque handle to a Vyx VM state.  One state per thread; not thread-safe. */
typedef struct VyxState VyxState;

/* Opaque handle to a Vyx value.  Returned by value; the caller owns every
   VyxValue it receives and must call vyx_value_release() when done with it.
   For primitive types (nil, bool, int, double) release is a no-op. */
typedef struct VyxValue {
    uintptr_t _slots[4];  /* opaque storage; interpreted by the implementation */
} VyxValue;

/* Value type tags, mirroring ir::Constant's variant alternatives. */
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

/* Structured error codes returned by embedding API functions. */
typedef enum {
    VYX_ERROR_NONE = 0,           /* no error */
    VYX_ERROR_INVALID_ARGUMENT,   /* null pointer or bad argument */
    VYX_ERROR_COMPILE,            /* parse/sema/compile failure */
    VYX_ERROR_RUNTIME,            /* VM execution failure */
    VYX_ERROR_NOT_FOUND,          /* function or variable not found */
    VYX_ERROR_OUT_OF_MEMORY,      /* allocation failure */
} VyxError;

/* C-callable native function signature.  `argc`/`argv` hold the arguments;
   the return value becomes the call result.  `user_data` is the pointer
   passed to vyx_register_native. */
typedef VyxValue (*VyxNativeFn)(VyxState* state, int argc, VyxValue* argv, void* user_data);

/* ----- Simple (Python-like) API ----- */

/* Compile and run `source` in one call.  Returns 1 on success, 0 on error. */
int vyx_exec(VyxState* state, const char* source, const char* filename);

/* Compile `source`, run it, and capture the result in `out`.  `out` must be
   released by the caller with vyx_value_release().  Returns 1 on success. */
int vyx_eval(VyxState* state, const char* source, const char* filename,
             VyxValue* out);

/* Convenience accessors: return a pointer to the value's contents that is
   valid until the next API call on this state.  No vyx_value_release()
   needed for primitives. */
const char* vyx_str(VyxValue* v);
long long vyx_int(VyxValue* v);
double vyx_num(VyxValue* v);
int vyx_bool(VyxValue* v);

/* ----- State lifecycle ----- */

VyxState* vyx_state_create(void);

/* Create a state with the given GC mode (tracing or manual). */
VyxState* vyx_state_create_with_mode(VyxGCMode mode);

void vyx_state_destroy(VyxState* state);

/* Last error message from the state, or NULL if none.  Valid until the next
   API call on this state. */
const char* vyx_state_last_error(const VyxState* state);

/* ----- Compilation ----- */

/* Compile Vyx source text into the state.  `filename` is used only for
   diagnostics.  Returns 1 on success, 0 on error (call vyx_state_last_error). */
int vyx_compile(VyxState* state, const char* source, const char* filename);

/* Load (parse + sema-check) Vyx source text into the state without emitting
   bytecode.  A later call to vyx_compile will emit bytecode from the loaded
   IR.  Returns 1 on success, 0 on error (call vyx_state_last_error). */
int vyx_load_source(VyxState* state, const char* source, const char* filename);

/* Run the compiled program's `main`.  Returns 1 on success, 0 on error. */
int vyx_run(VyxState* state);

/* Call a named Vyx function with `argc` arguments from `argv`, writing the
   result to `out`.  Returns 1 on success, 0 on error.  The caller owns `out`
   and must call vyx_value_release() when done. */
int vyx_call(VyxState* state, const char* name, int argc, const VyxValue* argv,
             VyxValue* out);

/* ----- Native function registration ----- */

/* Register a C function callable from Vyx as `name`.  `user_data` is
   passed through to the callback. */
void vyx_register_native(VyxState* state, const char* name, VyxNativeFn fn,
                         void* user_data);

/* ----- Value inspection ----- */

VyxValueType vyx_value_type(const VyxValue* v);

int vyx_value_is_nil(const VyxValue* v);
int vyx_value_get_bool(const VyxValue* v);
long long vyx_value_get_int(const VyxValue* v);
double vyx_value_get_double(const VyxValue* v);
const char* vyx_value_get_string(const VyxValue* v);
int vyx_value_get_array_len(const VyxValue* v);

/* ----- Value creation ----- */

VyxValue vyx_value_nil(void);
VyxValue vyx_value_bool(int b);
VyxValue vyx_value_int(long long v);
VyxValue vyx_value_double(double v);
VyxValue vyx_value_string(const char* s);

/* ----- Value ownership ----- */

void vyx_value_release(VyxValue* v);

#ifdef __cplusplus
}
#endif
