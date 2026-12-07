#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t failures, non_memory_failures;
} cb_tf_disk_epoch_t;

#ifdef CB_TF_DMA_RESERVE
cb_tf_disk_epoch_t cb_tf_disk_epoch(void);
#else
static inline cb_tf_disk_epoch_t cb_tf_disk_epoch(void)
{
    return (cb_tf_disk_epoch_t){0};
}
#endif

static inline bool cb_tf_disk_low_memory_since(cb_tf_disk_epoch_t before)
{
    const cb_tf_disk_epoch_t now = cb_tf_disk_epoch();
    return now.failures != before.failures && now.non_memory_failures == before.non_memory_failures;
}
