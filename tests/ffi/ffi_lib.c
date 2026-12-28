/* Test native library for the language-level FFI (Phase 2). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* int64_t add(int64_t a, int64_t b) */
int64_t ffi_add(int64_t a, int64_t b) { return a + b; }

/* double f64_mul(double a, double b) */
double f64_mul(double a, double b) { return a * b; }

/* bool ffi_is_even(int64_t n) */
int ffi_is_even(int64_t n) { return (n & 1) == 0; }

/* const char* ffi_greet(const char* name) -- returns a static string */
const char* ffi_greet(const char* name) {
    static char buf[256];
    snprintf(buf, sizeof buf, "hello, %s", name);
    return buf;
}

/* int64_t ffi_sum3(int64_t a, int64_t b, int64_t c) */
int64_t ffi_sum3(int64_t a, int64_t b, int64_t c) { return a + b + c; }

/* void ffi_noop(void) */
void ffi_noop(void) { }