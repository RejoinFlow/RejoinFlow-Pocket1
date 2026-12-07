#include "../main/ota_trial.c"
#include "board_ota.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "ota_ui.generated.h"

static struct esp_timer {int marker;} handle;
static void (*on_timeout)(void *);
static jmp_buf restarted;
static unsigned created, armed, stopped, deleted, valid, invalid, drained;
static bool create_failure, arm_failure, commit_failure, timeout_during_commit;
static const char *reason;

int esp_timer_create(const esp_timer_create_args_t *args,esp_timer_handle_t *timer){
    assert(args->dispatch_method==ESP_TIMER_TASK&&!strcmp(args->name,"ota_trial"));
    created++;
    if(create_failure)return -1;
    on_timeout=args->callback;
    *timer=&handle;
    return ESP_OK;
}
int esp_timer_start_once(esp_timer_handle_t timer,uint64_t delay){
    assert(timer==&handle&&delay==120000000);
    armed++;
    return arm_failure?-1:ESP_OK;
}
int esp_timer_stop(esp_timer_handle_t timer){
    assert(timer==&handle);
    stopped++;
    return timeout_during_commit?-1:ESP_OK;
}
int esp_timer_delete(esp_timer_handle_t timer){
    assert(timer==&handle&&stopped==1);
    deleted++;
    return ESP_OK;
}
int esp_ota_mark_app_valid_cancel_rollback(void){
    assert(cb_ota_trial_active());
    valid++;
    if(timeout_during_commit)on_timeout(NULL);
    return commit_failure?-1:ESP_OK;
}
int esp_ota_mark_app_invalid_rollback_and_reboot(void){
    assert(cb_ota_trial_active()&&reason&&drained==1);
    invalid++;
    assert(!cb_ota_trial_finish(CB_OTA_BOOT_OK));
    return -1; /* Exercise the explicit reset if the ESP-IDF rollback API returns. */
}
_Noreturn void esp_restart(void){longjmp(restarted,1);}
void cb_boot_trace(const char *marker){reason=marker;}
bool usb_serial_jtag_is_driver_installed(void){return true;}
int usb_serial_jtag_wait_tx_done(uint32_t ticks){
    assert(ticks==pdMS_TO_TICKS(50));
    drained++;
    return ESP_OK;
}

static void reset(void){
    trial_state=TRIAL_IDLE;
    trial_timer=NULL;
    on_timeout=NULL;
    reason=NULL;
    created=armed=stopped=deleted=valid=invalid=drained=0;
    create_failure=arm_failure=commit_failure=timeout_during_commit=false;
}
static void failed(const char *marker,unsigned attempted_commits){
    assert(cb_ota_trial_active()&&!cb_ota_trial_finish(CB_OTA_BOOT_OK));
    assert(reason&&!strcmp(reason,marker)&&drained==1);
    assert(invalid==1&&valid==attempted_commits&&!stopped&&!deleted);
    if(on_timeout)on_timeout(NULL);
    assert(invalid==1);
}
static void assert_progress_frame(unsigned stage,unsigned percent,unsigned filled){
    static uint8_t frame[792*66];
    memset(frame,0xff,sizeof(frame));
    cb_ota_ui(frame,stage);
    cb_ota_ui_progress(frame,percent);

    unsigned plotted=0;
    for(unsigned x=80;x<448;x++){
        bool filled_pixel=!(frame[505*66+x/8]&(0x80u>>(x%8)));
        assert(filled_pixel==(plotted<filled));
        plotted+=filled_pixel;
    }
    assert(plotted==filled);
    assert(frame[505*66+9]==0&&frame[505*66+56]==0);
    assert(frame[495*66+10]==0xff&&frame[519*66+10]==0);

    unsigned ink=0;
    for(unsigned i=402*66;i<464*66;i++)ink+=frame[i]!=0xff;
    assert(ink>200);
}

int main(void){
    assert_progress_frame(CB_OTA_TRANSFER,0,0);
    assert_progress_frame(CB_OTA_TRANSFER,41,150);
    assert_progress_frame(CB_OTA_TRANSFER,100,368);
    assert_progress_frame(CB_OTA_VERIFY,75,276);
    assert_progress_frame(CB_OTA_VERIFY,100,368);
    puts("PASS OTA renderer: large numeric progress with exact empty, partial and full fill");
    const unsigned check=40,transfer=51,verify=56,restart=57;
    assert(cb_ota_phase_waiting(check,check,check-1,1999,CB_OTA_FAST_FRAME_MS));
    assert(!cb_ota_phase_waiting(check,check,check-1,2000,CB_OTA_FAST_FRAME_MS));
    assert(!cb_ota_phase_waiting(check+1,verify-1,verify-3,500,CB_OTA_FAST_FRAME_MS));
    assert(cb_ota_phase_waiting(check+1,verify-1,check,100,CB_OTA_FAST_FRAME_MS));
    assert(!cb_ota_phase_waiting(UINT32_MAX-1,2,0,500,CB_OTA_FAST_FRAME_MS));
    /* An intermediate receipt cannot satisfy either final percentage. */
    assert(cb_ota_phase_waiting(transfer,transfer,transfer-1,500,CB_OTA_FAST_FRAME_MS));
    assert(!cb_ota_phase_waiting(transfer,transfer,transfer,500,CB_OTA_FAST_FRAME_MS));
    assert(cb_ota_phase_waiting(verify,verify,transfer,0,CB_OTA_CRITICAL_FRAME_MS));
    assert(cb_ota_phase_waiting(verify,verify,verify-1,0,CB_OTA_CRITICAL_FRAME_MS));
    assert(!cb_ota_phase_waiting(verify,verify,verify,550,CB_OTA_CRITICAL_FRAME_MS));
    assert(!cb_ota_phase_waiting(verify,verify,verify-1,6000,CB_OTA_CRITICAL_FRAME_MS));
    assert(cb_ota_phase_waiting(restart,restart,verify,55999,CB_OTA_ACTIVE_REFRESH_MS));
    assert(!cb_ota_phase_waiting(restart,restart,verify,56000,CB_OTA_ACTIVE_REFRESH_MS));
    assert(!cb_ota_phase_waiting(restart,restart,restart,5000,CB_OTA_ACTIVE_REFRESH_MS));
    puts("PASS OTA phase display ranges, separate verify/restart receipts and bounded waits");
    reset();
    assert(!cb_ota_trial_active()&&!cb_ota_trial_finish(CB_OTA_BOOT_OK)&&!valid);
    cb_ota_trial_start();
    assert(cb_ota_trial_active()&&created==1&&armed==1);
    timeout_during_commit=true;
    assert(cb_ota_trial_finish(CB_OTA_BOOT_OK));
    on_timeout(NULL);
    assert(!cb_ota_trial_active()&&valid==1&&stopped==1&&deleted==1&&!reason&&!invalid);

    reset();
    cb_ota_trial_start();
    if(setjmp(restarted)==0){on_timeout(NULL);assert(false);}
    failed("ota-trial-watchdog",0);

    reset();
    cb_ota_trial_start();
    if(setjmp(restarted)==0){cb_ota_trial_finish(CB_OTA_BOOT_DISPLAY_TIMEOUT);assert(false);}
    failed("ota-trial-display-timeout",0);

    reset();
    cb_ota_trial_start();
    commit_failure=true;
    if(setjmp(restarted)==0){cb_ota_trial_finish(CB_OTA_BOOT_OK);assert(false);}
    failed("ota-trial-commit",1);

    reset();
    create_failure=true;
    if(setjmp(restarted)==0){cb_ota_trial_start();assert(false);}
    failed("ota-trial-timer-setup",0);
    assert(created==1&&!armed);

    reset();
    arm_failure=true;
    if(setjmp(restarted)==0){cb_ota_trial_start();assert(false);}
    failed("ota-trial-timer-setup",0);
    assert(created==1&&armed==1);

    puts("PASS V3 OTA trial: bounded one-shot, only one terminal action in either race order, startup failure, health failure, validation failure and diagnostic flush");
}
