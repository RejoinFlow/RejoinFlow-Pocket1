#include "ota_trial.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <stdatomic.h>
#ifdef CB_STARTUP_TRACE
#include "app.h"
#include "driver/usb_serial_jtag.h"
#endif

enum { TRIAL_IDLE, TRIAL_WAITING, TRIAL_TERMINAL };
static atomic_uint trial_state;
static esp_timer_handle_t trial_timer;

bool cb_ota_trial_active(void){
    return trial_state!=TRIAL_IDLE;
}

/* The timeout and main task can race on different cores. Only the winner may
   change the boot slot. Keep trial UI and operations guarded while it does so. */
static bool claim_terminal(void){
    unsigned expected=TRIAL_WAITING;
    return atomic_compare_exchange_strong(&trial_state,&expected,TRIAL_TERMINAL);
}

static _Noreturn void rollback(cb_ota_boot_failure_t failure){
#ifdef CB_STARTUP_TRACE
    static const char *const markers[]={
        [CB_OTA_BOOT_SAFETY]="ota-trial-safety",
        [CB_OTA_BOOT_MEMORY]="ota-trial-memory",
        [CB_OTA_BOOT_NVS]="ota-trial-nvs",
        [CB_OTA_BOOT_DISPLAY_WORKER]="ota-trial-display-worker",
        [CB_OTA_BOOT_KEY_WORKER]="ota-trial-key-worker",
        [CB_OTA_BOOT_STORAGE]="ota-trial-storage",
        [CB_OTA_BOOT_BOOK_WORKER]="ota-trial-book-worker",
        [CB_OTA_BOOT_DISPLAY_TIMEOUT]="ota-trial-display-timeout",
        [CB_OTA_BOOT_TIMER_SETUP]="ota-trial-timer-setup",
        [CB_OTA_BOOT_WATCHDOG]="ota-trial-watchdog",
        [CB_OTA_BOOT_COMMIT]="ota-trial-commit"
    };
    cb_boot_trace(markers[failure]);
    if(usb_serial_jtag_is_driver_installed())
        (void)usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(50));
#else
    (void)failure;
#endif
    esp_ota_mark_app_invalid_rollback_and_reboot();
    esp_restart();
}

static void trial_timeout(void *unused){
    (void)unused;
    if(claim_terminal())rollback(CB_OTA_BOOT_WATCHDOG);
}

void cb_ota_trial_start(void){
    trial_state=TRIAL_WAITING;
    const esp_timer_create_args_t config={
        .callback=trial_timeout,
        .dispatch_method=ESP_TIMER_TASK,
        .name="ota_trial"
    };
    if(esp_timer_create(&config,&trial_timer)!=ESP_OK||
       esp_timer_start_once(trial_timer,UINT64_C(120000000))!=ESP_OK)
        (void)cb_ota_trial_finish(CB_OTA_BOOT_TIMER_SETUP);
}

bool cb_ota_trial_finish(cb_ota_boot_failure_t failure){
    if(!claim_terminal())return false;
    if(failure!=CB_OTA_BOOT_OK)rollback(failure);
    if(esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK)rollback(CB_OTA_BOOT_COMMIT);
    (void)esp_timer_stop(trial_timer);
    (void)esp_timer_delete(trial_timer);
    trial_state=TRIAL_IDLE;
    return true;
}
