#pragma once
#include "app.h"
const char *cb_phone_setup_begin(void);
void cb_phone_setup_end(void);
void cb_phone_setup_tick(void);
bool cb_phone_setup_active(void);
bool cb_phone_setup_pending(void);
unsigned cb_phone_setup_revision(void);
unsigned cb_phone_setup_frame(uint8_t *frame);
const char *cb_phone_setup_commit(unsigned shown_revision);
/* Caller owns cb_lock; this never performs I/O. */
bool cb_phone_setup_confirmable_locked(void);
/* Worker calls after tick; teardown/restart only after the result grace. */
bool cb_phone_setup_restart_ready(void);
/* USB-only last-start diagnostics; no credentials or display/online proof. */
void cb_phone_setup_usb_status(cJSON *out);
void cb_phone_setup_boot_diagnostics_init(void);
