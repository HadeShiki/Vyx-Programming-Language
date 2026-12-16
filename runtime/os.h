#pragma once

#include <setjmp.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Line-oriented output. Every call terminates the line, matching the
   interpreter, so `print` behaves identically on both backends. */
void vyxrt_print_int(long long value);
void vyxrt_print_double(double value);
void vyxrt_print_str(const char* text);

char* vyxrt_read_line(void);
long long vyxrt_read_int(void);
double vyxrt_read_double(void);

long long vyxrt_str_len(const char* text);
char* vyxrt_str_char_at(const char* text, long long index);
char* vyxrt_str_substr(const char* text, long long start, long long length);
int vyxrt_str_contains(const char* text, const char* needle);
long long vyxrt_str_index_of(const char* text, const char* needle);
int vyxrt_str_equal(const char* a, const char* b);

void vyxrt_fatal_div_zero(void);
void vyxrt_fatal_overflow(void);
void vyxrt_exit(long long code);

char* vyxrt_read_file(const char* path);
int vyxrt_write_file(const char* path, const char* text);

typedef struct VyxHandler {
    jmp_buf buf;
    struct VyxHandler* prev;
} VyxHandler;

VyxHandler* vyxrt_handler_new(void);
void vyxrt_handler_free(VyxHandler* handler);
void vyxrt_handler_link(VyxHandler* handler);
void vyxrt_handler_pop(VyxHandler* handler);
void vyxrt_raise(const char* message);
const char* vyxrt_last_error(void);

/* String building. The returned buffer is heap allocated and owned by the
   caller; the LLVM backend never frees it, matching the VM's model where
   strings have no explicit lifetime. */
char* vyxrt_concat(const char* left, const char* right);
char* vyxrt_int_to_str(long long value);
char* vyxrt_double_to_str(double value);

void vyxrt_sleep_ms(int ms);

#ifdef __cplusplus
}
#endif
