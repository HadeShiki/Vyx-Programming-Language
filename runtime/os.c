#include "os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#endif

void vyxrt_print_int(long long value) {
    printf("%lld\n", value);
}

void vyxrt_print_double(double value) {
    printf("%g\n", value);
}

void vyxrt_print_str(const char* text) {
    fputs(text ? text : "nil", stdout);
    putchar('\n');
}

static char* copyRange(const char* text, size_t length) {
    char* out = (char*)malloc(length + 1);
    if (!out) return NULL;
    if (length) memcpy(out, text, length);
    out[length] = '\0';
    return out;
}

char* vyxrt_concat(const char* left, const char* right) {
    if (!left) left = "";
    if (!right) right = "";
    const size_t a = strlen(left);
    const size_t b = strlen(right);
    char* out = (char*)malloc(a + b + 1);
    if (!out) return NULL;
    memcpy(out, left, a);
    memcpy(out + a, right, b + 1);
    return out;
}

char* vyxrt_int_to_str(long long value) {
    char buffer[32];
    const int written = snprintf(buffer, sizeof(buffer), "%lld", value);
    if (written <= 0) return copyRange("", 0);
    const size_t size = (size_t)written < sizeof(buffer) ? (size_t)written : sizeof(buffer) - 1;
    return copyRange(buffer, size);
}

char* vyxrt_double_to_str(double value) {
    char buffer[64];
    const int written = snprintf(buffer, sizeof(buffer), "%g", value);
    if (written <= 0) return copyRange("", 0);
    const size_t size = (size_t)written < sizeof(buffer) ? (size_t)written : sizeof(buffer) - 1;
    return copyRange(buffer, size);
}

void vyxrt_sleep_ms(int ms) {
    if (ms <= 0) return;
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000);
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}
