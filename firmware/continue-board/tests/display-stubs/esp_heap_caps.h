#pragma once
#include <stddef.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
void *heap_caps_malloc(size_t,unsigned);
#include <string.h>
static inline void *heap_caps_calloc(size_t n,size_t size,unsigned caps){void *p=heap_caps_malloc(n*size,caps);if(p)memset(p,0,n*size);return p;}
