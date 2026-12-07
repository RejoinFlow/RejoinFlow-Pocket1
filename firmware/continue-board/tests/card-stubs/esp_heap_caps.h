#pragma once
#include <stddef.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
void *heap_caps_calloc(size_t,size_t,unsigned);

#include <stdlib.h>
static inline void *heap_caps_malloc(size_t bytes,unsigned caps){(void)caps;return malloc(bytes);}
