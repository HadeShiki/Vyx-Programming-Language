#include "os.h"

#include <stdio.h>
#include <windows.h>

void vyxrt_print_int(long long value) {
    printf("%lld\n", value);
}

void vyxrt_print_str(const char* text) {
    fputs(text, stdout);
    putchar('\n');
}

void vyxrt_sleep_ms(int ms) {
    Sleep((DWORD)ms);
}
