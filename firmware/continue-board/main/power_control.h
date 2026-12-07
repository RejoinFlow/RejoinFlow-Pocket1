#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

/* Set/cleared under cb_lock; all new work admission must share that lock. */
extern atomic_bool cb_shutdown_requested;
bool cb_power_shutting_down(void);
bool cb_power_key_init(void);
bool cb_power_start(void);
#ifdef CB_BOARD_V3_NON_TOUCH
typedef struct {
    uint8_t observed,prior,current;
    bool sampled,cleared;
} cb_power_key_sample_t;
/* Only the key worker may read and clear owned latches during normal operation. */
cb_power_key_sample_t cb_power_key_sample(uint8_t *uncertain);
#endif
/* Call only after an acknowledged clear or readback proving that clear.
 * Return true for an ordinary short press; long gestures suppress release short. */
bool cb_power_irq(uint8_t observed_bits);
void cb_power_snapshot(const char **state, bool *released);
/* Board adapter owns its I2C bus mutex across 0x10 read/modify/write. */
bool cb_board_power_off(void);

void cb_power_drain_aux_irq(void);
