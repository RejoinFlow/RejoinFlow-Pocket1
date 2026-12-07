#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { CB_LIVE_PCM_BYTES=6400,CB_LIVE_WIRE_BYTES=6408,CB_LIVE_QUEUE_SLOTS=80,CB_LIVE_MAX_BYTES=1920000 };
typedef struct {
    uint8_t *memory;
    atomic_uint head,tail;
    atomic_bool ended,failed;
    size_t partial,total;
    unsigned sizes[CB_LIVE_QUEUE_SLOTS];
    uint32_t queued_ms[CB_LIVE_QUEUE_SLOTS];
    uint64_t (*clock_ms)(void);
} cb_live_queue_t;
void cb_live_queue_init(cb_live_queue_t *,uint8_t *);
bool cb_live_queue_push(cb_live_queue_t *,const uint8_t *,size_t);
void cb_live_queue_end(cb_live_queue_t *,bool cancel);
const uint8_t *cb_live_queue_peek(cb_live_queue_t *,size_t *);
void cb_live_queue_consume(cb_live_queue_t *);

