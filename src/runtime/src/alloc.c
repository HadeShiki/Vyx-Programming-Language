#include "alloc.h"

#include <stdlib.h>

#ifndef VYX_GC
#define VYX_GC 1
#endif

#if VYX_GC
static char pool[1 << 20];
static size_t used = 0;

void* vyxrt_alloc(size_t size) {
    if (used + size > sizeof(pool)) return NULL;
    void* p = pool + used;
    used += size;
    return p;
}

void vyxrt_free(void* ptr) {
    (void)ptr;
}

void vyxrt_reset(void) {
    used = 0;
}
#else
void* vyxrt_alloc(size_t size) {
    return malloc(size);
}

void vyxrt_free(void* ptr) {
    free(ptr);
}

void vyxrt_reset(void) {
}
#endif
