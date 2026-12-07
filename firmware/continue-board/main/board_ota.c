#include "board_ota.h"
#include "board_ota_wire.h"
#include "status_bar.h"
#include "books.h"
#include "connection_feedback.h"
#include "power_control.h"
#include "power_idle.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_app_format.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include <ota_ui.generated.h>
#include <stdio.h>
/* Newlib's integer-only scanner avoids linking the floating-point scanner. */
#ifdef ESP_PLATFORM
#define scan_address siscanf
#else
#define scan_address sscanf
#endif
#include <stdlib.h>
#include <string.h>

#define FEED CB_BOARD_OTA_FEED_PREFIX HT_BOARD_ID CB_BOARD_OTA_FEED_SUFFIX
enum { CHUNK=4096, SLOT_BYTES=CB_BOARD_OTA_SLOT_BYTES };
_Static_assert(CB_BOARD_OTA_IMAGE_MARKER_OFFSET==
    sizeof(esp_image_header_t)+sizeof(esp_image_segment_header_t)+sizeof(esp_app_desc_t),"ESP OTA identity offset changed");
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
const __attribute__((section(".rodata_custom_desc"))) struct {
    char marker[sizeof(CB_BOARD_OTA_IMAGE_MARKER)-1];
    char model[CB_BOARD_OTA_MODEL_BYTES];
} cb_ota_image_tag={CB_BOARD_OTA_IMAGE_MARKER,HT_BOARD_ID};
#endif
static const char *const stages[]={
    "idle","checking","transferring","verifying","restarting","trial_boot","complete",
    "rolled_back","offline","failed","current","power_required","usb_setup_required","no_release"
};
extern const unsigned char ota_public_pem_start[] asm("_binary_ota_public_pem_start");
extern const unsigned char ota_public_pem_end[] asm("_binary_ota_public_pem_end");
static unsigned stage,total;
static atomic_uint received;
static atomic_bool cancelled;
static uint64_t hide_at;
static unsigned revision,shown,progress_percent;
static bool active,modal;
#ifdef CB_BOARD_V3_NON_TOUCH
#define trial_running cb_ota_trial_active
#else
static atomic_bool trial;
static TaskHandle_t trial_guard;
static bool trial_running(void){return trial;}
#endif
static const char *reason="";
static char source[256]=FEED;

static bool capable(void){
#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    return false;
#else
    const esp_partition_t *data=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_OTA,NULL);
    const esp_partition_t *a=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_0,NULL);
    const esp_partition_t *b=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_1,NULL);
    return data&&data->address==0xa10000&&data->size==0x2000&&
        a&&a->address==0x10000&&a->size==SLOT_BYTES&&b&&b->address==0xa20000&&b->size==SLOT_BYTES;
#endif
}
static void changed_locked(void){
    revision++;
    cb_display_requested=(cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING)?cb_selected:CB_BUILTIN_HOME;
}
static unsigned set_locked(unsigned value,const char *why){
    stage=value;reason=why;modal=true;progress_percent=0;
    hide_at=value==CB_OTA_DONE||value==CB_OTA_ROLLBACK?cb_now()+20000:0;
    changed_locked();
    return revision;
}
static void phase(unsigned value,const char *why){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    set_locked(value,why);
    xSemaphoreGive(cb_lock);
    cb_display_notify();
}
static unsigned progress_frame(unsigned percent){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    progress_percent=percent;
    changed_locked();
    unsigned wanted=revision;
    xSemaphoreGive(cb_lock);
    cb_display_notify();
    return wanted;
}
static bool interrupted(void){return cancelled||cb_power_shutting_down();}
static void wait_for_phase_frame(unsigned first,unsigned last,uint64_t limit,bool restarting){
    const uint64_t started=cb_now();
    cb_display_notify();
    while(restarting||!interrupted()){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        const unsigned painted=shown;
        xSemaphoreGive(cb_lock);
        /* Once activated, retain the existing bound for a waveform still
           running as we prepare to reboot. */
        uint64_t budget=restarting&&cb_display_busy?CB_OTA_ACTIVE_REFRESH_MS:limit;
        if(!cb_ota_phase_waiting(first,last,painted,cb_now()-started,budget))return;
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}
static bool remember_trial(uint8_t slot){
    nvs_handle_t handle;
    if(nvs_open("cb_ota",NVS_READWRITE,&handle)!=ESP_OK)return false;
    bool ok=nvs_set_u8(handle,"trial_slot",slot)==ESP_OK&&nvs_commit(handle)==ESP_OK;
    nvs_close(handle);return ok;
}
static void boot_receipt(void){
    nvs_handle_t handle;uint8_t slot;
    if(nvs_open("cb_ota",NVS_READWRITE,&handle)!=ESP_OK)return;
    if(nvs_get_u8(handle,"trial_slot",&slot)==ESP_OK){
        const esp_partition_t *candidate=esp_partition_find_first(ESP_PARTITION_TYPE_APP,slot,NULL);
        esp_ota_img_states_t state;
        bool rolled_back=candidate&&esp_ota_get_state_partition(candidate,&state)==ESP_OK&&
            (state==ESP_OTA_IMG_INVALID||state==ESP_OTA_IMG_ABORTED);
        if(nvs_erase_key(handle,"trial_slot")==ESP_OK&&nvs_commit(handle)==ESP_OK&&rolled_back)
            phase(CB_OTA_ROLLBACK,"trial_failed");
    }
    nvs_close(handle);
}
static bool confirmed(const esp_partition_t *slot){
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(slot,&state)==ESP_OK&&state==ESP_OTA_IMG_VALID;
}
/* Store a baseline before creating a trial, including on boards with blank otadata. */
static bool ensure_baseline(void){
    const esp_partition_t *slot=esp_ota_get_running_partition();
    return confirmed(slot)||(esp_ota_set_boot_partition(slot)==ESP_OK&&
        esp_ota_mark_app_valid_cancel_rollback()==ESP_OK&&confirmed(slot));
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_ota_boot_begin(bool locks_ready){
    if(!capable())return;
    esp_ota_img_states_t state;
    if(esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)!=ESP_OK||
       state!=ESP_OTA_IMG_PENDING_VERIFY)return;
    cb_ota_trial_start();
    if(!locks_ready){
        cb_ota_trial_finish(CB_OTA_BOOT_MEMORY);
        return;
    }
    phase(CB_OTA_TRIAL,"");
}
bool cb_ota_boot_finish(cb_ota_boot_failure_t failure){
    if(!capable())return failure==CB_OTA_BOOT_OK;
    if(!cb_ota_trial_active()){
        boot_receipt();
        return failure==CB_OTA_BOOT_OK;
    }
    if(!cb_ota_trial_finish(failure))return false;
    boot_receipt();
    phase(CB_OTA_DONE,"");
    return true;
}
#else
static void abort_trial(void *unused){
    (void)unused;
    vTaskDelay(pdMS_TO_TICKS(120000));
    if(trial){esp_ota_mark_app_invalid_rollback_and_reboot();esp_restart();}
    vTaskDelete(NULL);
}
void cb_ota_boot_begin(void){
    if(!capable())return;
    esp_ota_img_states_t state;
    if(esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)==ESP_OK&&state==ESP_OTA_IMG_PENDING_VERIFY){
        trial=true;phase(CB_OTA_TRIAL,"");
        if(xTaskCreate(abort_trial,"ota_trial",3072,NULL,6,&trial_guard)!=pdPASS){esp_ota_mark_app_invalid_rollback_and_reboot();esp_restart();}
    }
}
void cb_ota_boot_finish(bool healthy){
    if(!capable())return;
    if(trial){
        if(!healthy||esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK){
            esp_ota_mark_app_invalid_rollback_and_reboot();esp_restart();
        }
        trial=false;
        if(trial_guard)vTaskDelete(trial_guard);
        boot_receipt();phase(CB_OTA_DONE,"");
    }else boot_receipt();
}
#endif
static bool parsed_version(const char *text,unsigned version[3]){
    for(unsigned i=0;i<3;i++){
        const char *start=text;
        unsigned n=0;
        while(*text>='0'&&*text<='9'&&text-start<4)n=n*10+(unsigned)(*text++-'0');
        if(start==text||(text-start>1&&*start=='0')||*text!=(i==2?0:'.'))return false;
        version[i]=n;
        if(i<2)text++;
    }
    return true;
}
static int newer(const char *text){
    unsigned candidate[3],running[3];
    if(!parsed_version(text,candidate)||!parsed_version(CB_VERSION,running))return -1;
    for(unsigned i=0;i<3;i++)if(candidate[i]!=running[i])return candidate[i]>running[i]?1:0;
    return 0;
}
static bool signature_ok(const uint8_t header[CB_OTA_HEADER_BYTES]){
    uint8_t digest[32];mbedtls_pk_context key;mbedtls_mpi r,s;
    mbedtls_pk_init(&key);mbedtls_mpi_init(&r);mbedtls_mpi_init(&s);
    bool ok=mbedtls_sha256(header,CB_OTA_SIGNED_BYTES,digest,0)==0&&
        mbedtls_pk_parse_public_key(&key,ota_public_pem_start,(size_t)(ota_public_pem_end-ota_public_pem_start))==0&&
        mbedtls_pk_can_do(&key,MBEDTLS_PK_ECKEY)&&mbedtls_mpi_read_binary(&r,header+CB_OTA_SIGNED_BYTES,CB_BOARD_OTA_SIGNATURE_BYTES/2)==0&&
        mbedtls_mpi_read_binary(&s,header+CB_OTA_SIGNED_BYTES+CB_BOARD_OTA_SIGNATURE_BYTES/2,CB_BOARD_OTA_SIGNATURE_BYTES/2)==0;
    if(ok){
        mbedtls_ecp_keypair *ec=mbedtls_pk_ec(key);
        ok=mbedtls_ecdsa_verify(&ec->MBEDTLS_PRIVATE(grp),digest,sizeof(digest),&ec->MBEDTLS_PRIVATE(Q),&r,&s)==0;
    }
    mbedtls_mpi_free(&s);mbedtls_mpi_free(&r);mbedtls_pk_free(&key);return ok;
}
static esp_err_t response_header(esp_http_client_event_t *event){
    if(event->event_id==HTTP_EVENT_ON_HEADER&&event->header_key&&event->header_value)
        cb_ota_framing_header(event->user_data,event->header_key,event->header_value);
    return ESP_OK;
}
static bool read_exact(esp_http_client_handle_t client,uint8_t *out,unsigned count,uint64_t deadline){
    while(count&&!interrupted()&&cb_wifi_ready&&cb_now()<deadline){
        int got=esp_http_client_read(client,(char *)out,(int)count);
        if(got<=0)return false;
        count-=(unsigned)got;out+=got;
    }
    return count==0;
}
static bool stream_finished(esp_http_client_handle_t client,const cb_ota_framing_t *framing,uint64_t deadline){
    if(framing->chunked){
        /* The final data byte can arrive before the zero chunk. Do not
           activate without consuming the terminator and rejecting extra data. */
        char extra;
        if(interrupted()||!cb_wifi_ready||cb_now()>=deadline||esp_http_client_read(client,&extra,1)!=0||
           cb_now()>=deadline)return false;
    }
    return !framing->invalid&&!(framing->chunked&&framing->has_length)&&
        esp_http_client_is_complete_data_received(client);
}
static bool matches_image(const esp_partition_t *slot,const char *version,const uint8_t expected[32],unsigned size,uint8_t *buffer){
    esp_app_desc_t desc;
    if(esp_ota_get_partition_description(slot,&desc)!=ESP_OK||
        strncmp(desc.version,version,sizeof(desc.version))||
        strncmp(desc.project_name,esp_app_get_description()->project_name,sizeof(desc.project_name)))return false;
    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    bool ok=mbedtls_sha256_starts(&hash,0)==0;
    unsigned last_step=0;
    for(unsigned offset=0;ok&&offset<size;){
        unsigned count=size-offset>CHUNK?CHUNK:size-offset;
        ok=!interrupted()&&esp_partition_read(slot,offset,buffer,count)==ESP_OK&&mbedtls_sha256_update(&hash,buffer,count)==0;
        offset+=count;
        unsigned percent=(offset*100u)/size;
        unsigned step=percent/25;
        /* The final frame comes after the expected digest matches. */
        if(ok&&offset<size&&step!=last_step){last_step=step;progress_frame(percent);}
        vTaskDelay(1);
    }
    uint8_t digest[32];ok=ok&&mbedtls_sha256_finish(&hash,digest)==0&&!memcmp(digest,expected,32);
    mbedtls_sha256_free(&hash);return ok;
}
static void install(void *context){
    const unsigned check_revision=(unsigned)(uintptr_t)context;
    esp_ota_handle_t write=0;bool opened=false,activate=false,storage_owned=false;
    unsigned restart_revision=0;
    unsigned result=CB_OTA_FAILED;const char *why="unavailable";
    uint8_t *buffer=heap_caps_malloc(CHUNK,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    cb_ota_framing_t framing={0};
    esp_http_client_config_t config={.url=source,.timeout_ms=8000,.buffer_size=CHUNK,.disable_auto_redirect=true,
        .crt_bundle_attach=esp_crt_bundle_attach,.event_handler=response_header,.user_data=&framing};
    /* HTTP is restricted to explicit USB-selected LAN test URLs and still requires the pinned signature. */
    esp_http_client_handle_t client=buffer?esp_http_client_init(&config):NULL;
    if(!client)goto done;
    const esp_partition_t *slot=esp_ota_get_next_update_partition(NULL);
    if(!slot||slot==esp_ota_get_running_partition()){why="layout";goto done;}
    why="connection";
    if(esp_http_client_set_header(client,"Accept-Encoding","identity")!=ESP_OK||
       esp_http_client_open(client,0)!=ESP_OK)goto done;
    int64_t length=esp_http_client_fetch_headers(client);
    int code=esp_http_client_get_status_code(client);
    if(code==404){result=CB_OTA_NO_RELEASE;why="no_release";goto done;}
    if(code!=200||!cb_ota_framing_valid(&framing,esp_http_client_is_chunked_response(client),length))goto done;
    uint8_t header[CB_OTA_HEADER_BYTES];uint64_t deadline=cb_now()+300000;
    if(!read_exact(client,header,sizeof(header),deadline))goto done;
    const unsigned size=cb_ota_wire_payload(header,slot->size,length,framing.chunked);
    const char *version=(const char *)header+CB_OTA_VERSION_OFFSET;
    why="signature";
    if(!size||!signature_ok(header))goto done;
    why="board_mismatch";
    if(!cb_ota_wire_padded(header+CB_OTA_MODEL_OFFSET,CB_BOARD_OTA_MODEL_BYTES,HT_BOARD_ID))goto done;
    int compare=newer(version);
    if(compare<0){why="version";goto done;}
    if(!compare){result=CB_OTA_CURRENT;why="";goto done;}
    unsigned count=size>CHUNK?CHUNK:size;
    why="connection";
    if(!read_exact(client,buffer,count,deadline))goto done;
    why="board_mismatch";
    if(!cb_ota_wire_image(buffer,count,HT_BOARD_ID))goto done;
    wait_for_phase_frame(check_revision,check_revision,CB_OTA_FAST_FRAME_MS,false);
    if(interrupted())goto done;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    total=size;
    unsigned transfer_latest=set_locked(CB_OTA_TRANSFER,"");
    xSemaphoreGive(cb_lock);
    cb_display_notify();
    why="write";
    if(esp_ota_begin(slot,OTA_WITH_SEQUENTIAL_WRITES,&write)!=ESP_OK)goto done;
    opened=true;
    unsigned progress=0;
    for(unsigned offset=0;offset<size;){
        if(offset){
            count=size-offset>CHUNK?CHUNK:size-offset;
            why="connection";
            if(!read_exact(client,buffer,count,deadline))goto done;
        }
        why="write";
        if(interrupted()||esp_ota_write(write,buffer,count)!=ESP_OK)goto done;
        offset+=count;received=offset;
        unsigned percent=(offset*100u)/size;
        unsigned step=percent/10;
        if(step!=progress){progress=step;transfer_latest=progress_frame(percent);}
        vTaskDelay(1);
    }
    if(!stream_finished(client,&framing,deadline)){why="connection";goto done;}
    esp_http_client_cleanup(client);client=NULL;
    wait_for_phase_frame(transfer_latest,transfer_latest,CB_OTA_FAST_FRAME_MS,false);
    if(interrupted())goto done;
    phase(CB_OTA_VERIFY,"");why="verify";
    esp_err_t verified=esp_ota_end(write);opened=false;
    if(verified!=ESP_OK||!matches_image(slot,version,header+CB_OTA_HASH_OFFSET,size,buffer))goto done;
    const unsigned verify_revision=progress_frame(100);
    wait_for_phase_frame(verify_revision,verify_revision,CB_OTA_CRITICAL_FRAME_MS,false);
    if(interrupted())goto done;
    /* Keep TF/filesystem writers out until restart. The OTA overlay uses
       the display task's hardware lock and does not need the FS mutex. */
    why="storage_busy";
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)goto done;
    storage_owned=true;
    why="layout";
    if(interrupted()||!ensure_baseline())goto done;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(!interrupted()){
        why="activation";
        if(remember_trial(slot->subtype)&&esp_ota_set_boot_partition(slot)==ESP_OK){
            activate=true;restart_revision=set_locked(CB_OTA_RESTART,"");
        }
    }
    xSemaphoreGive(cb_lock);
done:
    if(opened)esp_ota_abort(write);
    if(client)esp_http_client_cleanup(client);
    free(buffer);
    if(activate){
        wait_for_phase_frame(restart_revision,restart_revision,CB_OTA_CRITICAL_FRAME_MS,true);
        esp_restart();
    }
    if(storage_owned)xSemaphoreGive(cb_fs_lock);
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(cancelled){modal=false;stage=CB_OTA_IDLE;reason="cancelled";changed_locked();}
    else if(!strcmp(why,"connection"))set_locked(CB_OTA_OFFLINE,why);
    else set_locked(result,why);
    active=false;cb_reconfiguring=false;
    xSemaphoreGive(cb_lock);cb_pm_work_end();vTaskDelete(NULL);
}
static bool lan_url(const char *url){
    if(!url||strlen(url)>=sizeof(source)||strpbrk(url," @?#\\\r\n"))return false;
    unsigned a,b,c,d,port;int end=0;
    if(scan_address(url,"http://%3u.%3u.%3u.%3u:%5u/%n",&a,&b,&c,&d,&port,&end)!=5||
        end==0||!url[end]||a>255||b>255||c>255||d>255||!port||port>65535)return false;
    return a==10||(a==192&&b==168)||(a==172&&b>=16&&b<=31);
}
const char *cb_ota_start(const char *url){
    if(url&&!lan_url(url))return "source";
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const char *failure=NULL;
    if(active||trial_running()||cb_record_active||cb_audio_unsaved||cb_reconfiguring||cb_power_shutting_down())failure="busy";
    else if(!cb_safe||!cb_memory_ok){set_locked(CB_OTA_FAILED,"health");failure="health";}
    else if(!capable()){set_locked(CB_OTA_LEGACY,"layout");failure="layout";}
    else if(!cb_wifi_ready){strcpy(source,url?url:FEED);set_locked(CB_OTA_OFFLINE,"connection");failure="connection";}
    else if(!cb_status_bar_update_power_locked()){strcpy(source,url?url:FEED);set_locked(CB_OTA_POWER,"low_power");failure="low_power";}
    else{
        strcpy(source,url?url:FEED);received=0;total=0;cancelled=false;active=true;cb_reconfiguring=true;
        cb_pm_work_begin();const unsigned check_revision=set_locked(CB_OTA_CHECK,"");
        if(xTaskCreate(install,"cb_ota",8192,(void *)(uintptr_t)check_revision,3,NULL)!=pdPASS){
            active=false;cb_reconfiguring=false;cb_pm_work_end();set_locked(CB_OTA_FAILED,"memory");failure="memory";
        }
    }
    xSemaphoreGive(cb_lock);cb_display_activity();return failure;
}
const char *cb_ota_cancel(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);const char *failure=NULL;
    if(stage==CB_OTA_RESTART||trial_running())failure="restarting";
    else if(active)cancelled=true;
    else if(modal){modal=false;changed_locked();}
    xSemaphoreGive(cb_lock);return failure;
}
bool cb_ota_key(const char *key,bool held,bool remote){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool visible=modal,running=active||trial_running(),drawn=shown==revision;
    unsigned phase=stage;char url[sizeof(source)];
    if(visible&&!running&&drawn&&!held&&!remote&&!strcmp(key,"action"))strcpy(url,source);
    else url[0]=0;
    xSemaphoreGive(cb_lock);
    if(!visible||remote||held)return visible;
    if(!strcmp(key,"back"))cb_ota_cancel();
    else if(url[0]&&(phase==CB_OTA_FAILED||phase==CB_OTA_OFFLINE||phase==CB_OTA_POWER))cb_ota_start(!strcmp(url,FEED)?NULL:url);
    return true;
}
bool cb_ota_frame(uint8_t *frame,unsigned *rev){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(modal&&!active&&!trial_running()&&(cb_record_active||(hide_at&&cb_now()>=hide_at))){modal=false;hide_at=0;changed_locked();}
    bool visible=modal;
    unsigned current=stage,percent=progress_percent;
    *rev=revision;
    xSemaphoreGive(cb_lock);
    if(!visible||!frame)return visible;
    memset(frame,0xff,CB_FRAME_BYTES);cb_ota_ui(frame,current);
    if(current==CB_OTA_TRANSFER||current==CB_OTA_VERIFY)cb_ota_ui_progress(frame,percent);
    return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_ota_replace_done_locked(void){
    /* The confirmed USB completion now owns the display. Keep the OTA
       result available to status readers and retire only its duplicate cover. */
    if(stage==CB_OTA_DONE&&!active&&!trial_running()){modal=false;hide_at=0;}
}
#endif
void cb_ota_frame_shown(unsigned rev){xSemaphoreTake(cb_lock,portMAX_DELAY);shown=rev;xSemaphoreGive(cb_lock);}
bool cb_ota_status(cJSON *out){
    /* The transfer worker advances received atomically while the other
       snapshot fields and transfer boundaries are protected by cb_lock. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const char *stage_snapshot=stages[stage],*reason_snapshot=reason;
    const unsigned received_snapshot=received,total_snapshot=total;
    xSemaphoreGive(cb_lock);

    const esp_partition_t *slot=esp_ota_get_running_partition();
    cJSON *obj=cJSON_CreateObject();
    if(!obj)return false;
    if(cJSON_AddNumberToObject(obj,"version",1)&&cJSON_AddBoolToObject(obj,"capable",capable())&&
       cJSON_AddStringToObject(obj,"stage",stage_snapshot)&&cJSON_AddStringToObject(obj,"reason",reason_snapshot)&&
       cJSON_AddNumberToObject(obj,"received",received_snapshot)&&cJSON_AddNumberToObject(obj,"total",total_snapshot)&&
       cJSON_AddStringToObject(obj,"slot",slot?slot->label:"")&&cJSON_AddItemToObject(out,"ota",obj))return true;
    cJSON_Delete(obj);
    return false;
}
