#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Owned by the network task, or protected by host_lock for receiver requests.
 * A skipped attempt never advances the retry state. No catch-up bursts. */
typedef struct {uint64_t due;uint32_t delay;} cb_retry_t;
static inline uint32_t cb_retry_remaining(const cb_retry_t *r,uint64_t now){
    return r->due>now?(uint32_t)((r->due-now)>30000?30000:r->due-now):0;
}
static inline void cb_retry_reset(cb_retry_t *r){r->due=0;r->delay=0;}
static inline void cb_retry_defer(cb_retry_t *r,uint64_t now,uint32_t initial){
    r->delay=r->delay? (r->delay>=15000?30000:r->delay*2):initial;
    r->due=now+r->delay;
}

/* Fixed cadence for radio scans; receiver HTTP keeps exponential backoff. */
static inline void cb_retry_after(cb_retry_t *r,uint64_t now,uint32_t delay){r->delay=0;r->due=now+delay;}
