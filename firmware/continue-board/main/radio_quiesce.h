#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
/* Caller already pauses speculative live work and owns the radio lease.
 * No RF/NVS operation is admitted until all earlier transport owners drain. */
bool cb_radio_quiesce(atomic_uint *requests,uint64_t deadline);
