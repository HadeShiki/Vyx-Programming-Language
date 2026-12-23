#include "os.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct VyxUpvalue {
    int closed;
    void* value;
};

struct VyxClosure {
    void* fn_ptr;
    int num_upvalues;
    VyxUpvalue** cells;
};

static uint64_t rng_state = 88172645463325252ULL;

static uint64_t next_random(void) {
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    rng_state = x;
    return x;
}

static char* duplicate_text(const char* text) {
    if (!text) text = "";
    size_t length = strlen(text);
    char* out = (char*)malloc(length + 1);
    if (!out) return NULL;
    memcpy(out, text, length + 1);
    return out;
}

static int utf8_step(const unsigned char* text, size_t* index, size_t length, uint32_t* codepoint) {
    size_t start = *index;
    if (start >= length) return 0;
    unsigned char first = text[start];
    size_t width = 0;
    uint32_t value = 0;
    if (first < 0x80) {
        width = 1;
        value = first;
    } else if ((first & 0xE0) == 0xC0 && first >= 0xC2) {
        width = 2;
        value = first & 0x1F;
    } else if ((first & 0xF0) == 0xE0) {
        width = 3;
        value = first & 0x0F;
    } else if ((first & 0xF8) == 0xF0 && first <= 0xF4) {
        width = 4;
        value = first & 0x07;
    } else {
        return 0;
    }
    if (start + width > length) return 0;
    for (size_t i = 1; i < width; ++i) {
        unsigned char byte = text[start + i];
        if ((byte & 0xC0) != 0x80) return 0;
        value = (value << 6) | (uint32_t)(byte & 0x3F);
    }
    if ((width == 3 && value < 0x800) || (width == 4 && value < 0x10000) ||
        value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
        return 0;
    }
    *index = start + width;
    if (codepoint) *codepoint = value;
    return 1;
}

static int utf8_valid(const char* text) {
    const unsigned char* bytes = (const unsigned char*)text;
    size_t length = strlen(text);
    size_t index = 0;
    while (index < length) {
        if (!utf8_step(bytes, &index, length, NULL)) return 0;
    }
    return 1;
}

static size_t utf8_count(const char* text) {
    const unsigned char* bytes = (const unsigned char*)text;
    size_t length = strlen(text);
    size_t index = 0;
    size_t count = 0;
    while (index < length) {
        if (!utf8_step(bytes, &index, length, NULL)) return (size_t)-1;
        ++count;
    }
    return count;
}

static size_t encode_utf8(uint32_t codepoint, char out[5]) {
    if (codepoint < 0x80) {
        out[0] = (char)codepoint;
        return 1;
    }
    if (codepoint < 0x800) {
        out[0] = (char)(0xC0 | (codepoint >> 6));
        out[1] = (char)(0x80 | (codepoint & 0x3F));
        return 2;
    }
    if (codepoint < 0x10000) {
        out[0] = (char)(0xE0 | (codepoint >> 12));
        out[1] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        out[2] = (char)(0x80 | (codepoint & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (codepoint >> 18));
    out[1] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
    out[3] = (char)(0x80 | (codepoint & 0x3F));
    return 4;
}

void vyxrt_print_int(long long value) {
    printf("%lld\n", value);
}

void vyxrt_print_double(double value) {
    printf("%g\n", value);
}

void vyxrt_print_str(const char* text) {
    puts(text ? text : "nil");
}

void vyxrt_print_cell_int(long long value) {
    if (value == VYX_NIL_INT) {
        puts("nil");
        return;
    }
    printf("%lld\n", value);
}

void vyxrt_print_cell_double(double value) {
    uint64_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    if (bits == VYX_NIL_DOUBLE_BITS) {
        puts("nil");
        return;
    }
    printf("%g\n", value);
}

char* vyxrt_read_line(void) {
    size_t capacity = 64;
    size_t length = 0;
    char* buffer = (char*)malloc(capacity);
    if (!buffer) return NULL;
    for (;;) {
        int ch = getchar();
        if (ch == EOF) break;
        if (ch == '\n') break;
        if (length + 1 >= capacity) {
            size_t next_capacity = capacity * 2;
            char* grown = (char*)realloc(buffer, next_capacity);
            if (!grown) {
                free(buffer);
                return NULL;
            }
            buffer = grown;
            capacity = next_capacity;
        }
        buffer[length++] = (char)ch;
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
    if (!text) return 0;
    size_t count = utf8_count(text);
    if (count == (size_t)-1) return (long long)strlen(text);
    return (long long)count;
}

char* vyxrt_str_char_at(const char* text, long long index) {
    if (!text || index < 0) return duplicate_text("");
    const unsigned char* bytes = (const unsigned char*)text;
    size_t length = strlen(text);
    size_t cursor = 0;
    long long current = 0;
    while (cursor < length) {
        size_t start = cursor;
        uint32_t codepoint = 0;
        if (!utf8_step(bytes, &cursor, length, &codepoint)) return duplicate_text("");
        if (current == index) {
            char encoded[5] = {0};
            size_t width = encode_utf8(codepoint, encoded);
            char* out = (char*)malloc(width + 1);
            if (!out) return NULL;
            memcpy(out, encoded, width);
            out[width] = '\0';
            return out;
        }
        (void)start;
        ++current;
    }
    return duplicate_text("");
}

char* vyxrt_str_substr(const char* text, long long start, long long length) {
    if (!text) return duplicate_text("");
    size_t count = utf8_count(text);
    if (count == (size_t)-1) return duplicate_text("");
    size_t begin = start < 0 ? 0 : (size_t)start;
    if (begin >= count) return duplicate_text("");
    size_t end = count;
    if (length >= 0) {
        uint64_t requested = (uint64_t)length;
        uint64_t limit = (uint64_t)begin + requested;
        end = limit < (uint64_t)count ? (size_t)limit : count;
    }
    const unsigned char* bytes = (const unsigned char*)text;
    size_t byte_length = strlen(text);
    size_t cursor = 0;
    size_t start_byte = byte_length;
    size_t end_byte = byte_length;
    size_t current = 0;
    while (cursor < byte_length) {
        if (current == begin) start_byte = cursor;
        if (current == end) {
            end_byte = cursor;
            break;
        }
        if (!utf8_step(bytes, &cursor, byte_length, NULL)) return duplicate_text("");
        ++current;
    }
    if (current == end) end_byte = cursor;
    if (start_byte > end_byte) start_byte = end_byte;
    size_t out_length = end_byte - start_byte;
    char* out = (char*)malloc(out_length + 1);
    if (!out) return NULL;
    memcpy(out, text + start_byte, out_length);
    out[out_length] = '\0';
    return out;
}

int vyxrt_str_contains(const char* text, const char* needle) {
    if (!text || !needle) return 0;
    if (!utf8_valid(text) || !utf8_valid(needle)) return 0;
    return strstr(text, needle) != NULL ? 1 : 0;
}

long long vyxrt_str_index_of(const char* text, const char* needle) {
    if (!text || !needle) return -1;
    if (!utf8_valid(text) || !utf8_valid(needle)) return -1;
    const char* found = strstr(text, needle);
    if (!found) return -1;
    size_t byte_offset = (size_t)(found - text);
    const unsigned char* bytes = (const unsigned char*)text;
    size_t cursor = 0;
    long long chars = 0;
    while (cursor < byte_offset) {
        if (!utf8_step(bytes, &cursor, byte_offset, NULL)) return -1;
        ++chars;
    }
    return chars;
}

int vyxrt_str_equal(const char* a, const char* b) {
    if (!a || !b) return a == b;
    return strcmp(a, b) == 0 ? 1 : 0;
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

char* vyxrt_concat(const char* left, const char* right) {
    const char* l = left ? left : "";
    const char* r = right ? right : "";
    size_t left_length = strlen(l);
    size_t right_length = strlen(r);
    char* out = (char*)malloc(left_length + right_length + 1);
    if (!out) return NULL;
    memcpy(out, l, left_length);
    memcpy(out + left_length, r, right_length + 1);
    return out;
}

char* vyxrt_int_to_str(long long value) {
    char buffer[32];
    int length = snprintf(buffer, sizeof(buffer), "%lld", value);
    if (length < 0) return duplicate_text("");
    char* out = (char*)malloc((size_t)length + 1);
    if (!out) return NULL;
    memcpy(out, buffer, (size_t)length + 1);
    return out;
}

char* vyxrt_double_to_str(double value) {
    char buffer[64];
    int length = snprintf(buffer, sizeof(buffer), "%g", value);
    if (length < 0) return duplicate_text("");
    char* out = (char*)malloc((size_t)length + 1);
    if (!out) return NULL;
    memcpy(out, buffer, (size_t)length + 1);
    return out;
}

double vyxrt_math_sqrt(double x) {
    return x >= 0.0 ? sqrt(x) : 0.0;
}

double vyxrt_math_sin(double x) {
    return sin(x);
}

double vyxrt_math_cos(double x) {
    return cos(x);
}

double vyxrt_math_pow(double x, double y) {
    return pow(x, y);
}

double vyxrt_math_floor(double x) {
    return floor(x);
}

double vyxrt_math_ceil(double x) {
    return ceil(x);
}

double vyxrt_math_abs(double x) {
    return fabs(x);
}

void vyxrt_random_seed(unsigned long long seed) {
    rng_state = seed == 0 ? 88172645463325252ULL : (uint64_t)seed;
}

long long vyxrt_random_int(long long min, long long max) {
    long long low = min;
    long long high = max;
    if (low > high) {
        long long temp = low;
        low = high;
        high = temp;
    }
    uint64_t range = (uint64_t)high - (uint64_t)low + 1;
    uint64_t value = next_random();
    if (range == 0) return (long long)value;
    return (long long)((uint64_t)low + value % range);
}

double vyxrt_random_double(void) {
    return (double)next_random() / (double)UINT64_MAX;
}

VyxUpvalue* vyxrt_upvalue_new(void) {
    VyxUpvalue* cell = (VyxUpvalue*)calloc(1, sizeof(VyxUpvalue));
    return cell;
}

void* vyxrt_upvalue_get(VyxUpvalue* cell) {
    return cell ? cell->value : NULL;
}

void vyxrt_upvalue_set(VyxUpvalue* cell, void* value) {
    if (cell) cell->value = value;
}

void vyxrt_upvalue_close(VyxUpvalue* cell) {
    if (cell) cell->closed = 1;
}

VyxClosure* vyxrt_closure_new(void* fn_ptr, int num_upvalues, void** cells) {
    VyxClosure* closure = (VyxClosure*)calloc(1, sizeof(VyxClosure));
    if (!closure) return NULL;
    closure->fn_ptr = fn_ptr;
    closure->num_upvalues = num_upvalues;
    if (num_upvalues > 0 && cells) {
        closure->cells = (VyxUpvalue**)malloc((size_t)num_upvalues * sizeof(VyxUpvalue*));
        if (!closure->cells) {
            free(closure);
            return NULL;
        }
        for (int i = 0; i < num_upvalues; ++i) {
            closure->cells[i] = (VyxUpvalue*)cells[i];
        }
    }
    return closure;
}

void* vyxrt_closure_fn(VyxClosure* closure) {
    return closure ? closure->fn_ptr : NULL;
}

void* vyxrt_closure_upvalue(VyxClosure* closure, int index) {
    if (!closure || index < 0 || index >= closure->num_upvalues || !closure->cells) return NULL;
    return closure->cells[index];
}

void vyxrt_closure_close_all(VyxClosure* closure) {
    if (!closure || !closure->cells) return;
    for (int i = 0; i < closure->num_upvalues; ++i) {
        vyxrt_upvalue_close(closure->cells[i]);
    }
}

void** vyxrt_closure_cells(VyxClosure* closure) {
    if (!closure) return NULL;
    return (void**)closure->cells;
}
