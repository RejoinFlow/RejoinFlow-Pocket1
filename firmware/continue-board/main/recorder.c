#include "app.h"
#include "clock.h"
#include "device_settings.h"
#include "live_pcm.h"
#include "local_sparks_storage.h"
#include "record_ui.h"
#include "books.h"
#include "esp_heap_caps.h"
#include "power_idle.h"
#include "shared_spi.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "mbedtls/sha256.h"
#include <stdio.h>
#include <string.h>

#define CB_AUDIO_WRITER_STACK_BYTES 8192

/* Two complete PSRAM segments, one I2S producer and one persistent writer.
 * FREE -> QUEUED -> FREE after verified commit; a failure stays RETAINED.
 * No writer is allowed to zero an uncommitted buffer. */
static struct {atomic_int state;int slot;uint8_t *pcm;cb_record_t record;cb_record_extra_t extra;} buffers[2];
static QueueHandle_t queue;
static atomic_bool failed;
static bool capture_fault;
void cb_recorder_capture_fault(void){capture_fault=true;}
atomic_bool cb_audio_unsaved,cb_record_provisional,cb_record_discard;
static atomic_bool discarded;
bool cb_recorder_discarded(void){return discarded;}
static cb_record_t origin,active_record;
unsigned cb_recorder_min_pcm_bytes(void){return !cb_always_on&&strcmp(origin.context.frame_id,"action-dictation")&&strcmp(origin.context.frame_id,"device-assistant")?19200:0;}
static cb_record_extra_t session;
/* Immutable until both writers retire; retained PCM prevents the next session. */
static cb_frozen_reading_t *session_reading;
static unsigned segment;
static const char *failure_notice="RECORDING FAILED";
const char *cb_recorder_failure_notice(void){return failure_notice;}
static bool persist(unsigned index){
    if(!cb_hash_valid(buffers[index].record.hash)){uint8_t hash[32];if(mbedtls_sha256(buffers[index].pcm,buffers[index].record.bytes,hash,0))return false;for(unsigned i=0;i<32;i++)snprintf(buffers[index].record.hash+2*i,3,"%02x",hash[i]);}
    bool card=cb_spi_card_ready();int slot=buffers[index].slot;
    buffers[index].slot=-1;
    if(slot<0)slot=cb_storage_reserve();
#ifdef CB_BOARD_V3_NON_TOUCH
    if(slot<0){size_t max_bytes;slot=cb_storage_reserve_short_internal(buffers[index].record.bytes,&max_bytes);}
#endif
    if(card&&slot<CB_SLOTS){cb_record_stop=true;failed=true;}
    if(slot<0)return false;
    bool ok=cb_storage_commit_reading(slot,&buffers[index].record,&buffers[index].extra,session_reading&&session_reading->book_id[0]?session_reading:NULL,buffers[index].pcm);
    if(!ok){
        cb_storage_cancel(slot);
        if(slot>=CB_SLOTS){
            /* A card failure ends continuation. Save this still-owned buffer in
             * an internal slot when possible; never change its identity. */
            if(slot<CB_FLASH_FILE_BASE){cb_record_stop=true;failed=true;}
            slot=cb_storage_reserve_internal();
            ok=slot>=0&&cb_storage_commit_reading(slot,&buffers[index].record,&buffers[index].extra,session_reading&&session_reading->book_id[0]?session_reading:NULL,buffers[index].pcm);
            if(!ok&&slot>=0)cb_storage_cancel(slot);
        }
    }
    if(ok){
#ifdef CB_BOARD_V3_NON_TOUCH
        (void)cb_local_spark_remember(&buffers[index].record,&buffers[index].extra);
#endif
        if(!strcmp(buffers[index].record.id,origin.id))cb_books_note_saved(&buffers[index].record,&buffers[index].extra);
        cb_live_persisted(slot,&buffers[index].record,&buffers[index].extra,session_reading);
        cb_network_record_saved(slot,buffers[index].record.id);
        printf("CB_METRIC {\"v\":1,\"kind\":\"raw_upload\",\"event\":\"local_verified\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"writerStackFreeBytes\":%u}\n",(unsigned long long)cb_now(),buffers[index].record.id,(unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
    return ok;
}
/* Retry the exact retained recording, then retire only its stale storage
 * diagnostic. A new/unrelated peripheral error must remain visible. */
static void recover_retained(void){
    if(cb_record_active||!cb_audio_unsaved)return;
    bool retained=false;
    for(unsigned i=0;i<2;i++)if(atomic_load(&buffers[i].state)==2){
        cb_pm_work_begin();bool ok=persist(i);cb_pm_work_end();
        if(ok){memset(buffers[i].pcm,0,buffers[i].record.bytes);atomic_store(&buffers[i].state,0);}else retained=true;
    }
    if(retained)return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_audio_unsaved=false;
    if(!strcmp(cb_notice,"AUDIO UNSAVED"))cb_notice[0]=0;
    if(!strcmp(cb_last_error,"AUDIO UNSAVED")||!strcmp(cb_last_error,"Storage full or unavailable: audio retained in RAM; keep device powered")||
       !strcmp(cb_last_error,"Previous audio is still in RAM; keep power and free recording space")||
       !strcmp(cb_last_error,"Recording stopped: storage unavailable"))cb_last_error[0]=0;
    xSemaphoreGive(cb_lock);
    cb_record_set_state("board_saved");
}
static void writer(void *unused){
    (void)unused;unsigned index;
    for(;;){
        if(xQueueReceive(queue,&index,pdMS_TO_TICKS(5000))!=pdTRUE){
            recover_retained();
            continue;
        }
        if(persist(index)){
            memset(buffers[index].pcm,0,buffers[index].record.bytes);
            atomic_store(&buffers[index].state,0);
        }else{
            cb_record_stop=true;failed=true;cb_audio_unsaved=true;
            atomic_store(&buffers[index].state,2);
            cb_error("Storage full or unavailable: audio retained in RAM; keep device powered");
        }
    }
}
bool cb_recorder_start(void){
    buffers[0].pcm=cb_pcm;buffers[1].pcm=cb_pcm_second;
    buffers[0].slot=buffers[1].slot=-1;
    session_reading=heap_caps_calloc(1,sizeof(*session_reading),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!session_reading)return false;
    queue=xQueueCreate(2,sizeof(unsigned));
    return queue&&xTaskCreate(writer,"cb_audio_save",CB_AUDIO_WRITER_STACK_BYTES,NULL,6,NULL)==pdPASS;
}
bool cb_recorder_freeze_context_locked(void){
    memset(&session,0,sizeof(session));cb_books_frozen_context_locked(&session,session_reading);
    return session.book_id[0]!=0;
}
static void begin_segment(void){
    active_record=origin;if(segment)cb_id(active_record.id);
    active_record.context.monotonic_ms=origin.context.monotonic_ms+(uint64_t)segment*CB_MAX_MS;
    if(segment&&active_record.context.time_known){
        const uint64_t epoch=cb_unix_ms+active_record.context.monotonic_ms-cb_sync_ms;
        (void)cb_clock_format_utc(epoch,false,active_record.created_at);
    }
    /* Long recordings leave the shared TLS channel available for durable uploads
     * and the owner's stop command throughout the session. */
    if(segment&&segment%30==0)strcpy(session.session_id,active_record.id);
    if(!cb_always_on&&strcmp(active_record.context.frame_id,"action-dictation")&&cb_settings_upload_allowed()){
        cb_live_begin_reading(&active_record,session.session_id,segment%30,session_reading&&session_reading->book_id[0]?session_reading:NULL);
        /* The second tap can arrive while the provisional stream is allocated. */
        if(cb_always_on)cb_live_end(true);
    }
}
static void release_unused(void){
    for(unsigned i=0;i<2;i++)if(atomic_load(&buffers[i].state)==0&&buffers[i].slot>=0){cb_storage_cancel(buffers[i].slot);buffers[i].slot=-1;}
}
static uint8_t *segment_ready(uint8_t *pcm,size_t bytes,bool final,void *unused){
    (void)unused;
    if(final&&!segment&&!capture_fault&&bytes<cb_recorder_min_pcm_bytes())cb_record_discard=true;
    unsigned index=pcm==buffers[0].pcm?0:1,next=1-index;
    /* A missing next reservation ends this session before another sample is
     * accepted. Its last committed segment must be marked session_ended. */
    if(!final&&!strcmp(origin.context.frame_id,"action-dictation")){final=true;cb_record_stop=true;}
    bool capacity_end=false;
    if(!final&&!cb_record_discard&&!cb_record_provisional&&!failed&&atomic_load(&buffers[next].state)==0){
        buffers[next].slot=cb_storage_reserve();
        capacity_end=buffers[next].slot<0;
        if(capacity_end){final=true;cb_record_stop=true;if(cb_always_on){failure_notice="OUTBOX FULL";failed=true;}}
    }
    /* Reserve outside the state lock, then close the current segment against
       Back before the writer or the preview can finish it. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    const bool cancel=cb_record_discard||cb_record_provisional;
    cb_live_end(cancel);
    xSemaphoreGive(cb_lock);
    if(cancel){memset(pcm,0,bytes);discarded=true;return pcm;}
    cb_record_t *record=&buffers[index].record;*record=active_record;
    record->bytes=(uint32_t)bytes;record->duration_ms=(uint32_t)(bytes/32);
    buffers[index].extra=session;buffers[index].extra.segment_index=segment++%30;
    buffers[index].extra.session_ended=(final||segment%30==0)&&!capture_fault;
    uint8_t hash[32];
    if(mbedtls_sha256(pcm,bytes,hash,0)!=0){cb_audio_unsaved=true;failed=true;atomic_store(&buffers[index].state,2);return NULL;}
    for(unsigned i=0;i<32;i++)snprintf(record->hash+2*i,3,"%02x",hash[i]);
    atomic_store(&buffers[index].state,1);
    if(xQueueSend(queue,&index,0)!=pdTRUE){atomic_store(&buffers[index].state,2);cb_audio_unsaved=true;failed=true;return NULL;}
    if(final||cb_record_discard)return pcm;
    if(failed||atomic_load(&buffers[next].state)!=0){cb_record_stop=true;failed=true;return NULL;}
    begin_segment();return buffers[next].pcm;
}
bool cb_recorder_run(const cb_record_t *record){
    failure_notice=cb_audio_unsaved?"AUDIO UNSAVED":"RECORDING FAILED";
    discarded=false;
    if(!queue||cb_audio_unsaved)return false;
    if(atomic_load(&buffers[0].state)||atomic_load(&buffers[1].state))return false;
    if(cb_record_discard){discarded=true;return true;}
    buffers[0].slot=cb_storage_reserve();
#ifdef CB_BOARD_V3_NON_TOUCH
    size_t pcm_limit=CB_PCM_BYTES;
    if(buffers[0].slot<0)buffers[0].slot=cb_storage_reserve_short_internal(CB_RATE*2u,&pcm_limit);
#endif
    if(buffers[0].slot<0){
        if(cb_record_discard){discarded=true;return true;}
        failure_notice="OUTBOX FULL";cb_error("Recording blocked: no free recording slot; synchronize pending audio first");return false;
    }
    cb_books_suspend();
    bool desktop_dictation=!strcmp(record->context.frame_id,"action-dictation");
    if(desktop_dictation||!strcmp(record->context.frame_id,"device-assistant")){memset(&session,0,sizeof(session));if(session_reading)memset(session_reading,0,sizeof(*session_reading));}
    origin=*record;strcpy(session.session_id,record->id);
    segment=0;failed=false;capture_fault=false;
    const char *error=NULL;cb_record_set_state("recording");
    cb_pm_work_begin();begin_segment();
    bool ok;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(pcm_limit<CB_PCM_BYTES)ok=cb_capture_stream_limited(buffers[0].pcm,pcm_limit,segment_ready,NULL,&error,desktop_dictation);
    else
#endif
        ok=cb_capture_stream(buffers[0].pcm,segment_ready,NULL,&error,desktop_dictation);
    cb_live_end(!ok||cb_record_discard||cb_record_provisional);
    release_unused();
    /* A release before I2S accepted any samples is a cancelled gesture. Keep
       rail/indicator cleanup faults and any already captured segment visible. */
    if(!ok&&!segment&&!cb_audio_unsaved&&cb_safe&&cb_record_stop&&error&&
       !strcmp(error,"REC released before capture was ready"))discarded=true;
    discarded=cb_record_discard||discarded;
    if(!discarded)cb_record_set_state("saving");
    while(atomic_load(&buffers[0].state)==1||atomic_load(&buffers[1].state)==1)vTaskDelay(pdMS_TO_TICKS(10));
    cb_pm_work_end();
    if(discarded){
        if(!cb_safe){cb_error(error?error:"Audio cleanup failed");return false;}
        if(!cb_audio_unsaved)return true;
    }
    if(!ok||failed){if(cb_audio_unsaved)failure_notice="AUDIO UNSAVED";cb_error(error?error:"Recording stopped: storage unavailable");return false;}
    return true;
}
