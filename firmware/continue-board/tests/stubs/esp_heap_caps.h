#pragma once
#include <stdlib.h>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_DMA 8
#ifdef CB_TEST_RAW_CAPS
void *heap_caps_malloc(size_t bytes,unsigned caps);
size_t heap_caps_get_largest_free_block(unsigned caps);
#else
static inline void *heap_caps_malloc(size_t bytes,unsigned caps){(void)caps;return malloc(bytes);}
#endif

#ifndef MALLOC_CAP_SPIRAM
#define MALLOC_CAP_SPIRAM 4
#endif
static inline void *heap_caps_calloc(size_t n,size_t bytes,unsigned caps){(void)caps;return calloc(n,bytes);}
