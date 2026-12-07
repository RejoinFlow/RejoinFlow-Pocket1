#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CB_CACHE_SECTOR_BYTES = 4096 };
typedef struct {
    void *context;
    bool (*read)(void *,size_t,void *,size_t);
    bool (*erase)(void *,size_t,size_t);
    bool (*write)(void *,size_t,const void *,size_t);
    /* Cancellation/yield between sectors. Never called between erase/write. */
    bool (*step)(void *);
} cb_cache_io_t;

/* Update changed sectors, preserving adjacent bytes in a shared sector.
 * Caller invalidates the inactive generation first and commits magic last.
 * Source and scratch must not overlap. The persistent cache layout is unchanged. */
bool cb_cache_update(const cb_cache_io_t *,size_t,const void *,size_t,
    uint8_t scratch[CB_CACHE_SECTOR_BYTES]);
