#pragma once
#include <stdbool.h>

typedef enum {
    CB_OTA_BOOT_OK,
    CB_OTA_BOOT_SAFETY,
    CB_OTA_BOOT_MEMORY,
    CB_OTA_BOOT_NVS,
    CB_OTA_BOOT_DISPLAY_WORKER,
    CB_OTA_BOOT_KEY_WORKER,
    CB_OTA_BOOT_STORAGE,
    CB_OTA_BOOT_BOOK_WORKER,
    CB_OTA_BOOT_DISPLAY_TIMEOUT,
    CB_OTA_BOOT_TIMER_SETUP,
    CB_OTA_BOOT_WATCHDOG,
    CB_OTA_BOOT_COMMIT
} cb_ota_boot_failure_t;

bool cb_ota_trial_active(void);
void cb_ota_trial_start(void);
bool cb_ota_trial_finish(cb_ota_boot_failure_t failure);
