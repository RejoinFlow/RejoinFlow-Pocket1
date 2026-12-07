#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Panel-owned state; call open, key and frame with cb_lock held. Only the
 * panel worker calls tick, including after forced panel cancellation. */
void cb_writer_open_locked(void);
bool cb_writer_busy(void);
void cb_writer_key_locked(const char *key, bool held);
void cb_writer_frame_locked(uint8_t *frame);
bool cb_writer_tick(bool active, bool *close);
