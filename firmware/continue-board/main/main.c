#include "ui_locale.h"
#include "record_sections.generated.h"
#include "esp_psram.h"
#include "app.h"
#include <recording_writing_workflow.generated.h>
#include "board_ota.h"
#include "device_panel.h"
#ifdef CB_KEYBOARD_WRITING
#include "device_writing.h"
#endif
#include "hardware_diagnostics.h"
#include "device_settings.h"
#include "cloud_config.h"
#include "cloud_transport.h"
#include "cloud_ui.h"
#include "cloud_events.h"
#include "live_pcm.h"
#include "device_tools.h"
#include "key_wakeup.h"
#include "peripherals.h"
#include "imu.h"
#include "home_dashboard.h"
#include <imu_gestures.generated.h>
#include "shared_spi.h"
#include "media.h"
#include "books.h"
#include "nearby.h"
#include "capture_routing.h"
#include "card_audio.h"
#include "power_idle.h"
#include "esp_attr.h"
#include "card_audio.h"
#include "network_config.h"
#include "network_profiles.h"
#include "usb_command_line.h"
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_USB_OUTBOX_DISCARD)
#include "local_sparks_storage.h"
#endif
#include "clock.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "raw_books.h"
#include "usb_tf_books.h"
#endif
#include "network_status.h"
#include "wifi_diagnostics.h"
#include "wifi_scan.h"
#include "phone_setup.h"
#include "power_control.h"
#include "ambient_led.h"
#include "power_key_gesture.h"
#include "connection_feedback.h"
#include "record_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvs.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "key_state.h"
#include "key_scanner.h"
#include "action_input.h"
#include "action_gesture.h"
#include "action_dictation.h"
#include "zhihu_explore.h"
#include "mbedtls/sha256.h"
#include "nvs_flash.h"
SemaphoreHandle_t cb_lock,cb_fs_lock,cb_hw_lock;
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_safe,cb_memory_ok,cb_storage_ready,cb_wifi_ready;
atomic_uint cb_pending;
atomic_bool cb_rec_pressed,cb_record_latched,cb_always_on;
static atomic_uint recorder_epoch;
static struct {bool pending,enabled;unsigned epoch;uint64_t deadline;} recorder_control;
static atomic_uint record_motion_epoch=1;
static atomic_bool motion_waiting, motion_capture;
static struct {uint32_t epoch;uint64_t deadline;} record_motion;

static const char *always_on_state(void){
    if(!cb_safe||!cb_memory_ok||!cb_storage_ready||cb_audio_unsaved)return "fault";
    if(!cb_record_active)return "off";
    if(!cb_always_on||motion_capture)return "busy";
    if(cb_record_stop)return "stopping";
    return cb_haptic_sampling()?"recording":"starting";
}
void cb_always_on_receive(const cJSON *control,uint64_t sent_at){
    const char *boot=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(control,"bootId"));
    const cJSON *enabled=cJSON_GetObjectItemCaseSensitive(control,"enabled");
    double epoch=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(control,"epoch"));
    double ttl=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(control,"expiresInMs"));
    if(!boot||strcmp(boot,cb_boot_id)||!cJSON_IsBool(enabled)||!(ttl>0&&ttl<=15000))return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(epoch==atomic_load(&recorder_epoch)&&cb_now()<sent_at+(unsigned)ttl){
        recorder_control.pending=true;recorder_control.enabled=cJSON_IsTrue(enabled);
        recorder_control.epoch=(unsigned)epoch;recorder_control.deadline=sent_at+(unsigned)ttl;
    }
    xSemaphoreGive(cb_lock);
}
static void set_continuous(bool enabled){
    cb_always_on=enabled;
    cb_haptic_continuous(enabled);
}
bool cb_time_known,cb_utc_offset_known;
int cb_utc_offset_minutes;
uint64_t cb_unix_ms,cb_sync_ms;
uint8_t *cb_pcm,*cb_pcm_second;
char cb_boot_id[33],cb_hardware_id[33],cb_last_error[160],cb_record_state[32]="idle",cb_record_id[CB_ID];
cb_mode_t cb_mode=CB_PTT;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
cb_bundle_t *cb_bundle_storage;
#else
cb_bundle_t cb_bundle;
#endif
cb_page_t cb_displayed;
char cb_display_revision[CB_REVISION];
bool cb_display_valid,cb_display_context_valid;
char cb_notice[40];
int cb_selected=CB_BUILTIN_HOME,cb_display_requested=CB_BUILTIN_HOME;
/* Local diagnostic builds emit bounded, non-sensitive stage markers. */
#ifdef CB_STARTUP_TRACE
void cb_boot_trace(const char *stage){
    if(!usb_serial_jtag_is_driver_installed())return;
    char line[64];
    int count=snprintf(line,sizeof(line),"CB_BOOT %s\n",stage);
    if(count>0&&(size_t)count<sizeof(line))
        usb_serial_jtag_write_bytes(line,(size_t)count,pdMS_TO_TICKS(20));
}
#define boot_trace cb_boot_trace
#else
#define boot_trace(stage) ((void)0)
#endif
static TaskHandle_t recorder,key_worker,power_key_worker;
#ifdef CB_BOARD_V3_NON_TOUCH
static TaskHandle_t navigation_worker;
#endif
static cb_key_scanner_t key_scanner;
static bool ambient_boot_ready;
static void IRAM_ATTR key_interrupt(void *argument){
    const int pin=(int)(uintptr_t)argument;
    cb_key_wakeup_mask(pin);
    if(pin==HT_GPIO_KEY_LEFT_N)cb_key_scanner_irq(&key_scanner,0);
    else if(pin==HT_GPIO_KEY_RIGHT_N)cb_key_scanner_irq(&key_scanner,1);
    BaseType_t wake=pdFALSE;
    if(key_worker)vTaskNotifyGiveFromISR(key_worker,&wake);
    if(pin==HT_GPIO_PWR_IRQ_N&&power_key_worker)vTaskNotifyGiveFromISR(power_key_worker,&wake);
    if(wake)portYIELD_FROM_ISR();
}
static cb_record_t job;
static int job_previous_selection;
static uint32_t job_indicator_token;
atomic_bool cb_home_after_record,cb_host_telemetry,cb_host_workflow;
static atomic_uint key_scan_tick;
static atomic_bool key_scan_seen;
static void key_scanner_status(cJSON *out){
 /* No fabricated ESP_OK if the scanner task never initialized. */
 if(atomic_load(&key_scan_seen))cb_key_scanner_status(&key_scanner,out);
}
uint64_t cb_now(void){return (uint64_t)esp_timer_get_time()/1000;}
void cb_id(char out[33]){for(unsigned i=0;i<4;i++)snprintf(out+i*8,9,"%08lx",(unsigned long)esp_random());}
void cb_error(const char *s){xSemaphoreTake(cb_lock,portMAX_DELAY);snprintf(cb_last_error,sizeof(cb_last_error),"%s",s?s:"Unknown error");xSemaphoreGive(cb_lock);}
static char last_recording_notice[40];
static uint64_t last_recording_notice_at;
void cb_notify(const char *text){
    if(!strcmp(text,"SAVED ON DEVICE")||!strcmp(text,"RECEIVED BY COMPUTER"))return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    snprintf(cb_notice,sizeof(cb_notice),"%s",text);
    if(cb_recording_refusal_notice(text)){
        strcpy(last_recording_notice,cb_notice);last_recording_notice_at=cb_now();
    }
    cb_display_requested=(cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING)?cb_selected:CB_BUILTIN_HOME;
    xSemaphoreGive(cb_lock);
}
void cb_record_set_state(const char *s){xSemaphoreTake(cb_lock,portMAX_DELAY);snprintf(cb_record_state,sizeof(cb_record_state),"%s",s);cb_record_ui_state_locked(s);xSemaphoreGive(cb_lock);}
static void add_firmware_report(cJSON *out){
    cJSON *report=cJSON_CreateObject();
    if(!report)return;
    if(!cJSON_AddStringToObject(report,"model",HT_BOARD_ID)||
       !cJSON_AddNullToObject(report,"hardwareRevision")||
       !cJSON_AddStringToObject(report,"runningVersion",CB_VERSION)||
       !cb_ota_status(report)||!cJSON_AddItemToObject(out,"firmwareReport",report))cJSON_Delete(report);
}
static cJSON *status_snapshot(bool cloud_firmware_report){
    cJSON *o=cJSON_CreateObject();xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(last_recording_notice[0]){
        cJSON_AddStringToObject(o,"lastRecordingNotice",last_recording_notice);
        cJSON_AddNumberToObject(o,"lastRecordingNoticeAgeMs",(double)(cb_now()-last_recording_notice_at));
    }
    const char *display=!strcmp(cb_record_state,"saving")?"saving":cb_record_active?"recording":
        !cb_display_valid||cb_display_busy||cb_notice[0]?"unconfirmed":cb_displayed.page==CB_HOME?"home":"ready";
    cb_action_dictation_status_locked(o);
    cb_management_target_locked(o);
    if(cb_cloud_enabled()){
        cb_panel_status_locked(o);
        if(!strcmp(display,"unconfirmed")&&!cb_display_busy&&!cb_notice[0]&&!cb_panel_active())
            cb_record_ui_note_status_locked(o);
    }
    cJSON_AddStringToObject(o,"hardwareId",cb_hardware_id);if(CB_UI_LOCALE_EN)cJSON_AddStringToObject(o,"uiLocale",CB_UI_LOCALE);cJSON_AddStringToObject(o,"bootId",cb_boot_id);
#ifdef CB_BOARD_V3_NON_TOUCH
    cJSON_AddStringToObject(o,"ambientLedMode",cb_ambient_mode());
#endif
    bool report_frame=cb_display_valid;
    cJSON_AddStringToObject(o,"bundleRevision",report_frame?cb_display_revision:"");
    cJSON_AddStringToObject(o,"frameId",report_frame?cb_displayed.id:"");
    cJSON_AddStringToObject(o,"displayState",display);cJSON_AddStringToObject(o,"recordingState",cb_record_state);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cloud_firmware_report&&cb_cloud_enabled()&&!strcmp(cb_record_state,"idle"))
        cb_display_home_zhihu_status_locked(o);
#endif
    cb_live_question_status_locked(o);
    if(cb_cloud_enabled()){
        cJSON *mode=cJSON_AddObjectToObject(o,"alwaysOn");
        cJSON_AddNumberToObject(mode,"version",1);cJSON_AddNumberToObject(mode,"epoch",recorder_epoch);
        cJSON_AddStringToObject(mode,"state",always_on_state());
    }
    if(cb_record_id[0])cJSON_AddStringToObject(o,"recordingId",cb_record_id);
    cJSON_AddNumberToObject(o,"pendingRecordings",cb_pending);
    cJSON_AddStringToObject(o,"recordingMode",cb_mode==CB_SWITCH?"switch":cb_mode==CB_TOGGLE?"toggle":"ptt");cJSON_AddBoolToObject(o,"timeKnown",cb_time_known&&cb_now()-cb_sync_ms<86400000);
    unsigned cache_pages=cb_bundle.count;char cache_revision[CB_REVISION];strcpy(cache_revision,cb_bundle.revision);
    xSemaphoreGive(cb_lock);
    if(cb_host_telemetry){
        cJSON *t=cJSON_CreateObject();cb_display_usb_status(t);
        if(cb_cloud_enabled())cb_wifi_profiles_usb_status(t);
        cJSON_AddStringToObject(t,"firmware",CB_VERSION);cJSON_AddBoolToObject(t,"storageReady",cb_storage_ready);
        cJSON_AddNumberToObject(t,"workflowVersion",1);cJSON_AddBoolToObject(t,"unsavedAudio",cb_audio_unsaved);cJSON_AddNumberToObject(t,"recordingSlotCapacityBytes",CB_PCM_BYTES);
        if(cb_host_workflow||cb_cloud_enabled())cJSON_AddStringToObject(t,"cachedBundleRevision",cache_revision);
        cJSON_AddNumberToObject(t,"cachePages",cache_pages);cJSON_AddNumberToObject(t,"cacheMaxPages",CB_MAX_PAGES);
        cJSON_AddNumberToObject(t,"navigationVersion",CB_EXPLORE_NAVIGATION_VERSION);
        if(cb_cloud_enabled())cJSON_AddNumberToObject(t,"recordingWritingWorkflowVersion",CB_RECORDING_WRITING_WORKFLOW_VERSION);
        if(cb_cloud_enabled()){
#ifdef CB_BOARD_V3_NON_TOUCH
            cJSON_AddNumberToObject(t,"nativeBundleHomeVersion",1);
            cJSON_AddNumberToObject(t,"homeZhihuVersion",CB_HOME_ZHIHU_VERSION);
#endif
            cJSON_AddNumberToObject(t,"imuGestureVersion",CB_IMU_GESTURE_VERSION);
            cJSON_AddBoolToObject(t,"tripleTapToRecordApplied",cb_tools_knock_enabled());
        }
        cb_imu_status(t);cb_tools_status(t);cb_cloud_ui_status(t);
        if(xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
            cJSON_AddNumberToObject(t,"recordingSlots",cb_storage_capacity_locked());
            cb_media_status_locked(t);cb_books_status(t);cb_nearby_status(t);cb_capture_routing_status(t);cb_pm_status(t);xSemaphoreGive(cb_fs_lock);}
        /* Legacy LAN clients require recordingSlots whenever telemetry is
           included. A busy file writer still sends the ordinary heartbeat. */
        if(cb_cloud_enabled()||cJSON_GetObjectItemCaseSensitive(t,"recordingSlots"))cJSON_AddItemToObject(o,"telemetry",t);
        else cJSON_Delete(t);
    }
    if(cb_cloud_enabled()&&!cJSON_GetObjectItemCaseSensitive(o,"telemetry")){
        cJSON *minimal=cJSON_AddObjectToObject(o,"telemetry");
        if(minimal){cJSON_AddNumberToObject(minimal,"navigationVersion",CB_EXPLORE_NAVIGATION_VERSION);
            cJSON_AddNumberToObject(minimal,"recordingWritingWorkflowVersion",CB_RECORDING_WRITING_WORKFLOW_VERSION);cb_wifi_profiles_usb_status(minimal);
#ifdef CB_BOARD_V3_NON_TOUCH
            cJSON_AddNumberToObject(minimal,"nativeBundleHomeVersion",1);
            cJSON_AddNumberToObject(minimal,"homeZhihuVersion",CB_HOME_ZHIHU_VERSION);
            cJSON_AddStringToObject(minimal,"cachedBundleRevision",cache_revision);
            cb_cloud_ui_typography_status(minimal);
#endif
        }
    }
    if(cb_cloud_enabled()){
        if(cloud_firmware_report)add_firmware_report(o);
        cb_diagnostics_report(o);
    }
    return o;
}
cJSON *cb_status(void){return status_snapshot(true);}
static void usb_status(void){
    boot_trace("status-snapshot");cJSON *o=status_snapshot(false);boot_trace("status-snapshot-ready");
    cb_phone_setup_usb_status(o);
    cb_wifi_profiles_usb_status(o);
    cb_navigation_input_status(o);
    cb_settings_status(o);cJSON_AddStringToObject(o,"type","status");cJSON_AddStringToObject(o,"board",HT_BOARD_ID);cJSON_AddStringToObject(o,"firmware",CB_VERSION);
    cJSON_AddNumberToObject(o,"recordingStatusVersion",1);
    cb_audio_diagnostics_t mic;cb_audio_diagnostics(&mic);cJSON *audio=cJSON_AddObjectToObject(o,"audioInit");
    cJSON_AddNumberToObject(audio,"version",1);cJSON_AddNumberToObject(audio,"attempts",mic.attempts);cJSON_AddNumberToObject(audio,"failures",mic.failures);cJSON_AddBoolToObject(audio,"lastAttemptSucceeded",mic.last_attempt_succeeded);
    cJSON_AddNumberToObject(audio,"lastFailureCode",mic.last_failure_code);cJSON_AddNumberToObject(audio,"lastFailureStage",mic.last_failure_stage);cJSON_AddNumberToObject(audio,"lastFailureAtMs",mic.last_failure_at_ms);
    cJSON_AddNumberToObject(audio,"internalFreeBytesAtFailure",mic.internal_free_at_failure);cJSON_AddNumberToObject(audio,"largestDmaBlockAtFailure",mic.largest_dma_at_failure);
    cb_audio_capture_status(o);
#ifdef ESP_PLATFORM
    cJSON *memory=cJSON_AddObjectToObject(o,"runtimeMemory");
    cJSON_AddBoolToObject(memory,"xipFromPsram",CONFIG_SPIRAM_FETCH_INSTRUCTIONS&&CONFIG_SPIRAM_RODATA);
    cJSON_AddNumberToObject(memory,"internalFreeBytes",heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(memory,"internalLargestBlock",heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    cJSON_AddNumberToObject(memory,"dmaFreeBytes",heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
    cJSON_AddNumberToObject(memory,"dmaLargestBlock",heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
    cJSON_AddNumberToObject(memory,"psramFreeBytes",heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(memory,"psramLargestBlock",heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
#endif

    cJSON_AddBoolToObject(o,"unsavedAudio",cb_audio_unsaved);
#ifdef CB_BOARD_V3_NON_TOUCH
    cJSON_AddNumberToObject(o,"usbClockVersion",1);
    cb_raw_usb_index_status(o);
    cb_books_usb_reader_timing(o);
    const cb_record_ui_t capture=cb_record_ui_snapshot();
    cJSON_AddBoolToObject(o,"recordingLocked",capture.user_locked&&cb_record_active&&!cb_record_stop);
    cJSON_AddBoolToObject(o,"recordingLockAvailable",capture.lock_available&&cb_record_active&&!cb_record_stop);
    int recording_free=-1;
    if(xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
        cb_media_status_locked(o);cb_books_status(o);
        recording_free=cb_storage_pools_status_locked(cJSON_GetObjectItemCaseSensitive(o,"storage"));
        xSemaphoreGive(cb_fs_lock);
    }
#else
    int recording_free=cb_storage_free_slots();
#endif
    cJSON_AddNumberToObject(o,"recordingFreeSlots",recording_free);
    cJSON_AddStringToObject(o,"transcriptionMode",cb_cloud_enabled()?"cloud_streaming":"after_upload");
    cJSON_AddNumberToObject(o,"receiverTransferVersion",1);
    cJSON_AddNumberToObject(o,"wifiScanVersion",1);
    cJSON_AddNumberToObject(o,"updateScreenVersion",1);cb_ota_status(o);
    cJSON_AddNumberToObject(o,"resetReason",esp_reset_reason());
    cJSON_AddNumberToObject(o,"uptimeMs",(double)cb_now());
    if(key_scan_seen)cJSON_AddNumberToObject(o,"keyScanAgeMs",(uint32_t)((uint32_t)cb_now()-key_scan_tick));
    else cJSON_AddNullToObject(o,"keyScanAgeMs");
    key_scanner_status(o);
    cJSON_AddBoolToObject(o,"safePower",cb_safe);cJSON_AddBoolToObject(o,"psramVerified",cb_memory_ok);
    cJSON_AddBoolToObject(o,"storageReady",cb_storage_ready);cJSON_AddBoolToObject(o,"wifiReady",cb_wifi_ready);
    boot_trace("status-nearby");cb_nearby_status(o);boot_trace("status-network");
    cb_cloud_config_status(o);cb_cloud_transport_status(o);cb_live_status(o);cb_bundle_status(o);
    cb_network_usb_status(o);cb_network_retry_status(o);cb_wifi_usb_status(o);cb_display_usb_status(o);cb_display_spark_usb_status(o);cb_clock_status(o);cb_haptic_status(o);
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_display_orientation_usb_status(o);
#endif
    boot_trace("status-books");if(xSemaphoreTake(cb_fs_lock,0)==pdTRUE){cb_books_diagnostics(o);xSemaphoreGive(cb_fs_lock);}boot_trace("status-power");
    const char *shutdown_state;bool key_released;
    cb_power_snapshot(&shutdown_state,&key_released);
    cJSON_AddStringToObject(o,"shutdownState",shutdown_state);
    cJSON_AddBoolToObject(o,"powerKeyReleased",key_released);
#ifdef CB_BOARD_V3_NON_TOUCH
    cJSON_AddBoolToObject(o,"lightsEnabled",strcmp(cb_ambient_mode(),"fault")!=0);
    if(navigation_worker)cJSON_AddNumberToObject(o,"navigationStackFreeBytes",uxTaskGetStackHighWaterMark(navigation_worker));
#else
    cJSON_AddBoolToObject(o,"lightsEnabled",false);
#endif
    bool led_active;int led_level;const char *led_mode;
    cb_recording_indicator_snapshot(&led_active,&led_level,&led_mode);
    cJSON_AddBoolToObject(o,"recordingLedActive",led_active);
    cJSON_AddNumberToObject(o,"recordingLedLevel",led_level);
    cJSON_AddStringToObject(o,"recordingLedMode",led_mode);
    xSemaphoreTake(cb_lock,portMAX_DELAY);cJSON_AddStringToObject(o,"error",cb_last_error);xSemaphoreGive(cb_lock);
    boot_trace("status-output");char *s=cJSON_PrintUnformatted(o);if(s){printf("CB1 %s\n",s);free(s);}cJSON_Delete(o);
}
typedef struct {const char *key;bool held;unsigned generation;bool remote;} navigation_event_t;
static atomic_uint navigation_generation;
static atomic_uint physical_navigation_epoch;
static QueueHandle_t navigation_events;
void cb_imu_cancel_gesture(void){atomic_fetch_add(&record_motion_epoch,1);}
#ifdef CB_BOARD_V3_NON_TOUCH
uint32_t cb_imu_home_input_epoch(void){
    return atomic_load(&key_scanner.raw)||atomic_load(&key_scanner.stable)?0:atomic_load(&record_motion_epoch);
}
#endif
static bool motion_home_locked(void){
    const bool selected=cb_selected==CB_BUILTIN_HOME||
        (cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_HOME);
    return selected&&!cb_notice[0]&&!cb_display_is_standby_locked()&&cb_display_home_shown_locked()&&cb_tools_knock_allowed_locked();
}
static bool motion_available(void){
    return cb_tools_knock_enabled()&&cb_cloud_enabled()&&atomic_load(&key_scan_seen)&&
        !atomic_load(&key_scanner.raw)&&!atomic_load(&key_scanner.stable)&&!cb_rec_pressed&&
        cb_safe&&cb_memory_ok&&cb_storage_ready&&!cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down()&&
        !cb_pm_standby_pending()&&!cb_pm_standby()&&!cb_haptic_motion_blocked()&&
        !cb_phone_setup_pending()&&!cb_phone_setup_active()&&!cb_panel_active()&&!cb_nearby_active()&&
        !cb_management_active()&&!cb_cloud_ui_pending()&&!cb_cloud_events_checkpoint_busy();
}
uint32_t cb_imu_record_window(void){
    const uint32_t epoch=atomic_load(&record_motion_epoch);
    if(cb_record_active||!motion_available())return 0;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool allowed=motion_home_locked()&&epoch==atomic_load(&record_motion_epoch)&&!cb_record_active&&!recorder_control.pending;
    xSemaphoreGive(cb_lock);
    return allowed?epoch:0;
}
void cb_imu_queue_record(uint32_t epoch){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(epoch&&epoch==atomic_load(&record_motion_epoch)&&motion_home_locked()){
        record_motion.epoch=epoch;record_motion.deadline=cb_now()+100;
        atomic_store(&motion_waiting,true);
    }
    xSemaphoreGive(cb_lock);
}
static void navigation_task(void *unused){
    (void)unused;navigation_event_t event;
    for(;;)if(xQueueReceive(navigation_events,&event,portMAX_DELAY)==pdTRUE&&event.generation==atomic_load(&navigation_generation)){
        cb_imu_cancel_gesture();
        if(event.remote)cb_key_remote(event.key,event.held);else cb_key(event.key,event.held);
    }
}
static bool navigation_queue(const char *key,bool held,bool remote){
    cb_imu_cancel_gesture();
    if(!remote)atomic_fetch_add(&physical_navigation_epoch,1);
    navigation_event_t event={key,held,atomic_load(&navigation_generation),remote};
    boot_trace("navigation-queue");
    if(!navigation_events||xQueueSend(navigation_events,&event,0)!=pdTRUE){
        /* The key scanner must still observe REC release if the navigation
           queue is full and another worker holds the status lock. */
        if(xSemaphoreTake(cb_lock,0)==pdTRUE){
            snprintf(cb_last_error,sizeof(cb_last_error),"Navigation queue busy; press again");
            xSemaphoreGive(cb_lock);
        }
        return false;
    }
    return true;
}
bool cb_navigation_send(const char *key,bool held){return navigation_queue(key,held,false);}
bool cb_navigation_remote(const char *key,bool held){return navigation_queue(key,held,true);}
static bool record_begin(uint32_t motion_epoch){
#ifdef CB_KEYBOARD_WRITING
    if(cb_writer_busy())return false;
#endif
    const bool independent=motion_epoch!=0;
    if(independent&&motion_epoch!=cb_imu_record_window())return false;
    if(!independent)cb_nearby_cancel_request();
    cb_context_t panel_context={0};bool from_panel=!independent&&cb_panel_capture_context(&panel_context);
    if(!independent){cb_panel_cancel();cb_pm_activity();}
    const char *refusal=NULL;
    bool admitted=cb_record_admit(&refusal);
    if(independent){
        if(!admitted)return false;
        bool available=motion_available();
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        bool current=available&&motion_epoch==atomic_load(&record_motion_epoch)&&motion_home_locked()&&!recorder_control.pending;
        if(!current)cb_record_active=false;
        xSemaphoreGive(cb_lock);
        if(!current)return false;
        cb_record_discard=false;cb_record_provisional=false;cb_record_latched=true;motion_capture=true;
        set_continuous(true);cb_pm_activity();
    }
#ifndef CB_BOARD_V3_NON_TOUCH
    cb_display_activity();
#endif
    if(!admitted){
#ifdef CB_BOARD_V3_NON_TOUCH
        cb_display_activity();
#endif
        cb_error(refusal);cb_notify(refusal);cb_recording_indicator_error();return false;
    }
    cb_diagnostics_interrupt_light();
    cb_imu_cancel_gesture();
    atomic_fetch_add(&recorder_epoch,1);
    atomic_fetch_add(&navigation_generation,1);
    job_indicator_token=cb_recording_indicator_begin();
#ifdef CB_BOARD_V3_NON_TOUCH
    const bool tools_open=cb_tools_view()!=0;
#endif
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_management_cancel_locked();
    /* A newly admitted capture retires any previous local notice. */
    cb_notice[0]=0;
    /* Freeze the physical reading page before recording UI can hide it. */
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!independent)cb_books_immersive_input_locked();
#endif
    bool reading=!independent&&cb_recorder_freeze_context_locked()&&!from_panel&&!cb_action_dictation_preparing_locked();
    memset(&job,0,sizeof(job));cb_id(job.id);strcpy(cb_record_id,job.id);
    strcpy(job.context.kind,"inspiration");
    bool zhihu=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    zhihu=!independent&&!reading&&!from_panel&&!tools_open&&!cb_action_dictation_preparing_locked()&&
        cb_zhihu_explore_capture_locked(&job.context);
#endif
    job_previous_selection=cb_selected;
    /* A completed Home frame owns this REC gesture even if an older result
       still holds a local append anchor. Pending overlays keep their own context. */
    bool from_home=independent||(cb_display_home_capture_locked()&&!cb_record_ui_oc_locked());
    if(from_home)cb_record_ui_browse_locked();
    bool current_note=!reading&&!zhihu&&!from_home&&cb_record_ui_context_locked(&job.context);
    if(!reading&&!zhihu&&!from_home&&!current_note&&!cb_record_ui_following_locked()&&cb_display_context_valid&&!cb_display_busy&&cb_displayed.page!=CB_AI&&cb_displayed.page!=CB_OC&&!cb_record_ui_ai_thread_locked(cb_displayed.thread_id)&&(cb_displayed.detail>=0||(!strncmp(cb_displayed.id,"r-",2)&&cb_id_valid(cb_displayed.thread_id)))){
        job.context=cb_displayed.context;
        strcpy(job.context.frame_id,cb_displayed.id);strcpy(job.context.revision,cb_display_revision);
    }
    if(from_panel)job.context=panel_context;
    if(!reading&&!zhihu&&!cb_record_latched&&!from_panel&&!from_home)(void)cb_oc_record_context_locked(&job);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!independent&&!reading&&!zhihu&&!from_panel&&!from_home&&!tools_open&&
       !cb_action_dictation_preparing_locked()&&cb_display_kanshan_shown_locked()){
        memset(&job.context,0,sizeof(job.context));
        strcpy(job.context.kind,"inspiration");
        strcpy(job.context.frame_id,CB_KANSHAN_CAPTURE_FRAME);
    }
#endif
    if(!independent)cb_action_dictation_started_locked(&job);
    if(!independent&&from_home&&!reading&&!zhihu&&!from_panel&&!cb_always_on&&cb_settings_upload_allowed())
        cb_cloud_ui_freeze_writing_locked(&job.context);
    job.context.monotonic_ms=cb_now();
    job.context.time_known=cb_time_known&&job.context.monotonic_ms-cb_sync_ms<86400000;
    if(job.context.time_known){
        const uint64_t epoch=cb_unix_ms+job.context.monotonic_ms-cb_sync_ms;
        job.context.time_known=cb_clock_format_utc(epoch,true,job.created_at);
    }
    strcpy(cb_record_state,"starting");
    uint8_t message_hash[32];char message_id[67]="";
    if(!cb_cloud_enabled()&&mbedtls_sha256((const uint8_t *)job.id,strlen(job.id),message_hash,0)==0){
        strcpy(message_id,"r_");for(unsigned i=0;i<32;i++)snprintf(message_id+2+2*i,3,"%02x",message_hash[i]);
    }
    cb_record_ui_begin_locked(&job,message_id);
    if(reading||zhihu)cb_record_ui_keep_reading_locked();
    uint32_t job_organization=job.context.thread_id[0]?cb_displayed.organization_version:0;
    xSemaphoreGive(cb_lock);
    cb_settings_record_owner(job.owner);
    xSemaphoreTake(cb_lock,portMAX_DELAY);cb_capture_routing_begin_locked(&job,job_organization);xSemaphoreGive(cb_lock);
    if(!cb_safe||!cb_memory_ok||!cb_storage_ready){
        cb_error("Recording blocked: safe power, verified 8MB PSRAM and initialized outbox required");
        cb_record_set_state("failed");cb_notify("RECORDING FAILED");cb_recording_indicator_error_for(job_indicator_token);cb_record_active=false;
        if(independent){cb_record_latched=false;motion_capture=false;set_continuous(false);}
        return false;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(independent||(!cb_rec_pressed&&!cb_capture_ask(job.context.frame_id)))cb_display_activity();
    else cb_display_record_activity(job.id);
#endif
    xTaskNotifyGive(recorder);
    return true;
}
void cb_record_begin(void){(void)record_begin(0);}
static atomic_bool audio_boot_done;
static void record_task(void *unused){
    (void)unused;
    if(!cb_audio_check())cb_error("Microphone resource reservation failed");
    atomic_store(&audio_boot_done,true);
    for(;;){
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        bool failed=false;uint32_t indicator_token=job_indicator_token;char saved_recording_id[CB_ID];strcpy(saved_recording_id,job.id);
        bool discarded=false;
        if(cb_recorder_run(&job)){discarded=cb_recorder_discarded();if(!discarded){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(!strncmp(cb_last_error,"Incomplete audio:",17))cb_last_error[0]=0;
            xSemaphoreGive(cb_lock);cb_record_set_state("board_saved");
        }}
        else{failed=true;cb_record_set_state("failed");cb_notify(cb_recorder_failure_notice());}
        if(failed)cb_recording_indicator_error_for(indicator_token);
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        /* Keep the exact current Spark open across every completed segment. */
        if(!motion_capture)cb_action_dictation_finished_locked(failed||discarded);
        if(discarded){cb_record_ui_discard_locked();strcpy(cb_record_state,"idle");cb_record_id[0]=0;cb_notice[0]=0;cb_selected=job_previous_selection;cb_display_requested=cb_selected;cb_books_capture_discarded();}
        set_continuous(false);motion_capture=false;atomic_fetch_add(&recorder_epoch,1);
        cb_record_active=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool back_after_save=cb_record_ui_finish_back_locked(!failed&&!discarded);
        if(back_after_save){cb_notice[0]=0;cb_display_requested=cb_selected;}
#endif
        if(!discarded&&cb_books_return_after_capture_locked()&&!failed)strcpy(cb_notice,"READING SAVED");
        if(!cb_display_valid&&cb_selected>=0)cb_display_requested=cb_selected;
        xSemaphoreGive(cb_lock);
        if(discarded)cb_display_notify();
        if(cb_cloud_enabled()
#ifdef CB_BOARD_V3_NON_TOUCH
           ||back_after_save
#endif
          ){cb_pm_activity();cb_display_record_complete();}
        if(!failed&&!discarded)cb_capture_routing_saved(saved_recording_id);
        bool home_after_save=atomic_exchange(&cb_home_after_record,false);
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Leave a failed or unsaved turn visible so its recovery remains available. */
        home_after_save=home_after_save&&!failed&&!discarded&&!cb_audio_unsaved;
#endif
        if(home_after_save)cb_key("home",false);
    }
}
/* PMIC I2C has bounded but much longer timeouts than GPIO debounce. Keep it
 * outside the REC scanner so a busy/erroring sensor bus cannot lose REC edges. */
#ifdef CB_BOARD_V3_NON_TOUCH
static void power_key_classify(cb_power_gesture_t *gesture,uint8_t observed){
    if(observed&(KEY_PRESS|KEY_SHORT))cb_pm_activity();
    const bool short_press=observed&&cb_power_irq(observed);
    const uint32_t now=(uint32_t)cb_now();
    if(short_press){
        cb_pm_note_physical_input();
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_books_immersive_input_locked();
        const bool cancelled=!cb_power_shutting_down()&&!cb_reconfiguring&&
            cb_power_gesture_accepts_short(gesture,observed,short_press,now)&&cb_recorder_cancel_active_locked();
        xSemaphoreGive(cb_lock);
        if(cancelled){
            /* This press already acted as Back. Do not navigate again when
               the ordinary single/double-click window closes. */
            *gesture=(cb_power_gesture_t){.completed_at=now};
            atomic_fetch_add(&physical_navigation_epoch,1);
            return;
        }
    }
    const cb_power_click_t click=cb_power_gesture_update(gesture,observed,short_press,now);
    bool enqueued=false;
    if(click!=CB_POWER_NO_CLICK&&!cb_power_shutting_down())
        enqueued=cb_navigation_send(click==CB_POWER_HOME?"top-home":"top-back",false);
    if(observed||click!=CB_POWER_NO_CLICK)
        printf("CB_METRIC {\"v\":1,\"kind\":\"power_key\",\"event\":\"sample\",\"uptimeMs\":%lu,\"bits\":%u,\"click\":\"%s\",\"queued\":%s}\n",
            (unsigned long)now,(unsigned)observed,click==CB_POWER_HOME?"double":click==CB_POWER_BACK?"single":"none",
            enqueued?"true":"false");
}
#endif
static void power_keys_task(void *unused){
    (void)unused;boot_trace("power-keys-enter");power_key_worker=xTaskGetCurrentTaskHandle();
    bool traced=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_power_gesture_t gesture={.completed_at=(uint32_t)cb_now()};
    cb_power_key_retry_t retry={0};
    uint8_t uncertain=0;
#endif
    for(;;){
        if(!traced)boot_trace("power-keys-i2c");
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool already_uncertain=uncertain!=0;
        const cb_power_key_sample_t sample=cb_power_key_sample(&uncertain);
        if(sample.sampled){
            if(!traced)boot_trace("power-keys-i2c-ready");
            if(!sample.cleared&&!already_uncertain)
                printf("CB_METRIC {\"v\":1,\"kind\":\"power_key\",\"event\":\"ack_wait\",\"bits\":%u}\n",(unsigned)sample.observed);
            if(sample.prior)power_key_classify(&gesture,sample.prior);
            if(sample.cleared)power_key_classify(&gesture,sample.current);
        }
#else
        uint8_t irq=0;
        if(cb_read(0x34,0x49,&irq,1)){
            if(!traced)boot_trace("power-keys-i2c-ready");
            uint8_t observed=irq&KEY_MASK;
            bool cleared=!observed||cb_write(0x34,0x49,observed);
            if(cleared&&observed&&cb_power_irq(observed))cb_navigation_send("power",false);
        }
#endif
        if(!traced)boot_trace("power-keys-drain");
        if(gpio_get_level(HT_GPIO_PWR_IRQ_N)==0)cb_power_drain_aux_irq();
        if(!traced){boot_trace("power-keys-wait");traced=true;}
        unsigned wait_ms=cb_pm_standby()?2000:100;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(!sample.sampled&&!retry.active)printf("CB_METRIC {\"v\":1,\"kind\":\"power_key\",\"event\":\"read_wait\"}\n");
        const bool irq_asserted=gpio_get_level(HT_GPIO_PWR_IRQ_N)==0;
        if(!sample.sampled&&cb_power_key_can_settle(&gesture,uncertain,irq_asserted))power_key_classify(&gesture,0);
        const uint32_t now=(uint32_t)cb_now();
        wait_ms=cb_power_key_poll_ms(&retry,cb_pm_standby(),!sample.sampled||uncertain||irq_asserted,
            sample.sampled&&sample.cleared,cb_power_gesture_pending(&gesture,now),now);
#endif
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(wait_ms));
    }
}
static void repeat_hint(cb_rec_repeat_t repeat){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool card=cb_record_ui_repeat_locked(repeat);
    xSemaphoreGive(cb_lock);
    if(!card&&repeat==CB_REC_REPEAT_MISSED)cb_notify("REC TRY AGAIN");
}
static void record_policy_event(cb_rec_event_t event,cb_rec_policy_t *policy){
    if(event==CB_REC_START){
#ifdef CB_KEYBOARD_WRITING
        if(cb_writer_busy()){cb_rec_finished(policy);return;}
#endif
        if(cb_cloud_events_checkpoint_busy()&&cb_rec_defer(policy))return;
        if(cb_record_active){
            if(cb_record_stop&&!cb_always_on&&cb_rec_defer(policy))repeat_hint(CB_REC_REPEAT_WAIT);
            else cb_rec_finished(policy);
            return;
        }
        cb_record_discard=false;cb_record_provisional=policy->provisional;
        cb_record_latched=policy->latched||policy->mode==CB_TOGGLE;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(!cb_record_latched)cb_action_capture_prepare(true);
#endif
        set_continuous(cb_record_latched);cb_record_begin();if(!cb_record_active)set_continuous(false);
    }else if(event==CB_REC_COMMIT){
        if(cb_record_discard)return;
        cb_record_latched=policy->latched||policy->mode==CB_TOGGLE;
        if(cb_record_latched){
            set_continuous(true);cb_live_end(true);
            xSemaphoreTake(cb_lock,portMAX_DELAY);cb_record_ui_preview_changed_locked();xSemaphoreGive(cb_lock);
        }
        cb_record_provisional=false;cb_live_committed();
#ifdef CB_BOARD_V3_NON_TOUCH
    }else if(event==CB_REC_USER_LOCK){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_record_ui_lock_feedback_locked(false,true);
        xSemaphoreGive(cb_lock);
#endif
    }else if(event==CB_REC_STOP){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        const bool save=cb_record_active&&!cb_record_discard;
        if(save){cb_record_provisional=false;cb_record_stop=true;cb_record_ui_state_locked("saving");}
        xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(save)cb_display_record_complete();
#endif
    }
    else if(event==CB_REC_DISCARD){cb_record_discard=true;cb_record_stop=true;}
    else if(event==CB_REC_MISSED)repeat_hint(CB_REC_REPEAT_MISSED);
}
/* Only the key scanner applies remote commands, after processing physical edges. */
static void remote_recording_step(cb_rec_policy_t *policy,bool keys_down){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool enabled=recorder_control.enabled;
    bool apply=recorder_control.pending&&recorder_control.epoch==recorder_epoch&&
        cb_now()<recorder_control.deadline&&!cb_power_shutting_down()&&
        (enabled?(!keys_down&&!policy->pressed&&!policy->active&&!cb_record_active&&!strcmp(always_on_state(),"off")):
                 (cb_record_active&&cb_always_on&&!motion_capture&&!cb_record_stop));
    recorder_control.pending=false;
    if(apply)atomic_fetch_add(&recorder_epoch,1);
    xSemaphoreGive(cb_lock);
    if(!apply)return;
    if(enabled){
        policy->active=true;policy->latched=true;policy->provisional=false;policy->waiting_tap=false;
        record_policy_event(CB_REC_START,policy);
    }else{
        cb_rec_finished(policy);
        record_policy_event(CB_REC_STOP,policy);
    }
}
static void motion_recording_step(cb_rec_policy_t *policy,const int pins[6]){
    if(!atomic_load(&motion_waiting))return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const uint32_t epoch=cb_now()<record_motion.deadline?record_motion.epoch:0;
    record_motion.epoch=0;atomic_store(&motion_waiting,false);
    xSemaphoreGive(cb_lock);
    if(!epoch||policy->pressed||policy->active||policy->deferred||!policy->armed||policy->require_release||
       cb_key_scanner_raw(pins)||!gpio_get_level(pins[5])||!record_begin(epoch))return;
    policy->active=true;policy->latched=true;policy->provisional=false;policy->waiting_tap=false;
}
static void keys_task(void *unused){
    (void)unused;
    const int pins[]={HT_GPIO_KEY_LEFT_N,HT_GPIO_KEY_RIGHT_N,HT_GPIO_KEY_ACTION_N,HT_GPIO_KEY_BACK_N,HT_GPIO_KEY_RECORD_N,HT_GPIO_PWR_IRQ_N};
    const char *names[]={"left","right","action","back","record"};
    uint32_t now=(uint32_t)cb_now();cb_key_scanner_init(&key_scanner,cb_key_scanner_raw(pins),now,CB_SIDE_LONG_MS,CB_LONG_MS);key_state_t *keys=key_scanner.keys;
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_action_input_t action_input;
    cb_action_input_init(&action_input,atomic_load(&key_scanner.stable));
    cb_rec_action_t capture_action={0};
    bool lock_hint=false,action_locked=false;
    unsigned action_owned_pages=0;
#else
    cb_tools_chord_init(keys[0].stable_pressed,keys[1].stable_pressed,cb_now());
#endif
    cb_rec_pressed=keys[4].stable_pressed;
    key_worker=xTaskGetCurrentTaskHandle();
    cb_key_scanner_install(&key_scanner,pins,key_interrupt);
    unsigned settling=0;
    cb_action_gesture_t action_gesture={0};
    cb_rec_policy_t policy;cb_rec_init(&policy,keys[4].stable_pressed);
    unsigned deferred_navigation=0;
    for(;;){
        const unsigned input_epoch=atomic_load(&physical_navigation_epoch);
        now=(uint32_t)cb_now();
        xSemaphoreTake(cb_lock,portMAX_DELAY);cb_mode_t mode=(cb_record_ui_oc_locked()||cb_display_oc_shown_locked())?CB_SWITCH:cb_mode;xSemaphoreGive(cb_lock);
        if(!cb_record_active)cb_rec_mode(&policy,mode);
        else if(!policy.active&&cb_record_latched){policy.active=true;policy.latched=true;policy.provisional=false;policy.waiting_tap=false;}
        now=(uint32_t)cb_now();const unsigned raw=cb_key_scanner_raw(pins);
        if(raw!=atomic_load(&key_scanner.raw)||!gpio_get_level(pins[5]))cb_imu_cancel_gesture();
        cb_key_scanner_observe(&key_scanner,raw,now,!cb_pm_standby());
#ifdef CB_BOARD_V3_NON_TOUCH
        const unsigned stable_before=atomic_load(&key_scanner.stable);
#endif
        key_event_t events[5];for(unsigned i=0;i<5;i++)events[i]=cb_key_scanner_update(&key_scanner,i,now);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(atomic_load(&key_scanner.stable)&~stable_before){
            cb_pm_activity();
            cb_pm_note_physical_input();
        }
#endif
        cb_rec_pressed=keys[4].stable_pressed;
        const uint64_t action_now=cb_now();
#ifdef CB_BOARD_V3_NON_TOUCH
        const unsigned stable=atomic_load(&key_scanner.stable);
        const bool physical_action=action_input.source==CB_ACTION_SOURCE_PHYSICAL;
        cb_action_hold_input_t hold={0};
        if(cb_record_active&&(physical_action||action_locked))
            hold=cb_action_hold_keys(physical_action,cb_haptic_sampling(),raw,stable,stable_before);
        action_locked=hold.locked;
        const unsigned owned_pages=action_owned_pages|hold.pages;
        action_owned_pages=owned_pages&(raw|stable);
        const cb_action_input_sample_t action=cb_action_input_sample(&action_input,stable&~owned_pages,action_now);
        const bool action_started=action_gesture.armed&&action.pressed&&!action_gesture.pressed;
        if(action_started||events[3]==KEY_EVENT_SHORT||events[4]==KEY_EVENT_SWITCH_ON){
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            cb_books_immersive_input_locked();
            xSemaphoreGive(cb_lock);
        }
        const bool page_action_down=(raw&3u)==3u;
        const bool record_input=((raw|stable)&(1u<<4))!=0;
        const unsigned suppressed_pages=owned_pages|cb_action_input_page_mask(&action_input,action.suppressed,
            raw,stable,stable_before,record_input&&!cb_record_active);
#else
        const cb_action_input_sample_t action={
            .suppressed=cb_tools_chord(keys[0].stable_pressed,keys[1].stable_pressed,action_now),
            .pressed=keys[2].stable_pressed,
        };
        const bool action_started=events[2]==KEY_EVENT_SWITCH_ON;
        const bool page_action_down=false;
        const unsigned suppressed_pages=action.suppressed;
#endif
        for(unsigned i=0;i<5;i++){
            key_event_t e=events[i];
#ifndef CB_BOARD_V3_NON_TOUCH
            if(!cb_always_on&&!policy.user_locked&&i==4&&e==KEY_EVENT_SWITCH_ON)cb_action_capture_prepare(true);
#endif
            if(i==2){
#ifdef CB_BOARD_V3_NON_TOUCH
                const bool owns_action=policy.mode==CB_PTT&&policy.active&&cb_record_active&&!cb_record_stop&&!cb_always_on;
                const bool sampling=owns_action&&cb_haptic_sampling();
                const bool rec_held=cb_rec_pressed&&(raw&(1u<<4));
                const cb_rec_action_result_t input=cb_rec_action_step(&policy,&capture_action,action.pressed,
                    owns_action,sampling,rec_held,action_now);
                if(input.consumed){
                    action_gesture=(cb_action_gesture_t){.pressed=action.pressed};
                    record_policy_event(input.event,&policy);
                    continue;
                }
                const bool blocked=hold.locked||cb_power_shutting_down()||
                   ((record_input||cb_record_active)&&!cb_action_dictation_recording());
#ifdef CB_KEYBOARD_WRITING
                const bool writing=cb_writer_busy();
                if(!writing&&!blocked&&!cb_always_on&&action_started)cb_action_capture_prepare(false);
#else
                if(!blocked&&!cb_always_on&&action_started)cb_action_capture_prepare(false);
#endif
                cb_action_event_t a=cb_action_input_step(&action_input,&action_gesture,action.pressed,raw,blocked,action_now);
#ifdef CB_KEYBOARD_WRITING
                if(writing){
                    if(a==CB_ACTION_SINGLE)cb_navigation_send("action",false);
                    else if(a==CB_ACTION_START)cb_navigation_send("action",true);
                    continue;
                }
#endif
#else
                if(!cb_always_on&&action_started)cb_action_capture_prepare(false);
                cb_action_event_t a=cb_action_step(&action_gesture,action.pressed,action_now);
#endif
                if(cb_action_dictation_action(a)){}
                else if(a==CB_ACTION_SINGLE){
                    const char *key="action";
#ifdef CB_BOARD_V3_NON_TOUCH
                    if(action_input.tap_source==CB_ACTION_SOURCE_PAGE_KEYS)key="action-chord";
#endif
                    cb_navigation_send(key,false);
                }
                else if(a==CB_ACTION_DOUBLE)cb_action_dictation_double();
                else if(a==CB_ACTION_START){
                    unsigned view=cb_tools_view();
                    if(view==CB_DICTATION_READY||view==CB_DICTATION_PAUSED)cb_dictation_tool_record();
                    else if(view==4)cb_action_dictation_start();
                    else if(view!=CB_DICTATION_CONFIRM)cb_action_ai_start();
                }
                else if(a==CB_ACTION_STOP)cb_action_dictation_release();
            }else if(i==4&&(e==KEY_EVENT_SWITCH_ON||e==KEY_EVENT_SWITCH_OFF)){
                cb_rec_pressed=e==KEY_EVENT_SWITCH_ON;
                if(cb_action_dictation_recording())cb_rec_init(&policy,cb_rec_pressed);
                else{
                    cb_rec_event_t r=cb_rec_edge(&policy,e==KEY_EVENT_SWITCH_ON,cb_now());
                    record_policy_event(r,&policy);
                    if(r==CB_REC_START&&policy.deferred)deferred_navigation=input_epoch;
                }
            }else if(i<2)cb_key_scanner_side(&key_scanner,i,e,!!(suppressed_pages&(1u<<i)),cb_navigation_send);
            else if(e==KEY_EVENT_SHORT||e==KEY_EVENT_LONG)cb_navigation_send(names[i],e==KEY_EVENT_LONG);
        }
        if(policy.deferred){
            const unsigned raw=atomic_load(&key_scanner.raw);
            const bool cancel=(raw&15u)||deferred_navigation!=atomic_load(&physical_navigation_epoch)||
                mode!=policy.mode||cb_home_after_record||cb_power_shutting_down()||
                (cb_reconfiguring&&!cb_cloud_events_checkpoint_busy());
            const bool unsafe=!cb_safe||cb_audio_unsaved;
            const bool ready=!cb_record_active&&!cb_reconfiguring&&(raw&(1u<<4));
            const cb_rec_event_t next=cb_rec_resume(&policy,ready,cancel||unsafe,cb_now());
            if(!policy.deferred)repeat_hint(CB_REC_REPEAT_NONE);
            record_policy_event(next,&policy);
        }
        cb_action_dictation_tick();
        cb_rec_event_t tick=policy.hold_candidate&&!(raw&(1u<<4))?CB_REC_NONE:cb_rec_tick(&policy,cb_now());
        record_policy_event(tick,&policy);
        if(policy.active&&!cb_record_active)cb_rec_finished(&policy);
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool ready=cb_record_active&&!cb_record_stop&&!cb_always_on&&cb_rec_pressed&&
            cb_haptic_sampling()&&cb_rec_action_can_lock(&policy,cb_now());
        if(ready!=lock_hint){
            lock_hint=ready;
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            cb_record_ui_lock_feedback_locked(ready,policy.user_locked&&!cb_record_stop);
            xSemaphoreGive(cb_lock);
        }
#endif
        remote_recording_step(&policy,keys[4].stable_pressed||action.pressed||!gpio_get_level(pins[4])||!gpio_get_level(pins[2])||page_action_down);
        motion_recording_step(&policy,pins);
        // Level wake tracks the next edge, including OFF on a retained switch.
        cb_key_scanner_arm(&key_scanner,pins);
        key_scan_tick=(uint32_t)cb_now();key_scan_seen=true;
        bool input_settling=settling!=0;
#ifdef CB_BOARD_V3_NON_TOUCH
        input_settling=input_settling||action_gesture.pending;
#endif
        if(ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(cb_key_scanner_wait(&key_scanner,cb_pm_standby(),input_settling,cb_record_active,policy.pressed)))){
            settling=6;
#ifndef CB_BOARD_V3_NON_TOUCH
            cb_pm_activity();
#endif
        }else if(settling)settling--;
    }
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void keys_after_startup(void *context){
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    keys_task(context);
}
static void books_after_startup_frame(void *context){
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    cb_books_local_task(context);
}
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_USB_OUTBOX_DISCARD)
static bool discard_usb_recording(const char *id){
    if(!cb_id_valid(id)||!cb_storage_ready||cb_power_shutting_down())return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool idle=!cb_record_active&&!cb_audio_unsaved&&!cb_reconfiguring;
    if(idle)cb_reconfiguring=true;
    xSemaphoreGive(cb_lock);
    if(!idle)return false;

    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    bool retired=false;
    if(cb_pending==1){
        for(int slot=0;slot<CB_STORAGE_SLOTS;slot++){
            cb_record_t record;
            if(cb_storage_peek_slot_locked(slot,&record)&&!strcmp(record.id,id)){
                retired=cb_storage_retire_locked(slot,&record);
                break;
            }
        }
    }
    xSemaphoreGive(cb_fs_lock);
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(retired&&!strcmp(cb_record_id,id)){
        cb_record_id[0]=0;
        strcpy(cb_record_state,"idle");
        cb_record_ui_discard_locked();
    }
    cb_reconfiguring=false;
    xSemaphoreGive(cb_lock);
    return retired;
}
#endif

static void command(const char *line){
    if(!strcmp(line,"status")||!strcmp(line,"CB1 status"))usb_status();
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_USB_OUTBOX_DISCARD)
    else if(!strncmp(line,"outbox discard ",15)){
        const bool removed=discard_usb_recording(line+15);
        puts(removed?"CB1 {\"type\":\"outbox-discard\",\"removed\":true}":
                     "CB1 {\"type\":\"outbox-discard\",\"removed\":false}");
        fflush(stdout);
    }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
    else if(!strncmp(line,"clock ",6)){puts(cb_clock_usb(line+6));fflush(stdout);}
    else if(!strncmp(line,"tf-book ",8))cb_usb_tf_books_command(line+8);
#endif
    else if(!strcmp(line,"ota start")||!strncmp(line,"ota start ",10)||!strcmp(line,"ota cancel")){
        const char *failure=!strcmp(line,"ota cancel")?cb_ota_cancel():cb_ota_start(line[9]?line+10:NULL);
        printf("CB1 {\"type\":\"ota\",\"accepted\":%s,\"reason\":\"%s\"}\n",failure?"false":"true",failure?failure:"");
    }
    else if(!strncmp(line,"update-screen ",14)){cJSON *reply=cb_display_update_command(line+14);char *text=reply?cJSON_PrintUnformatted(reply):NULL;if(text){printf("CB1 %s\n",text);free(text);}cJSON_Delete(reply);}
    else if(!strcmp(line,"wifi-scan")){cJSON *reply=cb_wifi_scan();char *text=reply?cJSON_PrintUnformatted(reply):NULL;if(text){printf("CB1 %s\n",text);free(text);}cJSON_Delete(reply);}
    else if(!strcmp(line,"wifi-profiles")){cJSON *reply=cb_wifi_profiles_read();char *text=reply?cJSON_PrintUnformatted(reply):NULL;if(text){printf("CB1 %s\n",text);free(text);}cJSON_Delete(reply);}
    else if(!strncmp(line,"cloud-relocate ",15)||!strncmp(line,"cloud ",6)||!strcmp(line,"cloud-clear")){
        const char *error=!strncmp(line,"cloud-relocate ",15)?cb_cloud_relocate(line+15):cb_cloud_reconfigure(line+(!strcmp(line,"cloud-clear")?0:6),!strcmp(line,"cloud-clear"));
        if(!error){puts("Cloud configuration saved");fflush(stdout);vTaskDelay(pdMS_TO_TICKS(200));esp_restart();}
        else printf("Cloud invalid: %s\n",error);
    }else if(!strncmp(line,"net ",4)||!strncmp(line,"wifi ",5)||!strncmp(line,"bind ",5)||!strncmp(line,"handover ",9)||!strncmp(line,"wifi-profiles ",14)){
        const char *kind=!strncmp(line,"wifi-profiles ",14)?"wifi-profiles":!strncmp(line,"net ",4)?"net":!strncmp(line,"wifi ",5)?"wifi":!strncmp(line,"handover ",9)?"handover":"bind";
        const char *error=cb_reconfigure(kind,line+strlen(kind)+1);
        if(!error){puts("LAN configuration saved");fflush(stdout);vTaskDelay(pdMS_TO_TICKS(200));esp_restart();}
        else printf("LAN invalid: %s\n",error);
    }else if(!strcmp(line,"storage init-internal blank-confirmed")){
        if(cb_power_shutting_down()||cb_record_active||cb_storage_ready){cb_error("Storage initialization refused while active or already mounted");usb_status();return;}
        xSemaphoreTake(cb_fs_lock,portMAX_DELAY);bool ok=cb_storage_mount(true);if(ok){cb_bundle_load();cb_media_init_locked();}xSemaphoreGive(cb_fs_lock);
        if(ok&&ambient_boot_ready&&cb_safe)cb_ambient_boot();
        usb_status();
    }else if(!strcmp(line,"stop")){cb_record_stop=true;usb_status();}
    else puts("CB1 {\"type\":\"error\",\"error\":\"Supported: status, net/wifi/bind {JSON}, storage init-internal blank-confirmed, stop\"}");
}
static void *json_allocate(size_t bytes){return heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);}
void app_main(void){
    /* JSON is task-only; IDF small allocations must remain internal for ISRs. */
    if(esp_psram_is_initialized()){cJSON_Hooks hooks={.malloc_fn=json_allocate,.free_fn=free};cJSON_InitHooks(&hooks);}
    cb_lock=xSemaphoreCreateMutex();cb_fs_lock=xSemaphoreCreateMutex();cb_hw_lock=xSemaphoreCreateMutex();
#ifndef CB_BOARD_V3_NON_TOUCH
    if(!cb_lock||!cb_fs_lock||!cb_hw_lock)return;
    cb_ota_boot_begin();
#endif
    cb_id(cb_boot_id);uint8_t mac[6];esp_read_mac(mac,ESP_MAC_WIFI_STA);
    snprintf(cb_hardware_id,sizeof(cb_hardware_id),"%02x%02x%02x%02x%02x%02x",mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    usb_serial_jtag_driver_config_t usb={.tx_buffer_size=4096,.rx_buffer_size=2048};
    usb_serial_jtag_driver_install(&usb);
#ifdef CB_BOARD_V3_NON_TOUCH
    const bool locks_ready=cb_lock&&cb_fs_lock&&cb_hw_lock;
    cb_ota_boot_begin(locks_ready);
    if(!locks_ready)return;
#ifdef ESP_PLATFORM
    /* Bundle metadata is accessed by tasks; pixel and DMA buffers are separate.
       Publish storage before loading the cache or starting any worker. */
    const uint32_t caps=(esp_psram_is_initialized()?MALLOC_CAP_SPIRAM:MALLOC_CAP_INTERNAL)|MALLOC_CAP_8BIT;
    cb_bundle_storage=heap_caps_calloc(1,sizeof(cb_bundle),caps);
    if(!cb_bundle_storage){
        puts("Bundle memory allocation failed");
        cb_ota_boot_finish(CB_OTA_BOOT_MEMORY);
        return;
    }
#endif
    /* Reserve the normal internal stack before radio and optional workers.
       Let the scanner enter only at its existing dependency boundary. */
    TaskHandle_t keys_startup=NULL;
    const bool keys_ready=xTaskCreate(keys_after_startup,"cb_keys",4096,NULL,7,&keys_startup)==pdPASS;
#endif
    cb_phone_setup_boot_diagnostics_init();
    boot_trace("board");cb_board_init();boot_trace("board-ready");
    cb_ambient_start();
    if(!cb_recording_indicator_start()){cb_error("Recording indicator task unavailable; remove power");cb_safe=false;}
    bool nvs_ready=nvs_flash_init()==ESP_OK;
    if(!nvs_ready)cb_error("NVS initialization failed; no automatic erase");
    else cb_tools_init();
    nvs_handle_t settings;
    if(nvs_open("cb_settings",NVS_READONLY,&settings)==ESP_OK){uint8_t mode=0;if(nvs_get_u8(settings,"mode",&mode)==ESP_OK&&mode<=CB_SWITCH)cb_mode=(cb_mode_t)mode;nvs_close(settings);}
    /* Publish all PM locks before clock/haptic workers can acquire/release them.
       Keep initialization awake until command handling is available. */
    if(!cb_pm_start())cb_error("Automatic light sleep unavailable; device stays awake");
    cb_pm_work_begin();
    if(!cb_clock_start())cb_error("RTC worker unavailable");
    if(!cb_haptic_start())cb_error("Haptic worker unavailable");
    boot_trace("storage");cb_storage_mount(false);cb_bundle_load();boot_trace("storage-ready");
    boot_trace("tf");cb_spi_card_mount();boot_trace("tf-ready");
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);boot_trace("media");cb_media_init_locked();boot_trace("card-audio");cb_card_audio_mount_locked();boot_trace("books");cb_books_init_locked();boot_trace("routing");cb_capture_routing_init_locked();boot_trace("media-ready");xSemaphoreGive(cb_fs_lock);
    /* Allocate the PDM ISR on the capture core, away from Wi-Fi core 0.
       Fixed affinity also prevents a migrated reader waiting on the radio core. */
#ifdef ESP_PLATFORM
    if(xTaskCreatePinnedToCore(record_task,"cb_record",8192,NULL,8,&recorder,1)!=pdPASS)
#else
    if(xTaskCreate(record_task,"cb_record",8192,NULL,8,&recorder)!=pdPASS)
#endif
{cb_error("Recorder task allocation failed");cb_safe=false;}
    boot_trace("record-task-ready");
    if(recorder){
        uint64_t until=cb_now()+3000;
        while(!atomic_load(&audio_boot_done)&&cb_now()<until)vTaskDelay(pdMS_TO_TICKS(1));
        if(!atomic_load(&audio_boot_done)){cb_safe=false;cb_error("Microphone startup timed out");}
    }
    /* Load the immutable receiver owner before REC/key tasks can admit a job.
       Network initialization uses only the already created locks/NVS/board. */
    boot_trace("network");bool network_ready=cb_network_init();boot_trace("network-ready");
    cb_settings_init();
    cb_cloud_ui_init();if(!cb_live_start())cb_error("Cloud preview unavailable; recording remains local");
    boot_trace("nearby");(void)cb_nearby_init(cb_books_nearby_changed,network_ready);boot_trace("nearby-ready");
    boot_trace("tasks");if(!cb_recorder_start()){cb_error("Audio writer allocation failed");cb_safe=false;}
    boot_trace("recorder-ready");
    if(!cb_power_start()){cb_error("Power control task allocation failed");cb_safe=false;}
    boot_trace("power-ready");
    navigation_events=xQueueCreate(16,sizeof(navigation_event_t));
#ifdef CB_BOARD_V3_NON_TOUCH
    TaskHandle_t *navigation_handle=&navigation_worker;
#else
    TaskHandle_t *navigation_handle=NULL;
#endif
    if(!navigation_events||xTaskCreate(navigation_task,"cb_navigation",CB_NAVIGATION_STACK_BYTES,NULL,5,navigation_handle)!=pdPASS){boot_trace("navigation-allocation-failed");cb_error("Navigation worker allocation failed");cb_safe=false;}
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!cb_diagnostics_start())cb_error("Hardware diagnostics worker unavailable");
#endif
    if(!cb_panel_start())cb_error("Device settings UI unavailable");
    boot_trace("navigation-ready");
    if(xTaskCreate(power_keys_task,"cb_power_keys",3072,NULL,5,NULL)!=pdPASS){boot_trace("power-keys-allocation-failed");cb_error("Power key worker allocation failed");cb_safe=false;}
    boot_trace("power-keys-ready");
    void *cold_boot=NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(esp_reset_reason()==ESP_RST_POWERON)cold_boot=(void *)(uintptr_t)1;
#endif
    bool display_ready=xTaskCreate(cb_display_task,"cb_display",CB_DISPLAY_STACK_BYTES,cold_boot,4,NULL)==pdPASS;
    if(!display_ready)cb_error("Display task allocation failed");
    boot_trace("display-ready");
    if(network_ready&&xTaskCreate(cb_network_task,"cb_network",12288,NULL,3,NULL)!=pdPASS)cb_error("Network task allocation failed");
    boot_trace("network-task-ready");
#ifdef CB_BOARD_V3_NON_TOUCH
    TaskHandle_t book_worker=NULL;
    const bool book_ready=xTaskCreate(books_after_startup_frame,"cb_book_position",16384,NULL,2,&book_worker)==pdPASS;
    if(!book_ready)cb_error("Bookshelf worker allocation failed");
#else
    (void)xTaskCreate(cb_books_local_task,"cb_book_position",8192,NULL,2,NULL);
#endif
    boot_trace("book-task-ready");
    (void)xTaskCreate(cb_imu_task,"cb_imu",4096,NULL,2,NULL);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(keys_ready)xTaskNotifyGive(keys_startup);
#else
    const bool keys_ready=xTaskCreate(keys_task,"cb_keys",4096,NULL,7,NULL)==pdPASS;
#endif
    if(!keys_ready)cb_error("Keys task allocation failed");
    boot_trace("keys-ready");
#ifdef CB_BOARD_V3_NON_TOUCH
    const cb_ota_boot_failure_t essential_failure=
        !cb_safe?CB_OTA_BOOT_SAFETY:
        !cb_memory_ok?CB_OTA_BOOT_MEMORY:
        !nvs_ready?CB_OTA_BOOT_NVS:
        !display_ready?CB_OTA_BOOT_DISPLAY_WORKER:
        !keys_ready?CB_OTA_BOOT_KEY_WORKER:CB_OTA_BOOT_OK;
    ambient_boot_ready=essential_failure==CB_OTA_BOOT_OK;
    const cb_ota_boot_failure_t startup_failure=
        !ambient_boot_ready?essential_failure:
        !cb_storage_ready?CB_OTA_BOOT_STORAGE:
        !book_ready?CB_OTA_BOOT_BOOK_WORKER:CB_OTA_BOOT_OK;
    bool startup_pending=true;
    const uint64_t startup_display_deadline=cb_now()+70000;
#else
    ambient_boot_ready=cb_safe&&cb_memory_ok&&nvs_ready&&display_ready&&keys_ready;
    const bool healthy=ambient_boot_ready&&cb_storage_ready;
    cb_ota_boot_finish(healthy);
    if(healthy)cb_ambient_boot();
#endif
    boot_trace("status");usb_status();boot_trace("commands");cb_pm_work_end();
    static cb_usb_line_t line;
    for(;;){
#ifdef CB_BOARD_V3_NON_TOUCH
        if(startup_pending){
            const bool frame_confirmed=cb_display_first_refresh_confirmed();
            const bool keys_scanned=atomic_load(&key_scan_seen);
            if(startup_failure!=CB_OTA_BOOT_OK||(frame_confirmed&&keys_scanned)||cb_now()>=startup_display_deadline){
                startup_pending=false;
                cb_ota_boot_failure_t failure=startup_failure;
                if(failure==CB_OTA_BOOT_OK&&!keys_scanned)failure=CB_OTA_BOOT_KEY_WORKER;
                if(failure==CB_OTA_BOOT_OK&&!frame_confirmed)failure=CB_OTA_BOOT_DISPLAY_TIMEOUT;
                if(cb_ota_boot_finish(failure)){
                    cb_ambient_boot();
                    xTaskNotifyGive(book_worker);
                }
            }
        }
#endif
        uint8_t bytes[128];int n=usb_serial_jtag_read_bytes(bytes,sizeof(bytes),pdMS_TO_TICKS(cb_pm_standby()?2000:100));
        for(int i=0;i<n;i++){
            int result=cb_usb_line_byte(&line,bytes[i]);
            if(result==CB_USB_LINE_READY)command(line.text);
            else if(result==CB_USB_LINE_REJECTED)puts("CB1 {\"type\":\"error\",\"error\":\"command_too_long\"}");
            if(result!=CB_USB_LINE_NONE)cb_usb_line_reset(&line);
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        cb_usb_tf_books_tick();
#endif
    }
}
