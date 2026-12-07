#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef CB_BOARD_V3_NON_TOUCH
void cb_ambient_start(void);
void cb_ambient_boot(void);
void cb_ambient_wake(void);
void cb_ambient_shutdown(void);
bool cb_ambient_diagnostics_active(void);
bool cb_ambient_apply_diagnostics(uint32_t rgb, uint32_t deadline);
void cb_ambient_interrupt_diagnostics(void);
void cb_ambient_set_reading(unsigned level);
unsigned cb_ambient_reading_level(void);
const char *cb_ambient_mode(void);
#else
static inline void cb_ambient_start(void) {}
static inline void cb_ambient_boot(void) {}
static inline void cb_ambient_shutdown(void) {}
static inline const char *cb_ambient_mode(void) { return "disabled"; }
#endif
