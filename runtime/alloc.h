#pragma once

#include <stddef.h>

void* vyxrt_alloc(size_t size);
void vyxrt_free(void* ptr);
void vyxrt_reset(void);
