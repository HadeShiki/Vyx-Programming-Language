#pragma once

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

#define VYX_NIL_INT (-9223372036854775807LL - 1LL)
#define VYX_NIL_DOUBLE_BITS 0x7FF8D1A7D1A7D1A7ULL

#ifdef __cplusplus
extern "C" {
#endif

/* Line-oriented output. Every call terminates the line, matching the
   interpreter, so `print` behaves identically on both backends. */
void vyxrt_print_int(long long value);
void vyxrt_print_double(double value);
void vyxrt_print_str(const char* text);
void vyxrt_print_cell_int(long long value);
void vyxrt_print_cell_double(double value);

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
int vyxrt_write_file_n(const char* path, const char* data, size_t length);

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

/* Concurrency primitives used by the LLVM native backend. Spawn runs a
   module function (by index into @vyxrt_fn_table) on a new OS thread with up
   to eight boxed i64 arguments and returns a thread id. Channels are
   mutex/condition-variable monitored rendezvous or buffered channels. */
int64_t vyxrt_spawn(int64_t fn_index,
                    int64_t a0, int64_t a1, int64_t a2, int64_t a3,
                    int64_t a4, int64_t a5, int64_t a6, int64_t a7);
void vyxrt_yield(void);
void* vyxrt_chan_new(int64_t capacity);
void vyxrt_chan_send(void* chan, int64_t value);
int64_t vyxrt_chan_recv(void* chan);
void vyxrt_chan_close(void* chan);

/* Function table indexed by IR function index, emitted by the LLVM backend so
   vyxrt_spawn can look up a function pointer at run time. */
extern void* const vyxrt_fn_table[];
extern int vyxrt_fn_table_count;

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

int vyxrt_fs_exists(const char* path);
/* Lists a directory as a JSON array of its entry names (files and
   subdirectories), sorted, with each name JSON-escaped. Returns "[]" when
   the path cannot be opened. The returned buffer is heap allocated and
   owned by the caller. */
char* vyxrt_fs_list_dir(const char* path);

int vyxrt_fs_remove(const char* path);

/* Upvalue cells: heap-allocated boxes shared between closures and their
   enclosing scopes.  A cell holds one boxed value (void* to a GC-managed
   Constant payload).  While open, reads/writes go through the cell
   pointer; once closed the value is copied in and subsequent reads
   return the closed copy. */
typedef struct VyxUpvalue VyxUpvalue;

VyxUpvalue* vyxrt_upvalue_new(void);
void* vyxrt_upvalue_get(VyxUpvalue* cell);
void vyxrt_upvalue_set(VyxUpvalue* cell, void* value);
void vyxrt_upvalue_close(VyxUpvalue* cell);

/* Closure object: a function pointer plus its upvalue cells. */
typedef struct VyxClosure VyxClosure;

VyxClosure* vyxrt_closure_new(void* fn_ptr, int num_upvalues, void** cells);
void* vyxrt_closure_fn(VyxClosure* closure);
void* vyxrt_closure_upvalue(VyxClosure* closure, int index);
void** vyxrt_closure_cells(VyxClosure* closure);
void vyxrt_closure_close_all(VyxClosure* closure);

#ifdef __cplusplus
}
#endif
