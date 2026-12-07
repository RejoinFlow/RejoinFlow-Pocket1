#pragma once
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
static inline unsigned heap_caps_get_free_size(unsigned c){(void)c;return 100000;}
static inline unsigned heap_caps_get_largest_free_block(unsigned c){(void)c;return 100000;}
