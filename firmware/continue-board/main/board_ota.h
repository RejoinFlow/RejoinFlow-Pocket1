#pragma once
#include "app.h"

typedef enum {
    CB_OTA_IDLE, CB_OTA_CHECK, CB_OTA_TRANSFER, CB_OTA_VERIFY,
    CB_OTA_RESTART, CB_OTA_TRIAL, CB_OTA_DONE, CB_OTA_ROLLBACK,
    CB_OTA_OFFLINE, CB_OTA_FAILED, CB_OTA_CURRENT, CB_OTA_POWER, CB_OTA_LEGACY, CB_OTA_NO_RELEASE
} cb_ota_stage_t;

enum { CB_OTA_FAST_FRAME_MS=2000, CB_OTA_CRITICAL_FRAME_MS=6000, CB_OTA_ACTIVE_REFRESH_MS=56000 };

static inline bool cb_ota_phase_waiting(unsigned first,unsigned last,unsigned painted,
                                        uint64_t elapsed,uint64_t limit)
{
    /* A transfer may paint any of its coalesced revisions. Unsigned
       differences keep the range valid across a revision wrap. */
    return painted-first>last-first&&elapsed<limit;
}

const char *cb_ota_start(const char *url);
const char *cb_ota_cancel(void);
bool cb_ota_key(const char *key, bool held, bool remote);
bool cb_ota_frame(uint8_t *frame, unsigned *revision);
void cb_ota_frame_shown(unsigned revision);
/* Adds a complete OTA snapshot. Call without cb_lock held. */
bool cb_ota_status(cJSON *out);
#ifdef CB_BOARD_V3_NON_TOUCH
#include "ota_trial.h"
void cb_ota_replace_done_locked(void);
void cb_ota_boot_begin(bool locks_ready);
bool cb_ota_boot_finish(cb_ota_boot_failure_t failure);
#else
void cb_ota_boot_begin(void);
void cb_ota_boot_finish(bool healthy);
#endif
