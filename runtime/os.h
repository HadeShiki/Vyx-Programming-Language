#pragma once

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
