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

char* vyxrt_read_line(void) {
    size_t capacity = 128;
    size_t length = 0;
    char* buffer = (char*)malloc(capacity);
    if (!buffer) return copyRange("", 0);
    int c;
    int sawAny = 0;
    while ((c = fgetc(stdin)) != EOF) {
        sawAny = 1;
        if (c == '\n') break;
        if (length + 1 >= capacity) {
            capacity *= 2;
            char* next = (char*)realloc(buffer, capacity);
            if (!next) break;
            buffer = next;
        }
        buffer[length++] = (char)c;
    }
    if (!sawAny) {
        free(buffer);
        return copyRange("", 0);
    }
    while (length > 0 && buffer[length - 1] == '\r') --length;
    buffer[length] = '\0';
    return buffer;
}

long long vyxrt_read_int(void) {
    char* line = vyxrt_read_line();
    if (!line) return 0;
    long long value = strtoll(line, NULL, 10);
    free(line);
    return value;
}

double vyxrt_read_double(void) {
    char* line = vyxrt_read_line();
    if (!line) return 0.0;
    double value = strtod(line, NULL);
    free(line);
    return value;
}

long long vyxrt_str_len(const char* text) {
    return text ? (long long)strlen(text) : 0;
}

char* vyxrt_str_char_at(const char* text, long long index) {
    if (!text || index < 0 || (size_t)index >= strlen(text)) return copyRange("", 0);
    return copyRange(text + index, 1);
}

char* vyxrt_str_substr(const char* text, long long start, long long length) {
    if (!text) return copyRange("", 0);
    size_t size = strlen(text);
    if (start < 0) start = 0;
    if ((size_t)start >= size) return copyRange("", 0);
    size_t remaining = size - (size_t)start;
    size_t count = length < 0 ? remaining : (size_t)length;
    if (count > remaining) count = remaining;
    return copyRange(text + start, count);
}

int vyxrt_str_contains(const char* text, const char* needle) {
    if (!text || !needle) return 0;
    return strstr(text, needle) != NULL;
}

long long vyxrt_str_index_of(const char* text, const char* needle) {
    if (!text || !needle) return -1;
    const char* found = strstr(text, needle);
    return found ? (long long)(found - text) : -1;
}

void vyxrt_fatal_div_zero(void) {
    vyxrt_raise("division by zero");
}

void vyxrt_fatal_overflow(void) {
    vyxrt_raise("integer overflow");
}

void vyxrt_exit(long long code) {
    exit((int)code);
}

char* vyxrt_read_file(const char* path) {
    if (!path) return copyRange("", 0);
    FILE* file = fopen(path, "rb");
    if (!file) return copyRange("", 0);
    size_t capacity = 256;
    size_t length = 0;
    char* buffer = (char*)malloc(capacity);
    if (!buffer) {
        fclose(file);
        return copyRange("", 0);
    }
    for (;;) {
        if (length + 1 >= capacity) {
            capacity *= 2;
            char* next = (char*)realloc(buffer, capacity);
            if (!next) break;
            buffer = next;
        }
        size_t got = fread(buffer + length, 1, capacity - length - 1, file);
        if (got == 0) break;
        length += got;
    }
    fclose(file);
    buffer[length] = '\0';
    return buffer;
}

int vyxrt_write_file(const char* path, const char* text) {
    if (!path || !text) return 0;
    FILE* file = fopen(path, "wb");
    if (!file) return 0;
    size_t length = strlen(text);
    int ok = fwrite(text, 1, length, file) == length;
    if (fclose(file) != 0) ok = 0;
    return ok;
}

static VyxHandler* vyxrt_top_handler = NULL;
static char vyxrt_error_buffer[256];

VyxHandler* vyxrt_handler_new(void) {
    return (VyxHandler*)calloc(1, sizeof(VyxHandler));
}

void vyxrt_handler_free(VyxHandler* handler) {
    free(handler);
}

void vyxrt_handler_link(VyxHandler* handler) {
    handler->prev = vyxrt_top_handler;
    vyxrt_top_handler = handler;
}

void vyxrt_handler_pop(VyxHandler* handler) {
    if (vyxrt_top_handler == handler) vyxrt_top_handler = handler->prev;
}

void vyxrt_raise(const char* message) {
    const char* text = message ? message : "runtime error";
    size_t i = 0;
    while (text[i] && i + 1 < sizeof(vyxrt_error_buffer)) {
        vyxrt_error_buffer[i] = text[i];
        ++i;
    }
    vyxrt_error_buffer[i] = '\0';
    if (!vyxrt_top_handler) {
        fprintf(stderr, "runtime error: %s\n", vyxrt_error_buffer);
        exit(1);
    }
    VyxHandler* handler = vyxrt_top_handler;
    vyxrt_top_handler = handler->prev;
    longjmp(handler->buf, 1);
}

const char* vyxrt_last_error(void) {
    return vyxrt_error_buffer;
}
