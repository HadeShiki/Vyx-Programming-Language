#include "os.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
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

static size_t vyxrtUtf8Step(const char* text, size_t index, size_t length) {
    unsigned char c = (unsigned char)text[index];
    size_t step = 1;
    if ((c & 0xE0) == 0xC0) step = 2;
    else if ((c & 0xF0) == 0xE0) step = 3;
    else if ((c & 0xF8) == 0xF0) step = 4;
    if (index + step > length) return 1;
    for (size_t j = 1; j < step; ++j) {
        if (((unsigned char)text[index + j] & 0xC0) != 0x80) return 1;
    }
    return step;
}

long long vyxrt_str_len(const char* text) {
    if (!text) return 0;
    size_t length = strlen(text);
    long long count = 0;
    for (size_t i = 0; i < length;) {
        i += vyxrtUtf8Step(text, i, length);
        ++count;
    }
    return count;
}

char* vyxrt_str_char_at(const char* text, long long index) {
    if (!text || index < 0) return copyRange("", 0);
    size_t length = strlen(text);
    long long current = 0;
    for (size_t i = 0; i < length;) {
        size_t step = vyxrtUtf8Step(text, i, length);
        if (current == index) return copyRange(text + i, step);
        i += step;
        ++current;
    }
    return copyRange("", 0);
}

char* vyxrt_str_substr(const char* text, long long start, long long length) {
    if (!text) return copyRange("", 0);
    size_t size = strlen(text);
    if (start < 0) start = 0;
    size_t i = 0;
    long long current = 0;
    while (i < size && current < start) {
        i += vyxrtUtf8Step(text, i, size);
        ++current;
    }
    if (i >= size) return copyRange("", 0);
    size_t begin = i;
    long long taken = 0;
    while (i < size && (length < 0 || taken < length)) {
        i += vyxrtUtf8Step(text, i, size);
        ++taken;
    }
    return copyRange(text + begin, i - begin);
}

int vyxrt_str_contains(const char* text, const char* needle) {
    if (!text || !needle) return 0;
    return strstr(text, needle) != NULL;
}

long long vyxrt_str_index_of(const char* text, const char* needle) {
    if (!text || !needle) return -1;
    const char* found = strstr(text, needle);
    if (!found) return -1;
    size_t prefix = (size_t)(found - text);
    long long count = 0;
    for (size_t i = 0; i < prefix;) {
        i += vyxrtUtf8Step(text, i, prefix);
        ++count;
    }
    return count;
}

int vyxrt_str_equal(const char* a, const char* b) {
    if (!a || !b) return a == b;
    return strcmp(a, b) == 0;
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

struct VyxUpvalue {
    int closed;
    void* value;   /* heap-allocated boxed Constant payload */
};

VyxUpvalue* vyxrt_upvalue_new(void) {
    VyxUpvalue* cell = (VyxUpvalue*)calloc(1, sizeof(VyxUpvalue));
    return cell;
}

void* vyxrt_upvalue_get(VyxUpvalue* cell) {
    if (!cell) return NULL;
    return cell->value;
}

void vyxrt_upvalue_set(VyxUpvalue* cell, void* value) {
    if (!cell) return;
    cell->value = value;
}

void vyxrt_upvalue_close(VyxUpvalue* cell) {
    if (!cell) return;
    cell->closed = 1;
}

struct VyxClosure {
    void* fn_ptr;
    int num_upvalues;
    struct VyxUpvalue** cells;  /* array of VyxUpvalue* */
};

VyxClosure* vyxrt_closure_new(void* fn_ptr, int num_upvalues, void** cells) {
    VyxClosure* c = (VyxClosure*)calloc(1, sizeof(VyxClosure));
    if (!c) return NULL;
    c->fn_ptr = fn_ptr;
    c->num_upvalues = num_upvalues;
    if (num_upvalues > 0) {
        c->cells = (struct VyxUpvalue**)calloc((size_t)num_upvalues, sizeof(struct VyxUpvalue*));
        if (!c->cells) {
            free(c);
            return NULL;
        }
        for (int i = 0; i < num_upvalues; ++i) {
            c->cells[i] = (struct VyxUpvalue*)cells[i];
        }
    } else {
        c->cells = NULL;
    }
    return c;
}

void* vyxrt_closure_fn(VyxClosure* closure) {
    if (!closure) return NULL;
    return closure->fn_ptr;
}

void* vyxrt_closure_upvalue(VyxClosure* closure, int index) {
    if (!closure) return NULL;
    if (index < 0 || index >= closure->num_upvalues) return NULL;
    return closure->cells[index];
}

void vyxrt_closure_close_all(VyxClosure* closure) {
    if (!closure) return;
    for (int i = 0; i < closure->num_upvalues; ++i) {
        if (closure->cells[i]) {
            vyxrt_upvalue_close(closure->cells[i]);
        }
    }
}

void** vyxrt_closure_cells(VyxClosure* closure) {
    if (!closure) return NULL;
    return (void**)closure->cells;
}

double vyxrt_math_sqrt(double x) { return x >= 0.0 ? sqrt(x) : 0.0; }
double vyxrt_math_sin(double x) { return sin(x); }
double vyxrt_math_cos(double x) { return cos(x); }
double vyxrt_math_pow(double x, double y) { return pow(x, y); }
double vyxrt_math_floor(double x) { return floor(x); }
double vyxrt_math_ceil(double x) { return ceil(x); }
double vyxrt_math_abs(double x) { return fabs(x); }

double vyxrt_time_now(void) {
#if defined(_WIN32)
    return (double)GetTickCount64() / 1000.0;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

void vyxrt_time_sleep_ms(int ms) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec req = { .tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L };
    nanosleep(&req, NULL);
#endif
}

static unsigned long long g_rng_state = 88172645463325252ULL;

void vyxrt_random_seed(unsigned long long seed) {
    g_rng_state = seed ? seed : 88172645463325252ULL;
}

static unsigned long long xorshift(unsigned long long* state) {
    unsigned long long x = *state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *state = x;
    return x;
}

long long vyxrt_random_int(long long min, long long max) {
    if (min > max) { long long t = min; min = max; max = t; }
    unsigned long long range = (unsigned long long)(max - min) + 1ULL;
    unsigned long long r = xorshift(&g_rng_state);
    return (long long)(min + (long long)(r % range));
}

double vyxrt_random_double(void) {
    return (double)xorshift(&g_rng_state) / (double)0xFFFFFFFFFFFFFFFFULL;
}

int vyxrt_fs_exists(const char* path) {
#if defined(_WIN32)
    DWORD attrs = GetFileAttributesA(path);
    return attrs != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

typedef struct {
    char* data;
    size_t length;
    size_t capacity;
} StringBuilder;

static char* duplicateString(const char* text) {
    const size_t length = strlen(text);
    char* copy = (char*)malloc(length + 1);
    if (!copy) return NULL;
    memcpy(copy, text, length + 1);
    return copy;
}

static int stringBuilderAppend(StringBuilder* builder, const char* text, size_t length) {
    if (builder->length + length + 1 > builder->capacity) {
        size_t capacity = builder->capacity ? builder->capacity : 32;
        while (capacity < builder->length + length + 1) capacity *= 2;
        char* resized = (char*)realloc(builder->data, capacity);
        if (!resized) return 0;
        builder->data = resized;
        builder->capacity = capacity;
    }
    memcpy(builder->data + builder->length, text, length);
    builder->length += length;
    builder->data[builder->length] = '\0';
    return 1;
}

static int stringBuilderAppendString(StringBuilder* builder, const char* text) {
    return stringBuilderAppend(builder, text, strlen(text));
}

static int stringBuilderAppendJsonString(StringBuilder* builder, const char* text) {
    if (!stringBuilderAppend(builder, "\"", 1)) return 0;
    for (const unsigned char* p = (const unsigned char*)text; *p; ++p) {
        switch (*p) {
            case '"': if (!stringBuilderAppend(builder, "\\\"", 2)) return 0; break;
            case '\\': if (!stringBuilderAppend(builder, "\\\\", 2)) return 0; break;
            case '\b': if (!stringBuilderAppend(builder, "\\b", 2)) return 0; break;
            case '\f': if (!stringBuilderAppend(builder, "\\f", 2)) return 0; break;
            case '\n': if (!stringBuilderAppend(builder, "\\n", 2)) return 0; break;
            case '\r': if (!stringBuilderAppend(builder, "\\r", 2)) return 0; break;
            case '\t': if (!stringBuilderAppend(builder, "\\t", 2)) return 0; break;
            default:
                if (*p < 0x20) {
                    char escape[7];
                    snprintf(escape, sizeof(escape), "\\u%04x", *p);
                    if (!stringBuilderAppend(builder, escape, strlen(escape))) return 0;
                } else {
                    if (!stringBuilderAppend(builder, (const char*)p, 1)) return 0;
                }
        }
    }
    return stringBuilderAppend(builder, "\"", 1);
}

#if defined(_WIN32)
static int collectDirectoryEntries(const char* dir, char*** namesOut, size_t* countOut) {
    const size_t dirLength = strlen(dir);
    const int trailingSeparator = dirLength > 0 && (dir[dirLength - 1] == '\\' || dir[dirLength - 1] == '/');
    char* pattern = (char*)malloc(dirLength + (trailingSeparator ? 0 : 1) + 2);
    if (!pattern) return 0;
    memcpy(pattern, dir, dirLength);
    size_t offset = dirLength;
    if (!trailingSeparator) pattern[offset++] = '\\';
    pattern[offset++] = '*';
    pattern[offset] = '\0';

    WIN32_FIND_DATAA findData;
    HANDLE handle = FindFirstFileA(pattern, &findData);
    free(pattern);
    if (handle == INVALID_HANDLE_VALUE) return 0;

    size_t count = 0;
    size_t capacity = 0;
    char** names = NULL;
    int failed = 0;
    do {
        if (strcmp(findData.cFileName, ".") != 0 && strcmp(findData.cFileName, "..") != 0) {
            if (count == capacity) {
                const size_t nextCapacity = capacity ? capacity * 2 : 16;
                char** resized = (char**)realloc(names, nextCapacity * sizeof(char*));
                if (!resized) { failed = 1; break; }
                names = resized;
                capacity = nextCapacity;
            }
            names[count] = duplicateString(findData.cFileName);
            if (!names[count]) { failed = 1; break; }
            ++count;
        }
    } while (FindNextFileA(handle, &findData));
    FindClose(handle);

    if (failed) {
        for (size_t i = 0; i < count; ++i) free(names[i]);
        free(names);
        return 0;
    }
    *namesOut = names;
    *countOut = count;
    return 1;
}
#else
static int collectDirectoryEntries(const char* dir, char*** namesOut, size_t* countOut) {
    DIR* directory = opendir(dir);
    if (!directory) return 0;

    size_t count = 0;
    size_t capacity = 0;
    char** names = NULL;
    int failed = 0;
    struct dirent* entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        if (count == capacity) {
            const size_t nextCapacity = capacity ? capacity * 2 : 16;
            char** resized = (char**)realloc(names, nextCapacity * sizeof(char*));
            if (!resized) { failed = 1; break; }
            names = resized;
            capacity = nextCapacity;
        }
        names[count] = duplicateString(entry->d_name);
        if (!names[count]) { failed = 1; break; }
        ++count;
    }
    closedir(directory);

    if (failed) {
        for (size_t i = 0; i < count; ++i) free(names[i]);
        free(names);
        return 0;
    }
    *namesOut = names;
    *countOut = count;
    return 1;
}
#endif

static int compareNames(const void* left, const void* right) {
    return strcmp(*(const char* const*)left, *(const char* const*)right);
}

char* vyxrt_fs_list_dir(const char* path) {
    StringBuilder builder;
    builder.data = NULL;
    builder.length = 0;
    builder.capacity = 0;
    char** names = NULL;
    size_t count = 0;
    int ok = stringBuilderAppend(&builder, "[", 1);

    if (ok && path) ok = collectDirectoryEntries(path, &names, &count);

    if (ok) {
        if (count > 1) qsort(names, count, sizeof(char*), compareNames);
        for (size_t i = 0; i < count && ok; ++i) {
            if (i > 0 && !stringBuilderAppend(&builder, ",", 1)) { ok = 0; break; }
            if (!stringBuilderAppendJsonString(&builder, names[i])) { ok = 0; break; }
        }
        if (ok && !stringBuilderAppend(&builder, "]", 1)) ok = 0;
    }

    for (size_t i = 0; i < count; ++i) free(names[i]);
    free(names);
    if (!ok) {
        free(builder.data);
        return duplicateString("[]");
    }
    return builder.data;
}

int vyxrt_fs_remove(const char* path) {
    if (!path) return 0;
    return remove(path) == 0 ? 1 : 0;
}
