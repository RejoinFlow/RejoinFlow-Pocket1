#include "ui_locale.h"
#include "live_pcm.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "local_spark_view.h"
#include "local_sparks_storage.h"
#include "device_panel.h"
#include "power_control.h"
#endif
#include "mindshell_choice.h"
#include "text_card.h"
#include "live_queue.h"
#include "bitmap_rle.h"
#include "cloud_config.h"
#include "cloud_events.h"
#include "cloud_ui.h"
#include "device_settings.h"
#include "cloud_transport.h"
#include "tls_session.h"
#include "tls_upgrade.h"
#include "latency_trace.h"
#include "record_ui.h"
#include "power_control.h"
#include "power_idle.h"
#include "esp_heap_caps.h"
#include "esp_crt_bundle.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "live_ws_write.h"
#ifdef ESP_PLATFORM
#include "esp_tls.h"
#include "lwip/sockets.h"
#include "lwip/tcp.h"
#endif
/* Independent, lossy preview channel. Durable recorder buffers and ACKs never
 * enter this module. One producer and one network consumer per queue. */
#include "live_save.h"
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
#include "local_sparks_storage.h"
#include "zhihu_explore.h"
#endif
typedef struct {atomic_uint state;cb_live_queue_t queue;cb_record_t record;char turn[CB_ID],session_id[CB_ID];unsigned segment,generation;uint64_t started,ended_at,network_ready_at;bool direct,text_mode,end_traced,save_mode,trace_mode,offline_start,audio_ack,deferred;struct {uint32_t at,seq;} sent_at[CB_LIVE_QUEUE_SLOTS];cb_frozen_reading_t *reading;} live_t;
static live_t sessions[2];
static atomic_int producing=-1;
static atomic_bool capture_intent_supported;
static atomic_bool worker_busy;
static atomic_bool persistent_supported,connection_parked,connection_yield,prepare_requested,websocket_reused;
static atomic_bool radio_paused;
static atomic_uint prepare_until,preconnect_ms,parked_tick;
static atomic_uint prepare_contentions,cold_prepares,cold_prepared;
#ifdef CB_BOARD_V3_NON_TOUCH
enum { SPARK_PREPARE_MS=8000, SPARK_PREPARE_INTERVAL_MS=30000 };
static atomic_uint spark_prepare_until,spark_prepare_after;
static atomic_bool spark_parked;
#endif
/* The live worker owns these handles, including while parked. HTTP requests
 * only signal yield; they never close a socket from another task. */
static esp_transport_handle_t parked_tls,parked_ws,parked_parent;
static uint64_t parked_at,prepare_began_at,prepare_ended_at;static unsigned parked_turns;
typedef struct {char *data;size_t used;int remaining;bool fin;bool started;uint64_t first_byte;} incoming_t;
static incoming_t idle_input;
static atomic_bool idle_status_advertised, idle_status_parked, idle_status_outstanding;
static bool socket_status_mode; /* Live worker owns the negotiated socket. */
static unsigned idle_sequence,idle_pending_seq;
static char *idle_request;
static cJSON *idle_reply;
static atomic_uint idle_status_receipts;
static char parked_origin[CB_CLOUD_ORIGIN_BYTES],parked_token[80];

static atomic_uint generation;
static bool available;
static cb_text_card_t *text_card;
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
/* Keep recently received text independent of the foreground card and the
 * audio receipt. The list may be opened after another session starts. */
static struct {
    char owner[65],id[CB_ID];
    uint8_t *ink;
    bool dirty;
} spark_excerpts[4];
static unsigned spark_excerpt_next;

static bool remember_spark_excerpt_locked(const char *id,const char *record_owner){
    /* The session owns this identity. The reader checks the current account. */
    if(!cb_hash_valid(record_owner))return false;
    unsigned slot=spark_excerpt_next;
    for(unsigned i=0;i<4;i++)if(!strcmp(record_owner,spark_excerpts[i].owner)&&!strcmp(id,spark_excerpts[i].id)){
        slot=i;break;
    }
    if(!spark_excerpts[slot].ink)
        spark_excerpts[slot].ink=heap_caps_malloc(CB_SPARK_TEXT_ROWS*66,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!spark_excerpts[slot].ink)return false;
    const bool first=strcmp(id,spark_excerpts[slot].id)||strcmp(record_owner,spark_excerpts[slot].owner);
    if(!cb_text_card_spark_excerpt(text_card,spark_excerpts[slot].ink)){
        spark_excerpts[slot].id[0]=0;return false;
    }
    const bool publish=first||text_card->final;
    if(first)spark_excerpt_next=(slot+1)%4;
    strcpy(spark_excerpts[slot].owner,record_owner);strcpy(spark_excerpts[slot].id,id);
    spark_excerpts[slot].dirty=true;
    if(publish&&(cb_selected==CB_LOCAL_SPARK_LIST||(cb_selected==CB_LOCAL_SPARK&&!strcmp(cb_local_spark_selection,id)))){
        cb_display_requested=cb_selected;
        cb_display_notify();
    }
    return publish;
}

void cb_live_spark_persist_locked(const char owner[65],const char *id){
    enum { BYTES=CB_SPARK_TITLE_ROW_BYTES*CB_SPARK_EXCERPT_HEIGHT };
    if(xSemaphoreTake(cb_lock,0)!=pdTRUE)return;
    uint8_t *compact=NULL;
    for(unsigned i=0;i<4;i++){
        if(!spark_excerpts[i].dirty||strcmp(owner,spark_excerpts[i].owner)||strcmp(id,spark_excerpts[i].id))continue;
        compact=heap_caps_malloc(BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(compact){
            for(unsigned row=0;row<CB_SPARK_EXCERPT_HEIGHT;row++)
                memcpy(compact+row*CB_SPARK_TITLE_ROW_BYTES,spark_excerpts[i].ink+row*66+5,CB_SPARK_TITLE_ROW_BYTES);
            spark_excerpts[i].dirty=false;
        }
        break;
    }
    xSemaphoreGive(cb_lock);
    if(compact){(void)cb_local_spark_preview_store_locked(owner,id,compact);free(compact);}
}

bool cb_live_spark_excerpt(uint8_t *frame,unsigned top,const char owner[65],const char *id){
    bool found=false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    for(unsigned i=0;i<4;i++)if(!strcmp(owner,spark_excerpts[i].owner)&&!strcmp(id,spark_excerpts[i].id)&&
                                 spark_excerpts[i].ink){
        for(unsigned row=0;row<CB_SPARK_TEXT_ROWS;row++)
            memcpy(frame+(top+row)*66+5,spark_excerpts[i].ink+row*66+5,56);
        found=true;break;
    }
    xSemaphoreGive(cb_lock);
    return found;
}
#endif
static atomic_bool text_supported,text_active,card_supported;
static char card_revision[65];static int card_requested_page=-1;
static bool drawn_document;static unsigned card_displayed_revision;
static char card_question_token[53],drawn_question_token[53];
static bool question_glass_verified;
static cb_choice_t choice;static cJSON *choice_request;static uint64_t choice_request_started;
static unsigned answer_revision,drawn_answer_revision,answer_displayed_revision;static char answer_message[CB_ID];
static atomic_bool asr_missing,direct_supported,direct_active,save_supported,service_known;
static atomic_uint first_ready_ms,first_preview_ms,first_displayed_ms;
static uint64_t preview_started;
static bool first_preview_seen,first_displayed_seen,drawn_final,text_negotiated;
static unsigned final_displayed_revision;
static atomic_int session_http;
static atomic_uint session_attempts,session_phase,sent_bytes,receive_ms,send_ms,received_bytes;
static atomic_bool no_delay,reused_connection;
static atomic_uint connect_attempts,tls_connect_ms,upgrade_ms,transport_queue_ms;
static atomic_int connect_result,upgrade_http,connect_esp_error,connect_tls_error,connect_tls_flags,connect_socket_error;
static atomic_uint connect_ms,write_retries,partial_writes;
static atomic_int parent_connect_result,parent_read_result,parent_write_result;static atomic_uint parent_retries;
static atomic_int read_result,write_result,write_errno;
static atomic_uint io_internal_free;
static atomic_uint failure_stage;
enum {F_NONE,F_READ_POLL,F_READ_TRANSPORT,F_READ_FRAME,F_READ_JSON,F_READY_ID,F_PROVIDER,F_WRITE_START,F_WRITE_AUDIO,F_WRITE_FINISH,F_READY_TIMEOUT,F_FINISH_TIMEOUT};
enum {LIVE_CONTROL_WRITE_MS=3000,LIVE_AUDIO_WRITE_MS=5000};
static int read_failed(unsigned stage){atomic_store(&failure_stage,stage);return -1;}
static bool send_frame(esp_transport_handle_t tls,unsigned opcode,const void *data,size_t size,unsigned stage,unsigned timeout_ms){
    size_t write_block=0;
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Keep each TLS write within one typical TCP segment while preserving the
       original WebSocket frame, sequence, and 200 ms PCM payload. */
    if(stage==F_WRITE_AUDIO)write_block=1024;
#endif
    cb_ws_write_stats_t stats;int n=cb_ws_write_all(tls,opcode,data,size,timeout_ms,write_block,&stats);
    atomic_store(&write_result,stats.last);if(stats.last_errno)atomic_store(&write_errno,stats.last_errno);atomic_fetch_add(&write_retries,stats.retries);atomic_fetch_add(&partial_writes,stats.partial);
    if(n==(int)size)return true;
    atomic_store(&failure_stage,stage);
#ifdef ESP_PLATFORM
    atomic_store(&io_internal_free,heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
#endif
    return false;
}
void cb_live_service_config(const cJSON *config){atomic_store(&idle_status_advertised,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(config,"idleStatusVersion"))==1);atomic_store(&card_supported,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(config,"conversationCardVersion"))==1);atomic_store(&persistent_supported,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(config,"persistentRealtimeVersion"))==1);atomic_store(&capture_intent_supported,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(config,"captureIntentVersion"))==1);atomic_store(&save_supported,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(config,"realtimeSaveVersion"))==1);atomic_store(&text_supported,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(config,"textPreviewVersion"))==1);const cJSON *v=cJSON_GetObjectItemCaseSensitive(config,"asrConfigured");if(cJSON_IsBool(v))atomic_store(&asr_missing,!cJSON_IsTrue(v));atomic_store(&direct_supported,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(config,"directRealtimeVersion"))==1);atomic_store(&service_known,true);}
static TaskHandle_t worker;
#define PREVIEW_PAGES 8
static uint8_t *preview;
static unsigned page_index[PREVIEW_PAGES],page_revision[PREVIEW_PAGES];
static unsigned page_first,page_count,page_total,selected_page,selected_revision;
static bool page_follow=true,preview_dirty;
static char preview_id[CB_ID],preview_turn[CB_ID],preview_owner[CB_ID],last_error[48];
static unsigned preview_revision,preview_generation,shown_revision,published_revision,drawn_revision,drawn_generation;
static uint64_t preview_published;
static void error(const char *code){xSemaphoreTake(cb_lock,portMAX_DELAY);if(strcmp(last_error,code)){snprintf(last_error,sizeof(last_error),"%s",code);cb_record_ui_preview_changed_locked();}xSemaphoreGive(cb_lock);}
static void session_error(const live_t *s,const char *code){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(s->generation==preview_generation&&!strcmp(s->turn,preview_owner)&&strcmp(last_error,code)){snprintf(last_error,sizeof(last_error),"%s",code);cb_record_ui_preview_changed_locked();}
    xSemaphoreGive(cb_lock);
}
bool cb_live_busy(void){return atomic_load(&worker_busy);}
static bool cache_waiting(void){
 cb_record_ui_t ui=cb_record_ui_snapshot();
 return cb_bundle_installing()||cb_cloud_ui_pending()||(cb_cloud_events_refresh_pending()&&!cb_record_ui_conversation(&ui));
}
void cb_live_committed(void){if(worker)xTaskNotifyGive(worker);}
void cb_live_prepare(void){
    if(!available||radio_paused||cache_waiting()||!cb_cloud_enabled()||!cb_settings_upload_allowed())return;
    if(atomic_load(&connection_parked)&&!atomic_load(&connection_yield))return;
    atomic_store(&prepare_until,(unsigned)cb_now()+5000);atomic_store(&prepare_requested,true);
    if(worker)xTaskNotifyGive(worker);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool spark_prepare_valid(unsigned deadline){
    return deadline&&(int32_t)(deadline-(unsigned)cb_now())>0&&!radio_paused&&cb_wifi_ready&&
        !cb_pm_standby_pending()&&!cb_reconfiguring&&!cb_power_shutting_down()&&
        !cb_cloud_ui_pending()&&!cb_bundle_installing();
}
bool cb_live_spark_prepare_active(void){
    return spark_prepare_valid(atomic_load(&spark_prepare_until));
}
void cb_live_prepare_sparks(void){
    if(!available||!worker||cb_live_busy()||cb_record_active||cb_rec_pressed||
       !cb_cloud_enabled()||!cb_settings_upload_allowed()||!cb_cloud_clock_ready()||
       !service_known||!persistent_supported||!direct_supported||asr_missing||cache_waiting())return;
    if(!cb_pending){cb_live_prepare();return;}
    unsigned now=(unsigned)cb_now(),deadline=now+SPARK_PREPARE_MS;
    if(!deadline)deadline=UINT32_MAX;
    if(!spark_prepare_valid(deadline))return;
    unsigned after=atomic_load(&spark_prepare_after),next=now+SPARK_PREPARE_INTERVAL_MS;
    if((after&&(int32_t)(now-after)<0)||
       !atomic_compare_exchange_strong(&spark_prepare_after,&after,next?next:1u))return;
    atomic_store(&spark_prepare_until,deadline);
    xTaskNotifyGive(worker);
}
#endif
/* Briefly defer unsolicited polling. Active requests retain the ordinary
   yield path, and a committed original immediately overrides the grace. */
static const char *persistent_path(bool status_mode){
    return status_mode?"/api/cloud/device/realtime/direct?connectionVersion=1&idleStatus=1":
                       "/api/cloud/device/realtime/direct?connectionVersion=1";
}
bool cb_live_status_parked(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(atomic_load(&spark_parked)&&!cb_live_spark_prepare_active())return false;
#endif
    return !radio_paused&&connection_parked&&idle_status_parked&&!connection_yield&&!cb_pending;
}
/* Sole caller is the status task. Only the live worker touches the socket.
   A REC can send start/PCM while a heartbeat response is still in flight. */
bool cb_live_status_exchange(const cJSON *body,uint64_t after,cJSON **result){
    *result=NULL;
    if(!cb_live_status_parked()||!body)return false;
    if(++idle_sequence==0)++idle_sequence;
    cJSON *envelope=cJSON_CreateObject();
    if(!envelope)return false;
    cJSON_AddStringToObject(envelope,"type","status");cJSON_AddNumberToObject(envelope,"seq",idle_sequence);
    cJSON_AddNumberToObject(envelope,"after",(double)after);
    cJSON_AddItemReferenceToObject(envelope,"input",(cJSON *)body);
    char *wire=cJSON_PrintUnformatted(envelope);cJSON_Delete(envelope);
    if(!wire||strlen(wire)>16384){free(wire);return false;}
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool accepted=cb_live_status_parked()&&!idle_pending_seq;
    if(accepted){idle_request=wire;idle_pending_seq=idle_sequence;idle_status_outstanding=true;}
    xSemaphoreGive(cb_lock);
    if(!accepted){free(wire);return false;}
    if(worker)xTaskNotifyGive(worker);
    uint64_t deadline=cb_now()+3500;
    for(;;){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(idle_reply||!idle_pending_seq||cb_now()>=deadline){
            *result=idle_reply;idle_reply=NULL;idle_pending_seq=0;idle_status_outstanding=false;
            free(idle_request);idle_request=NULL;xSemaphoreGive(cb_lock);
            if(!*result)cb_live_http_yield();
            return *result!=NULL;
        }
        xSemaphoreGive(cb_lock);vTaskDelay(pdMS_TO_TICKS(20));
    }
}
bool cb_live_park_grace(void){
    if(radio_paused||!atomic_load(&connection_parked)||atomic_load(&connection_yield))return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cb_live_spark_prepare_active())return true;
    if(atomic_load(&spark_parked))return false;
#endif
    return !cb_pending&&(uint32_t)((uint32_t)cb_now()-atomic_load(&parked_tick))<(idle_status_parked?45000u:3000u);
}
void cb_live_http_yield(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    bool requested=atomic_exchange(&spark_prepare_until,0)!=0;
#else
    bool requested=false;
#endif
    if(atomic_load(&connection_parked)){atomic_store(&connection_yield,true);requested=true;}
    if(requested&&worker)xTaskNotifyGive(worker);
}
void cb_live_radio_pause(bool paused){
    atomic_store(&radio_paused,paused);
    if(paused){atomic_store(&prepare_requested,false);cb_live_http_yield();}
    else cb_live_prepare();
    if(worker)xTaskNotifyGive(worker);
}
bool cb_live_radio_paused(void){return atomic_load(&radio_paused);}
static void parked_close(void){
    if(!parked_ws)return;
    atomic_store(&connection_parked,false);idle_status_parked=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(atomic_exchange(&spark_parked,false))atomic_store(&spark_prepare_until,0);
#endif
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    free(idle_request);idle_request=NULL;idle_pending_seq=0;idle_status_outstanding=false;
    xSemaphoreGive(cb_lock);
    free(idle_input.data);memset(&idle_input,0,sizeof(idle_input));
    esp_transport_close(parked_ws);esp_transport_destroy(parked_ws);esp_transport_destroy(parked_parent);
    parked_tls=parked_ws=parked_parent=NULL;parked_turns=0;atomic_store(&connection_yield,false);memset(parked_token,0,sizeof(parked_token));
    cb_cloud_tls_release();
}
static bool confirmed_capture_waiting(void);
static bool parked_valid(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(atomic_load(&spark_parked)&&!cb_live_spark_prepare_active()&&!confirmed_capture_waiting())return false;
#endif
    return !radio_paused&&parked_ws&&cb_wifi_ready&&!cb_reconfiguring&&!cb_power_shutting_down()&&!cb_pm_standby_pending()&&
        !atomic_load(&connection_yield)&&cb_now()-parked_at<(socket_status_mode?45000u:20000u)&&parked_turns<8&&
        !strcmp(parked_origin,cb_cloud_config()->base_url)&&!strcmp(parked_token,cb_cloud_config()->token)&&
        (idle_status_outstanding||esp_transport_poll_read(parked_ws,0)==0);
}
static void park_connection_mode(esp_transport_handle_t tls,esp_transport_handle_t ws,esp_transport_handle_t parent,unsigned turns,bool sparks){
    parked_tls=tls;parked_ws=ws;parked_parent=parent;parked_at=cb_now();parked_turns=turns;
    snprintf(parked_origin,sizeof(parked_origin),"%s",cb_cloud_config()->base_url);
    snprintf(parked_token,sizeof(parked_token),"%s",cb_cloud_config()->token);
#ifdef CB_BOARD_V3_NON_TOUCH
    atomic_store(&spark_parked,sparks);
#else
    (void)sparks;
#endif
    idle_status_parked=socket_status_mode;atomic_store(&parked_tick,(uint32_t)parked_at);atomic_store(&connection_parked,true);
}
static void park_connection(esp_transport_handle_t tls,esp_transport_handle_t ws,esp_transport_handle_t parent,unsigned turns){
    park_connection_mode(tls,ws,parent,turns,false);
}
static bool confirmed_capture_waiting(void){
    if(cb_record_active&&!cb_record_provisional)return true;
    for(unsigned i=0;i<2;i++){
        unsigned state=atomic_load_explicit(&sessions[i].state,memory_order_acquire);
        if(state==2||(state==1&&!cb_record_provisional))return true;
    }
    return false;
}
static bool prepare_cancelled(void *context){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(context){
        const unsigned deadline=*(const unsigned *)context;
        return deadline!=atomic_load(&spark_prepare_until)||!spark_prepare_valid(deadline)||
            (cache_waiting()&&!confirmed_capture_waiting());
    }
#else
    (void)context;
#endif
    return radio_paused||!cb_wifi_ready||cb_reconfiguring||cb_power_shutting_down()||cb_pm_standby_pending()||
           ((cb_pending||cache_waiting())&&!confirmed_capture_waiting());
}
/* Only contention is retryable in the short admission window. Once started,
   the live worker owns the socket and a newly confirmed REC can reuse it. */
static bool prepare_connection_before(unsigned spark_deadline){
    static uint64_t next_cold_prepare;
    if(radio_paused||parked_ws||!atomic_load(&persistent_supported)||!atomic_load(&direct_supported)||atomic_load(&asr_missing)||
       !cb_wifi_ready||!cb_cloud_clock_ready()||cb_pm_standby_pending()||cb_reconfiguring||cb_power_shutting_down())return true;
    if((cb_pending&&!spark_deadline)||cache_waiting()||confirmed_capture_waiting())return true;
    if(!cb_cloud_tls_acquire(0)){atomic_fetch_add(&prepare_contentions,1);return false;}
    if(radio_paused||cache_waiting()){cb_cloud_tls_release();return true;}
    bool warm=cb_cloud_tls_reusable();
    bool negotiated=atomic_load(&idle_status_advertised);
    uint64_t began=cb_now();
    unsigned budget=warm?(negotiated?2500u:1000u):8000u;
    void *cancel_context=NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(spark_deadline){
        cancel_context=&spark_deadline;
        const int32_t remaining=(int32_t)(spark_deadline-(unsigned)began);
        if(remaining<=0||prepare_cancelled(cancel_context)){cb_cloud_tls_release();return true;}
        if(budget>(unsigned)remaining)budget=(unsigned)remaining;
    }
#endif
    /* A cold speculative connection needs the direct idle-status protocol.
       Work after lock acquisition consumes the same Sparks window. */
    if(!warm&&(!negotiated||began<next_cold_prepare)){
        cb_cloud_tls_release();return true;
    }
    if(!warm){next_cold_prepare=began+30000;atomic_fetch_add(&cold_prepares,1);}
    worker_busy=true;cb_pm_work_begin();
    prepare_began_at=began;char host[CB_CLOUD_ORIGIN_BYTES],bearer[96];unsigned port;
    esp_transport_handle_t tls=warm?cb_tls_session_borrow():cb_tls_session_get(cb_cloud_config()->base_url,began);
    esp_transport_handle_t parent=NULL,ws=NULL;
    bool ok=false;
    if(tls&&cb_cloud_origin(cb_cloud_config()->base_url,host,&port)){
        parent=cb_tls_upgrade_parent(tls,host,(int)port,warm);
        if(parent){
            if(warm)cb_tls_upgrade_warm_only(parent);
            cb_tls_upgrade_window(parent,began+budget,prepare_cancelled,cancel_context);
            ws=esp_transport_ws_init(parent);
        }
        snprintf(bearer,sizeof(bearer),"Bearer %s",cb_cloud_config()->token);
        socket_status_mode=atomic_load(&idle_status_advertised);
        esp_transport_ws_config_t config={.ws_path=persistent_path(socket_status_mode),.auth=bearer,.propagate_control_frames=false};
        if(ws&&esp_transport_ws_set_config(ws,&config)==ESP_OK)
            ok=esp_transport_connect(ws,host,(int)port,(int)budget)>=0&&esp_transport_ws_get_upgrade_request_status(ws)==101;
        if(parent)cb_tls_upgrade_window(parent,0,NULL,NULL);
    }
    memset(bearer,0,sizeof(bearer));prepare_ended_at=cb_now();atomic_store(&preconnect_ms,(unsigned)(prepare_ended_at-began));
    if(ok&&!prepare_cancelled(cancel_context)){
        cb_tls_session_remember();park_connection_mode(tls,ws,parent,0,spark_deadline!=0);
        if(!warm)atomic_fetch_add(&cold_prepared,1);
    }
    else{
        if(ws){esp_transport_close(ws);esp_transport_destroy(ws);}else if(tls)esp_transport_close(tls);
        if(parent)esp_transport_destroy(parent);
        if(!warm)cb_tls_session_failed();
        cb_cloud_tls_release();
    }
    cb_pm_work_end();worker_busy=false;
    return true;
}
static bool prepare_connection(void){return prepare_connection_before(0);}
/* cb_lock owns both the glyph cache and its text snapshot. */
static void capture_text_reset(bool ask,bool continuation){
    bool retained=ask&&continuation&&text_card&&atomic_load(&text_active)&&cb_text_card_continue(text_card);
    if(text_card&&!retained){cb_text_card_reset(text_card);text_card->ask=ask;}
    if(text_card)text_card->layout_version=2;
    cb_record_ui_text_layout_locked(2);
    atomic_store(&text_active,false);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static uint8_t *history_title;
enum { HISTORY_TITLE_BYTES=CB_SPARK_TITLE_HEIGHT*CB_SPARK_TITLE_ROW_BYTES };
/* The generic document title is "Spark". The same recording result includes
   the real, typeset title; overlay it without depending on the glyph window. */
static void history_title_locked(const cJSON *result){
    const cJSON *title=cJSON_GetObjectItemCaseSensitive(result,"sparkTitle");
    const char *ink=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(title,"ink"));
    if(!ink || strlen(ink)!=4*((HISTORY_TITLE_BYTES+2)/3))return;
    size_t size=0;
    uint8_t *next=heap_caps_malloc(HISTORY_TITLE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(next && !mbedtls_base64_decode(next,HISTORY_TITLE_BYTES,&size,(const unsigned char *)ink,strlen(ink)) &&
       size==HISTORY_TITLE_BYTES){
        free(history_title);history_title=next;
    }else free(next);
}
#endif
static void reset_card_view_locked(const char *owner,bool ask,bool continuation){
#ifdef CB_BOARD_V3_NON_TOUCH
    free(history_title);history_title=NULL;
#endif
    preview_generation=atomic_fetch_add(&generation,1)+1;last_error[0]=0;
    cb_choice_clear(&choice);cJSON_Delete(choice_request);choice_request=NULL;
    card_revision[0]=card_question_token[0]=drawn_question_token[0]=0;card_requested_page=-1;
    question_glass_verified=drawn_document=false;card_displayed_revision=0;
    answer_revision=drawn_answer_revision=answer_displayed_revision=0;answer_message[0]=0;
    capture_text_reset(ask,continuation);
    preview_revision=published_revision=shown_revision=selected_revision=0;
    free(preview);preview=NULL;page_first=page_count=page_total=selected_page=0;
    page_follow=true;preview_dirty=false;preview_id[0]=preview_turn[0]=0;
    preview_started=cb_now();strcpy(preview_owner,owner);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static char history_receiver[65];
static char seen_owner[65],seen_ids[4][CB_ID];
static unsigned seen_next,spark_text_generation;
static char spark_text_owner[65],drawn_spark_owner[65],drawn_spark_id[CB_ID];

static bool seen_id_locked(const char *id){
    for(unsigned i=0;i<sizeof(seen_ids)/sizeof(*seen_ids);i++)
        if(!strcmp(seen_ids[i],id))return true;
    return false;
}
bool cb_live_spark_text_seen(const char owner[65],const char *id){
    /* The Sparks renderer can hold cb_fs_lock. Never wait for the UI lock. */
    if(xSemaphoreTake(cb_lock,0)!=pdTRUE)return false;
    bool seen=owner[0]&&id[0]&&!strcmp(seen_owner,owner)&&seen_id_locked(id);
    xSemaphoreGive(cb_lock);
    return seen;
}
static void note_spark_text_locked(const char *owner,const char *id){
    if(strcmp(seen_owner,owner)){
        memset(seen_ids,0,sizeof(seen_ids));
        strcpy(seen_owner,owner);
    }
    if(seen_id_locked(id))return;
    strcpy(seen_ids[seen_next],id);
    seen_next=(seen_next+1)%(sizeof(seen_ids)/sizeof(*seen_ids));
}
bool cb_live_spark_history_current_locked(unsigned session){
    const cb_record_ui_t ui=cb_record_ui_snapshot_locked();
    return session && ui.spark_history==session && ui.follow && ui.focused &&
           !cb_record_active && !cb_rec_pressed && !cb_audio_unsaved && !cb_reconfiguring &&
           !cb_display_is_standby_locked() && !cb_power_shutting_down() && !cb_panel_active() &&
           cb_network_spark_owner_locked(history_receiver) && cb_cloud_enabled() &&
           cb_settings_upload_allowed() && !strcmp(cb_local_spark_selection,ui.id) &&
           (cb_selected==CB_LOCAL_SPARK || (cb_selected>=0 && (unsigned)cb_selected<cb_bundle.count &&
            cb_bundle.pages[cb_selected].page==CB_INSPIRATION &&
            !strcmp(cb_bundle.pages[cb_selected].thread_id,ui.thread)));
}
void cb_live_request_spark_locked(const char owner[65],const char *recording,const char *message,const char *thread){
    if(!available||!text_card||worker_busy||cb_record_active||cb_rec_pressed||cb_audio_unsaved||
       !cb_cloud_enabled()||!cb_settings_upload_allowed()||!cb_network_spark_owner_locked(owner))return;
    cb_record_ui_resume_spark_locked(recording,message,thread);
    reset_card_view_locked(recording,false,false);
    strcpy(history_receiver,owner);
    card_requested_page=0;
    cb_network_spark_history_wake();
}
bool cb_live_spark_cold_query(unsigned session,char *query,size_t capacity,int *page){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool due=cb_live_spark_history_current_locked(session)&&text_card&&!worker_busy&&
        card_requested_page>=0&&(!text_card->document||(unsigned)card_requested_page!=text_card->page);
    if(due){
        *page=card_requested_page;
        snprintf(query,capacity,"cardPreviewVersion=1&cardLayoutVersion=2&sparkExcerptVersion=1&cardPage=%d&afterCardRevision=%s",
                 *page,card_revision);
    }
    xSemaphoreGive(cb_lock);
    return due;
}
bool cb_live_resume_oc_locked(const cb_context_t *context,const char *recording,const char *message){
    if(!available||!text_card||worker_busy||cb_record_active||cb_rec_pressed)return false;
    cb_record_ui_resume_oc_locked(context,recording,message);
    reset_card_view_locked(recording,true,false);
    return true;
}
bool cb_live_resume_kanshan_locked(const cb_context_t *context,const char *recording,const char *message){
    if(!available||!text_card||worker_busy||cb_record_active||cb_rec_pressed)return false;
    cb_record_ui_resume_kanshan_locked(context,recording,message);
    reset_card_view_locked(recording,true,false);
    return true;
}
#endif
void cb_live_begin(const cb_record_t *record,const char *turn_id,unsigned segment){cb_live_begin_reading(record,turn_id,segment,NULL);}
void cb_live_begin_reading(const cb_record_t *record,const char *turn_id,unsigned segment,const cb_frozen_reading_t *reading){
    bool continuation=cb_record_ui_snapshot().continuation;
    if(!available)return;
    if(!cb_cloud_enabled()){
        /* LAN still consumes the same native card. It does not allocate a
           streaming session or open a cloud socket merely to show text. */
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        reset_card_view_locked(turn_id,cb_capture_ask(record->context.frame_id),continuation);
        xSemaphoreGive(cb_lock);return;
    }
    for(unsigned i=0;i<2;i++){
        unsigned expected=0;if(!atomic_compare_exchange_strong(&sessions[i].state,&expected,4))continue;
        live_t *s=&sessions[i];if(reading)*s->reading=*reading;else memset(s->reading,0,sizeof(*s->reading));uint8_t *memory=s->queue.memory;cb_live_queue_init(&s->queue,memory);s->queue.clock_ms=cb_now;memset(s->sent_at,0,sizeof(s->sent_at));s->trace_mode=false;s->offline_start=!cb_wifi_ready||!cb_cloud_clock_ready();s->audio_ack=false;s->record=*record;strcpy(s->turn,turn_id);s->segment=segment;s->started=cb_now();s->ended_at=s->network_ready_at=0;s->end_traced=false;s->direct=atomic_load(&direct_supported);s->generation=atomic_fetch_add(&generation,1)+1;
        xSemaphoreTake(cb_lock,portMAX_DELAY);last_error[0]=0;cb_choice_clear(&choice);cJSON_Delete(choice_request);choice_request=NULL;card_revision[0]=0;card_requested_page=-1;drawn_document=false;card_displayed_revision=0;answer_revision=drawn_answer_revision=answer_displayed_revision=0;answer_message[0]=0;capture_text_reset(cb_capture_ask(record->context.frame_id),continuation);s->text_mode=false;s->save_mode=false;preview_revision=published_revision=shown_revision=0;free(preview);preview=NULL;preview_published=0;memset(page_revision,0,sizeof(page_revision));page_first=page_count=page_total=selected_page=selected_revision=0;page_follow=true;preview_dirty=false;preview_id[0]=preview_turn[0]=0;preview_generation=s->generation;preview_started=s->started;strcpy(preview_owner,turn_id);first_preview_seen=first_displayed_seen=drawn_final=text_negotiated=false;final_displayed_revision=0;xSemaphoreGive(cb_lock);
        if(!segment&&s->started>=record->context.monotonic_ms)cb_live_trace(record->id,"begin_delay",s->started-record->context.monotonic_ms,0);
        atomic_store(&first_ready_ms,0);atomic_store(&first_preview_ms,0);atomic_store(&first_displayed_ms,0);atomic_store(&direct_active,s->direct);
        atomic_store(&session_http,0);atomic_store(&session_attempts,0);atomic_store(&session_phase,0);atomic_store(&sent_bytes,0);
        /* Publish only after all immutable session and preview state is ready.
           The worker may already be awake for another session. */
        atomic_store_explicit(&s->state,1,memory_order_release);atomic_store(&producing,(int)i);
        if(worker)xTaskNotifyGive(worker);
        return;
    }
    xSemaphoreTake(cb_lock,portMAX_DELAY);strcpy(preview_owner,turn_id);xSemaphoreGive(cb_lock);
    error("preview_busy");
}
void cb_live_feed(const uint8_t *data,size_t bytes){
    int i=atomic_load(&producing);if(i<0)return;
    /* No lock, heap allocation, socket, flash or waiting in the I2S producer. */
    cb_live_queue_t *queue=&sessions[i].queue;
#ifdef CB_BOARD_V3_NON_TOUCH
    /* The begin notification may run before admission has published PCM.
       Wake once when the first complete packet is visible to the worker. */
    bool first=worker&&!atomic_load_explicit(&queue->head,memory_order_relaxed);
    if(cb_live_queue_push(queue,data,bytes)&&first&&atomic_load_explicit(&queue->head,memory_order_relaxed))
        xTaskNotifyGive(worker);
#else
    (void)cb_live_queue_push(queue,data,bytes);
#endif
}
void cb_live_end(bool cancel){
    int i=atomic_exchange(&producing,-1);if(i<0)return;live_t *s=&sessions[i];s->ended_at=cb_now();cb_live_queue_end(&s->queue,cancel);
    /* Even a failed preview is retired by the worker, which drains its timing
       event without putting USB output on the I2S producer. */
    atomic_store(&s->state,2);
    if(worker)xTaskNotifyGive(worker);
}
static void trace_capture_end(live_t *s){
    if(!s->end_traced&&atomic_load_explicit(&s->queue.ended,memory_order_acquire)){
        s->end_traced=true;cb_live_trace(s->record.id,"capture_end",s->ended_at-s->started,0);
    }
}
static bool successor_waiting(const live_t *s){
    if(cb_record_provisional||cb_record_discard)return false;
    for(unsigned i=0;i<2;i++){
        const live_t *next=&sessions[i];unsigned state=atomic_load_explicit(&next->state,memory_order_acquire);
        if(next!=s&&(state==1||state==2)&&next->generation>s->generation&&!atomic_load(&next->queue.failed))return true;
    }
    return false;
}
/* Whitespace-only snapshots are provider markers, not visible body content.
   UTF-8 validity and glyph coverage are still checked by text_card_update. */
static bool visible_text(const char *text){
    if(!text)return false;
    const unsigned char *p=(const unsigned char *)text;
    while(*p){
        if(*p<=32){p++;continue;}
        if(p[0]==0xc2&&(p[1]==0x85||p[1]==0xa0)){p+=2;continue;}
        if((p[0]==0xe1&&p[1]==0x9a&&p[2]==0x80)||
           (p[0]==0xe2&&p[1]==0x80&&((p[2]>=0x80&&p[2]<=0x8b)||p[2]==0xa8||p[2]==0xa9||p[2]==0xaf))||
           (p[0]==0xe2&&p[1]==0x81&&p[2]==0x9f)||
           (p[0]==0xe3&&p[1]==0x80&&p[2]==0x80)||
           (p[0]==0xef&&p[1]==0xbb&&p[2]==0xbf)){p+=3;continue;}
        return true;
    }
    return false;
}
static bool current(const live_t *s){
    cb_record_ui_t ui=cb_record_ui_snapshot();return ui.follow&&!cb_record_discard&&!cb_record_provisional&&!strcmp(ui.id,s->turn)&&ui.phase>=CB_UI_RECORDING&&ui.phase<CB_UI_FAILED&&s->generation==atomic_load(&generation);
}
static void preview_event(live_t *s,const cJSON *j){
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"recordingId"));
    const char *data=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"frame"));
    const char *hash=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"sha256"));
    double revision=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"revision"));
    const char *encoding=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"frameEncoding"));
    bool packed=encoding&&!strcmp(encoding,"rle-v1");
    if((encoding&&!packed)||!id||strcmp(id,s->record.id)||!data||(!packed&&strlen(data)!=69708)||(packed&&(!strlen(data)||strlen(data)>69708||strlen(data)%4))||!cb_hash_valid(hash)||revision<1||revision>UINT32_MAX||revision!=(unsigned)revision||!current(s))return;
    unsigned index=0,first=0,count=1,total=1;
    const cJSON *page=cJSON_GetObjectItemCaseSensitive(j,"pageIndex");
    if(page){
        double values[]={page->valuedouble,cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"firstPage")),cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"pageCount")),cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"totalPages"))};
        for(unsigned n=0;n<4;n++)if(!(values[n]>=0&&values[n]<=20000&&values[n]==(unsigned)values[n]))return;
        index=(unsigned)values[0];first=(unsigned)values[1];count=(unsigned)values[2];total=(unsigned)values[3];
        if(!cJSON_IsNumber(page)||count<1||count>PREVIEW_PAGES||first+count!=total||index<first||index>=total)return;
    }
    uint8_t *frame=malloc(CB_FRAME_WIRE_BYTES);if(!frame)return;size_t size=0;uint8_t digest[32];char got[65];
    bool ok=mbedtls_base64_decode(frame,CB_FRAME_WIRE_BYTES,&size,(const unsigned char *)data,strlen(data))==0;
    if(ok&&packed){uint8_t *raw=malloc(CB_FRAME_WIRE_BYTES);ok=raw&&cb_bitmap_rle(raw,CB_FRAME_WIRE_BYTES,frame,size);if(ok){memcpy(frame,raw,CB_FRAME_WIRE_BYTES);size=CB_FRAME_WIRE_BYTES;}free(raw);}
    ok=ok&&size==CB_FRAME_WIRE_BYTES&&!memcmp(frame,"CTF2",4)&&((uint32_t)frame[4]|((uint32_t)frame[5]<<8)|((uint32_t)frame[6]<<16)|((uint32_t)frame[7]<<24))==(uint32_t)revision&&mbedtls_sha256(frame+8,CB_FRAME_BYTES,digest,0)==0;
    if(ok){for(unsigned i=0;i<32;i++)snprintf(got+2*i,3,"%02x",digest[i]);ok=!strcmp(got,hash);}
    if(ok&&current(s)){
        /* Only the live worker handles bitmap frames; display accesses hold cb_lock.
         * Text mode needs no 9-page compatibility bitmap cache. */
        xSemaphoreTake(cb_lock,portMAX_DELAY);bool need_pixels=!preview&&s->generation==preview_generation;xSemaphoreGive(cb_lock);
        uint8_t *pixels=need_pixels?heap_caps_malloc((PREVIEW_PAGES+1)*CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT):NULL;
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(!preview&&s->generation==preview_generation){preview=pixels;pixels=NULL;}
        unsigned slot=index%PREVIEW_PAGES;
        if(preview&&s->generation==preview_generation&&(unsigned)revision>=preview_revision&&(page_index[slot]!=index||(unsigned)revision>page_revision[slot])){
            memcpy(preview+slot*CB_FRAME_BYTES,frame+8,CB_FRAME_BYTES);page_index[slot]=index;page_revision[slot]=(unsigned)revision;
            page_first=first;page_count=count;page_total=total;
            if(page_follow)selected_page=total-1;
            // If bounded history advances past the visible page, retain that
            // page's pixels until the reader explicitly navigates again.
            strcpy(preview_id,id);strcpy(preview_turn,s->turn);preview_revision=(unsigned)revision;
            if(index==selected_page){memcpy(preview+PREVIEW_PAGES*CB_FRAME_BYTES,frame+8,CB_FRAME_BYTES);selected_revision=(unsigned)revision;preview_dirty=true;}
            if(!first_preview_seen){first_preview_seen=true;atomic_store(&first_preview_ms,(unsigned)(cb_now()-s->started));cb_live_trace(s->record.id,"first_preview",cb_now()-s->started,(unsigned)revision);}
        }
        xSemaphoreGive(cb_lock);free(pixels);
    }
    free(frame);
}

static void text_event(live_t *s,const cJSON *j,const char *type){
 const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"recordingId"));
 const char *font=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"font"));
 if(!text_card||!s->text_mode||!id||strcmp(id,s->record.id)||!font||strcmp(font,"mono24-v1"))return;
 const bool foreground=current(s);
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
 const cb_context_t *context=&s->record.context;
 const bool spark=!s->segment&&!strcmp(s->turn,id)&&!strcmp(context->kind,"inspiration")&&
     !context->thread_id[0]&&!context->reply_id[0]&&(!s->reading||!s->reading->book_id[0])&&
     (!context->frame_id[0]||cb_zhihu_annotation_id(context->frame_id))&&
     !cb_record_discard&&!cb_record_provisional&&s->generation==atomic_load(&generation);
 bool persist=false;
 if(!foreground&&!spark)return;
#else
 if(!foreground)return;
#endif
 uint8_t *raw=NULL;size_t size=0;
 if(!strcmp(type,"text_glyphs")){
  const char *data=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"data"));
  if(!data||!strlen(data)||strlen(data)>13144||strlen(data)%4)return;
  raw=malloc(128*77);if(!raw)return;
  if(mbedtls_base64_decode(raw,128*77,&size,(const unsigned char *)data,strlen(data))){free(raw);return;}
 }
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool ok=false;
 if(s->generation==preview_generation){
  if(raw)ok=cb_text_card_glyphs(text_card,raw,size);
  else if(!strcmp(type,"text_context"))ok=cb_text_card_context(text_card,cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"title")),cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"precedingText")));
  else {
   double revision=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"revision")),omitted=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"omittedChars"));const cJSON *final=cJSON_GetObjectItemCaseSensitive(j,"final");
   const char *text=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"text"));
   /* An empty final must not erase a real partial already on the canvas. */
   if(visible_text(text)&&revision>=1&&revision<=UINT32_MAX&&revision==(unsigned)revision&&omitted>=0&&omitted<=10000&&omitted==(unsigned)omitted&&cJSON_IsBool(final))ok=cb_text_card_update(text_card,text,(unsigned)revision,(unsigned)omitted,cJSON_IsTrue(final));
   if(ok){
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
    if(spark&&!text_card->ask)persist=remember_spark_excerpt_locked(id,s->record.owner);
#endif
   }
   if(ok&&foreground){
    strcpy(preview_id,id);strcpy(preview_turn,s->turn);preview_revision=selected_revision=text_card->revision;selected_page=text_card->page;page_total=text_card->pages;page_follow=text_card->follow;preview_dirty=true;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!s->segment&&!strcmp(s->turn,id)&&cb_network_spark_owner_locked(s->record.owner)){
        strcpy(spark_text_owner,s->record.owner);spark_text_generation=s->generation;
    }
#endif
    if(!first_preview_seen){first_preview_seen=true;atomic_store(&first_preview_ms,(unsigned)(cb_now()-s->started));cb_live_trace(s->record.id,"first_text",cb_now()-s->started,text_card->revision);}
    if(text_card->final)cb_live_trace(s->record.id,"final_text",cb_now()-s->started,text_card->revision);
   }
  }
 }
 xSemaphoreGive(cb_lock);free(raw);
 if(ok&&foreground)cb_live_preview_poll();
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
 if(persist&&xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
     cb_live_spark_persist_locked(s->record.owner,id);
     xSemaphoreGive(cb_fs_lock);
 }
#endif
 /* Rejected/late snapshots preserve the last valid frame and original audio. */
}

/* Read fragmented TCP payloads and WS continuation frames into one bounded
 * message. Ping/pong are handled by the IDF transport. No ticket is logged. */
static void trace_server(live_t *s,const cJSON *event){
 const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event,"recordingId"));
 const char *stage=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event,"stage"));
 if(!s->trace_mode||!id||strcmp(id,s->record.id)||!stage)return;
 const char *stages[]={"packet","first_asr_text","text_sent","finish_received","audio_durable","asr_final"};bool known=false;
 for(unsigned i=0;i<6;i++){if(!strcmp(stage,stages[i]))known=true;}if(!known)return;
 cJSON *out=cJSON_CreateObject();if(!out)return;cJSON_AddNumberToObject(out,"v",1);cJSON_AddStringToObject(out,"kind","server");cJSON_AddStringToObject(out,"recordingId",id);cJSON_AddStringToObject(out,"stage",stage);cJSON_AddNumberToObject(out,"uptimeMs",cb_now());
 const char *keys[]={"serverElapsedMs","serverReceivedMs","sequence","bytes","decodeUs","providerSendMs","dispatchMs","revision","textBytes","sendMs","audioBytes","packets","saveMs","finishMs"};
 for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++){const cJSON *v=cJSON_GetObjectItemCaseSensitive(event,keys[i]);if(cJSON_IsNumber(v)&&v->valuedouble>=0&&v->valuedouble<100000000)cJSON_AddNumberToObject(out,keys[i],v->valuedouble);}
 char *wire=cJSON_PrintUnformatted(out);if(wire){printf("CB_METRIC %s\n",wire);free(wire);}cJSON_Delete(out);
}
static int read_event_wait(esp_transport_handle_t ws,incoming_t *in,live_t *s,bool *ready,bool *finished,unsigned wait_ms){
    int polled=esp_transport_poll_read(ws,wait_ms?2:0);if(polled<0){atomic_store(&read_result,polled);return read_failed(F_READ_POLL);}if(!polled)return 0;
    if(in->used>=76000)return read_failed(F_READ_FRAME);
    /* Bound receive work so a 70 KB preview cannot hold up outgoing PCM. */
    int capacity=(int)(76000-in->used);if(capacity>4096)capacity=4096;
    int n=esp_transport_read(ws,in->data+in->used,capacity,(int)wait_ms);
    atomic_store(&read_result,n);
    if(n<0)return read_failed(F_READ_TRANSPORT);
    if(!n)return 0;
    if(!in->started&&!in->used)in->first_byte=cb_now();
    atomic_fetch_add(&received_bytes,(unsigned)n);
    int opcode=esp_transport_ws_get_read_opcode(ws)&0x0f;
    if(!in->remaining){
        int payload=esp_transport_ws_get_read_payload_len(ws);if(payload<0||(size_t)payload>76000-in->used)return read_failed(F_READ_FRAME);
        if(opcode==WS_TRANSPORT_OPCODES_CLOSE)return read_failed(F_READ_FRAME);
        if(opcode!=WS_TRANSPORT_OPCODES_TEXT&&opcode!=WS_TRANSPORT_OPCODES_CONT)return read_failed(F_READ_FRAME);
        if((!in->started&&opcode!=WS_TRANSPORT_OPCODES_TEXT)||(in->started&&opcode!=WS_TRANSPORT_OPCODES_CONT))return read_failed(F_READ_FRAME);
        in->remaining=payload;in->fin=esp_transport_ws_get_fin_flag(ws);in->started=true;
    }
    if(n>in->remaining)return read_failed(F_READ_FRAME);
    in->remaining-=n;in->used+=(size_t)n;
    if(in->remaining||!in->fin)return 0;
    uint64_t decode_start=cb_now();size_t wire_bytes=in->used;in->data[in->used]=0;cJSON *j=cJSON_ParseWithLength(in->data,in->used);in->used=0;in->started=false;
    if(!j)return read_failed(F_READ_JSON);
    const char *type=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"type"));int result=0;
    if(type&&!strcmp(type,"status_reply")){
        const cJSON *seq=cJSON_GetObjectItemCaseSensitive(j,"seq");
        cJSON *reply=cJSON_GetObjectItemCaseSensitive(j,"result");
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(idle_pending_seq&&cJSON_IsNumber(seq)&&seq->valuedouble==(double)idle_pending_seq&&
           cJSON_IsObject(reply)&&!idle_reply&&cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(reply,"ok"))){
            idle_reply=cJSON_DetachItemFromObjectCaseSensitive(j,"result");
            atomic_fetch_add(&idle_status_receipts,1);
            if(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,"refresh"))){
                const cJSON *head=cJSON_GetObjectItemCaseSensitive(j,"eventCursor");
                if(!head||(cJSON_IsNumber(head)&&head->valuedouble>=0&&head->valuedouble<=9007199254740991.0&&head->valuedouble==(uint64_t)head->valuedouble)){
                    cb_cloud_events_refresh_head(head?(uint64_t)head->valuedouble:0);
                    cb_record_ui_t ui=cb_record_ui_snapshot_locked();
                    if(!cb_record_ui_conversation(&ui)||cb_cloud_ui_pending())connection_yield=true;
                }
            }
        }
        xSemaphoreGive(cb_lock);cJSON_Delete(j);return 0;
    }
    if(!s){cJSON_Delete(j);return read_failed(F_READ_FRAME);}
    if(type&&!strcmp(type,"ready")){
        const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"sessionId"));
        const char *recording=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"recordingId"));
        bool valid=cb_id_valid(id)&&(s->direct?(recording&&!strcmp(recording,s->record.id)):!strcmp(id,s->session_id));
        if(valid){
            s->trace_mode=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"latencyTraceVersion"))==1;
            s->save_mode=atomic_load(&save_supported)&&cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"realtimeSaveVersion"))==1;
            s->text_mode=text_card&&atomic_load(&text_supported)&&cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"textPreviewVersion"))==1;
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            if(s->generation==preview_generation){cb_record_ui_thread_locked(s->turn,cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"threadId")));atomic_store(&text_active,s->text_mode);text_negotiated=true;if(!*ready)atomic_store(&first_ready_ms,(unsigned)(cb_now()-s->started));}
            xSemaphoreGive(cb_lock);
            strcpy(s->session_id,id);if(!*ready)cb_live_trace(s->record.id,"ready",cb_now()-s->started,0);*ready=true;
        }else result=read_failed(F_READY_ID);
    }
    else if(type&&!strcmp(type,"latency")){trace_server(s,j);}
    else if(type&&!strcmp(type,"ack")){
        double seq=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"sequence"));
        if(s->trace_mode&&seq>=0&&seq<=300&&seq==(unsigned)seq){unsigned n=(unsigned)seq,slot=n%CB_LIVE_QUEUE_SLOTS;
            if((n==0||n%5==0)&&s->sent_at[slot].at&&s->sent_at[slot].seq==n){
                double received=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"serverReceivedMs")),acked=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"serverAckMs"));
                printf("CB_METRIC {\"v\":1,\"kind\":\"packet\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"event\":\"ack\",\"sequence\":%u,\"roundTripMs\":%u,\"serverProcessingMs\":%.3f}\n",(unsigned long long)cb_now(),s->record.id,n,(unsigned)((uint32_t)cb_now()-s->sent_at[slot].at),received>=0&&acked>=received?acked-received:-1.0);
            }
        }
    }
    else if(type&&!strcmp(type,"audio_saved")&&s->save_mode){if(live_save_receipt(s->record.id,j)){s->audio_ack=true;cb_live_trace(s->record.id,"audio_saved",cb_now()-s->started,0);cb_network_upload_wake();}}
    else if(type&&!strcmp(type,"finished")){const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"recordingId"));if(id&&!strcmp(id,s->record.id))*finished=true;else result=read_failed(F_READY_ID);}
    else if(type&&!strcmp(type,"error")){session_error(s,"provider_preview_failed");result=read_failed(F_PROVIDER);}
    else if(type&&!strcmp(type,"preview")&&!s->text_mode)preview_event(s,j);
    else if(type&&(!strcmp(type,"text_glyphs")||!strcmp(type,"text_context")||!strcmp(type,"text_preview")))text_event(s,j,type);
    if(type&&!strcmp(type,"text_preview")){
        unsigned rev=(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"revision"));
        printf("CB_METRIC {\"v\":1,\"kind\":\"text\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"revision\":%u,\"bytes\":%u,\"receiveFrameMs\":%llu,\"decodeApplyMs\":%llu}\n",(unsigned long long)cb_now(),s->record.id,rev,(unsigned)wire_bytes,(unsigned long long)(decode_start-in->first_byte),(unsigned long long)(cb_now()-decode_start));
    }
    /* Transcript/ACK timings never mutate saved audio or messages. */
    cJSON_Delete(j);return result;
}
static void service_parked_status(void){
    if(!parked_ws||!socket_status_mode||!idle_status_outstanding||confirmed_capture_waiting())return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    char *wire=idle_request;idle_request=NULL;
    xSemaphoreGive(cb_lock);
    if(wire){
        cb_ws_write_stats_t stats;
        int sent=cb_ws_write_all(parked_tls,WS_TRANSPORT_OPCODES_TEXT,wire,strlen(wire),500,0,&stats);
        bool ok=sent==(int)strlen(wire);free(wire);
        if(!ok){parked_close();return;}
    }
    int available_bytes=esp_transport_poll_read(parked_ws,0);
    if(available_bytes<0){parked_close();return;}
    if(!available_bytes)return;
    if(!idle_input.data)idle_input.data=malloc(76001);
    if(!idle_input.data||read_event_wait(parked_ws,&idle_input,NULL,NULL,NULL,100)<0)parked_close();
}
static bool ws_path(const char *value){
    const char *prefix="/api/cloud/device/realtime/ws?ticket=";
    if(!value||strncmp(value,prefix,strlen(prefix))||strlen(value)>400)return false;
    for(const char *p=value+strlen(prefix);*p;p++)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='-'||*p=='_'))return false;
    return value[strlen(prefix)]!=0;
}
enum { LIVE_CONNECT_BUDGET_MS=20000 };
static bool connect_cancelled(void *context){
    const live_t *s=context;
    return atomic_load(&s->queue.failed)||!cb_wifi_ready||cb_reconfiguring||cb_power_shutting_down()||cb_pm_standby_pending();
}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool following_foreground_spark(const live_t *s){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool following=s->generation==atomic_load(&generation)&&cb_record_ui_foreground_spark_locked(s->turn);
    xSemaphoreGive(cb_lock);
    return following;
}
#endif
static void run(live_t *s){
    s->deferred=false;
    if(radio_paused){s->deferred=true;return;}
    /* Capability discovery can finish after the key edge while PCM queues.
       Choose the transport now, not from the stale pre-Wi-Fi snapshot. */
    s->direct=atomic_load(&direct_supported);atomic_store(&direct_active,s->direct);
    atomic_store(&reused_connection,false);atomic_store(&connect_attempts,0);atomic_store(&tls_connect_ms,0);atomic_store(&upgrade_ms,0);atomic_store(&transport_queue_ms,0);
    atomic_store(&parent_connect_result,0);atomic_store(&parent_read_result,0);atomic_store(&parent_write_result,0);atomic_store(&parent_retries,0);atomic_store(&connect_result,0);atomic_store(&upgrade_http,0);atomic_store(&connect_ms,0);atomic_store(&connect_esp_error,0);atomic_store(&connect_tls_error,0);atomic_store(&connect_tls_flags,0);atomic_store(&connect_socket_error,0);
    atomic_store(&write_errno,0);atomic_store(&io_internal_free,0);atomic_store(&failure_stage,0);atomic_store(&read_result,0);atomic_store(&write_result,0);atomic_store(&write_retries,0);atomic_store(&partial_writes,0);
    atomic_store(&sent_bytes,0);atomic_store(&receive_ms,0);atomic_store(&send_ms,0);atomic_store(&received_bytes,0);no_delay=false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);if(s->generation==preview_generation)last_error[0]=0;xSemaphoreGive(cb_lock);
    if(atomic_load(&asr_missing)){session_error(s,"provider_not_configured");return;}
    cJSON *body=cJSON_CreateObject();if(atomic_load(&capture_intent_supported))cJSON_AddStringToObject(body,"captureIntent",cb_capture_ask(s->record.context.frame_id)?"ask":"note");cJSON_AddNumberToObject(body,"latencyTraceVersion",1);if(atomic_load(&save_supported))cJSON_AddNumberToObject(body,"realtimeSaveVersion",1);if(text_card&&atomic_load(&text_supported))cJSON_AddNumberToObject(body,"textPreviewVersion",1);cJSON_AddNumberToObject(body,"previewPagesVersion",1);cJSON_AddStringToObject(body,"previewEncoding","rle-v1");cJSON_AddStringToObject(body,"recordingId",s->record.id);cJSON_AddStringToObject(body,"turnId",s->turn);cJSON_AddNumberToObject(body,"segmentIndex",s->segment);
    if(s->record.created_at[0])cJSON_AddStringToObject(body,"createdAt",s->record.created_at);
    if(!strncmp(s->record.context.revision,"msq_",4)){
        char token[53];memcpy(token,s->record.context.revision,52);token[52]=0;cJSON_AddStringToObject(body,"mindShellQuestionToken",token);
        if(strlen(s->record.context.revision)==61&&s->record.context.revision[52]=='~')cJSON_AddNumberToObject(body,"mindShellSelectionMask",strtoul(s->record.context.revision+53,NULL,16));
    }
    if(!strncmp(s->record.context.revision,"vtq_",4))cJSON_AddStringToObject(body,"taskQuestionToken",s->record.context.revision);
    if(!s->record.context.thread_id[0]&&(!strcmp(s->record.context.frame_id,"spark-append")||cb_capture_ask(s->record.context.frame_id))&&cb_id_valid(s->record.context.revision)&&strncmp(s->record.context.revision,"msq_",4)&&strncmp(s->record.context.revision,"vtq_",4))cJSON_AddStringToObject(body,"appendRecordingId",s->record.context.revision);
    if(s->record.context.thread_id[0])cJSON_AddStringToObject(body,"threadId",s->record.context.thread_id);
    cJSON *context=cJSON_AddObjectToObject(body,"context");cJSON_AddStringToObject(context,"deviceId",cb_cloud_config()->device_id);cJSON_AddStringToObject(context,"bootId",cb_boot_id);
    if(s->record.context.thread_id[0])cJSON_AddStringToObject(context,"threadId",s->record.context.thread_id);
    if(s->record.context.reply_id[0])cJSON_AddStringToObject(context,"messageId",s->record.context.reply_id);
    cJSON *reading=cb_reading_json(s->reading,false);if(reading)cJSON_AddItemToObject(context,"reading",reading);
    char target[420],bearer[96]={0};char *start_packet=NULL;
    if(s->direct){
        cJSON *envelope=cJSON_CreateObject();cJSON_AddStringToObject(envelope,"type","start");cJSON_AddItemToObject(envelope,"input",body);
        start_packet=cJSON_PrintUnformatted(envelope);cJSON_Delete(envelope);
        if(!start_packet||strlen(start_packet)>16384){free(start_packet);session_error(s,"preview_start_invalid");return;}
        strcpy(target,atomic_load(&persistent_supported)?persistent_path(atomic_load(&idle_status_advertised)):"/api/cloud/device/realtime/direct");
        snprintf(bearer,sizeof(bearer),"Bearer %s",cb_cloud_config()->token);
        s->session_id[0]=0;atomic_store(&session_attempts,1);atomic_store(&session_http,0);
    }else{
        atomic_store(&session_phase,1);
        int status=-1;cJSON *ticket=NULL;
        for(unsigned attempt=1;attempt<=2;attempt++){
            atomic_store(&session_attempts,attempt);
            ticket=cb_cloud_request(HTTP_METHOD_POST,"/realtime/sessions",body,8192,&status);
            atomic_store(&session_http,status);
            if(radio_paused){cJSON_Delete(ticket);cJSON_Delete(body);s->deferred=true;return;}
            if(status>=0||attempt==2||atomic_load(&s->queue.failed))break;
            cJSON_Delete(ticket);ticket=NULL;vTaskDelay(pdMS_TO_TICKS(200));
        }
        cJSON_Delete(body);
        const char *path=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ticket,"wsPath"));
        const char *sid=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ticket,"id"));
        if(status!=200||!ws_path(path)||!cb_id_valid(sid)){
            const char *code=status<0?"preview_session_transport":status==401||status==403?"preview_unauthorized":status==429?"preview_quota_or_busy":"preview_session_unavailable";
            cJSON_Delete(ticket);session_error(s,code);return;
        }
        strcpy(target,path);strcpy(s->session_id,sid);cJSON_Delete(ticket);
    }
    atomic_store(&session_phase,2);
    bool reuse_ws=s->direct&&atomic_load(&persistent_supported)&&parked_valid();
    if(parked_ws&&!reuse_ws)parked_close();
    atomic_store(&websocket_reused,reuse_ws);
    unsigned connection_turns=reuse_ws?parked_turns:0;
    uint64_t queue_started=cb_now();
    if(!reuse_ws&&!cb_cloud_tls_acquire(6000)){free(start_packet);memset(bearer,0,sizeof(bearer));if(radio_paused)s->deferred=true;else session_error(s,"preview_transport_busy");return;}
    if(!reuse_ws&&radio_paused){cb_cloud_tls_release();free(start_packet);memset(bearer,0,sizeof(bearer));s->deferred=true;return;}
    atomic_store(&transport_queue_ms,(unsigned)(cb_now()-queue_started));
    esp_transport_handle_t tls=reuse_ws?parked_tls:cb_cloud_tls_reusable()?cb_tls_session_borrow():cb_tls_session_get(cb_cloud_config()->base_url,cb_now()),ws=reuse_ws?parked_ws:NULL,parent=reuse_ws?parked_parent:NULL;incoming_t in={0};bool ready=false,finished=false,sent_finish=false,success=false,preempted=false;
    if(reuse_ws){in=idle_input;memset(&idle_input,0,sizeof(idle_input));idle_status_parked=false;
        parked_tls=parked_ws=parked_parent=NULL;atomic_store(&connection_parked,false);atomic_store(&connect_ms,0);atomic_store(&tls_connect_ms,0);atomic_store(&upgrade_ms,0);atomic_store(&connect_attempts,0);atomic_store(&reused_connection,true);goto connection_ready;}
    socket_status_mode=strstr(target,"&idleStatus=1")!=NULL;
    if(!tls)goto done;
    char host[CB_CLOUD_ORIGIN_BYTES];unsigned port;if(!cb_cloud_origin(cb_cloud_config()->base_url,host,&port))goto done;
    parent=cb_tls_upgrade_parent(tls,host,(int)port,cb_cloud_tls_reusable());if(!parent)goto done;
    atomic_store(&session_phase,3);uint64_t connect_started=cb_now();int connected=-1;unsigned tls_elapsed=0;
    /* One budget covers this turn's preparation overlap, candidate addresses,
       TLS and all Upgrade fragments. Audio continues into the local writer. */
    unsigned connect_budget=LIVE_CONNECT_BUDGET_MS;
    if(prepare_ended_at>=s->started&&prepare_ended_at<=cb_now()&&cb_now()-prepare_ended_at<2000){
        uint64_t overlap=prepare_ended_at-(prepare_began_at>s->started?prepare_began_at:s->started);
        connect_budget=overlap<LIVE_CONNECT_BUDGET_MS?LIVE_CONNECT_BUDGET_MS-(unsigned)overlap:0;
    }
    for(unsigned attempt=1;attempt<=2;attempt++){
        ws=esp_transport_ws_init(parent);if(!ws)goto done;
        esp_transport_ws_config_t config={.ws_path=target,.auth=s->direct?bearer:NULL,.propagate_control_frames=false};if(esp_transport_ws_set_config(ws,&config)!=ESP_OK)goto done;
        uint64_t now=cb_now(),deadline=connect_started+connect_budget;
        if(now>=deadline||connect_cancelled(s))break;
        atomic_store(&connect_attempts,attempt);
        cb_tls_upgrade_window(parent,deadline,connect_cancelled,s);
        connected=esp_transport_connect(ws,host,(int)port,(int)(deadline-now));
        cb_tls_upgrade_window(parent,0,NULL,NULL);
        atomic_store(&upgrade_http,esp_transport_ws_get_upgrade_request_status(ws));
        bool reused=cb_tls_upgrade_reused(parent);
        if(connected>=0&&atomic_load(&upgrade_http)==101){atomic_store(&reused_connection,reused);break;}
        if(attempt==2||atomic_load(&upgrade_http)==401||atomic_load(&upgrade_http)==403||atomic_load(&s->queue.failed)||cb_now()-connect_started>=connect_budget)break;
        /* Before start/audio only: one fresh, certificate-verified retry within
           the shared capture budget, including failed cold handshakes. */
        tls_elapsed+=cb_tls_upgrade_connect_ms(parent);
        esp_transport_close(ws);esp_transport_destroy(ws);ws=NULL;esp_transport_destroy(parent);parent=NULL;
        cb_cloud_tls_discard_http();cb_tls_session_failed();tls=cb_tls_session_get(cb_cloud_config()->base_url,cb_now());if(!tls)goto done;
        parent=cb_tls_upgrade_parent(tls,host,(int)port,false);if(!parent)goto done;

    }
    atomic_store(&connect_ms,(unsigned)(cb_now()-connect_started));atomic_store(&connect_result,connected);atomic_store(&tls_connect_ms,tls_elapsed+cb_tls_upgrade_connect_ms(parent));atomic_store(&upgrade_ms,atomic_load(&connect_ms)-atomic_load(&tls_connect_ms));
    if(connected<0||atomic_load(&upgrade_http)!=101){
#ifdef ESP_PLATFORM
        esp_tls_error_handle_t failure=esp_transport_get_error_handle(cb_tls_session_raw());
        int code=0,flags=0,socket_error=0;
        if(failure){
            esp_tls_get_and_clear_error_type(failure,ESP_TLS_ERR_TYPE_SYSTEM,&socket_error);
            atomic_store(&connect_esp_error,esp_tls_get_and_clear_last_error(failure,&code,&flags));
            atomic_store(&connect_tls_error,code);atomic_store(&connect_tls_flags,flags);atomic_store(&connect_socket_error,socket_error);
        }
#endif
        session_error(s,atomic_load(&upgrade_http)==401||atomic_load(&upgrade_http)==403?"preview_upgrade_unauthorized":atomic_load(&upgrade_http)>0?"preview_upgrade_failed":"preview_tls_connect_failed");goto done;
    }
connection_ready:
    cb_live_trace(s->record.id,reuse_ws?"connection_reused":"connection_opened",cb_now()-s->started,0);
    #ifdef ESP_PLATFORM
    /* WS writes header and audio separately; Nagle can delay every 200 ms chunk
       behind a tunnel RTT. This does not change TLS validation or receipts. */
    int fd=esp_transport_get_socket(cb_tls_session_raw()),one=1;
    if(fd>=0)no_delay=setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one))==0;
#endif
    if(start_packet&&!send_frame(tls,WS_TRANSPORT_OPCODES_TEXT,start_packet,strlen(start_packet),F_WRITE_START,LIVE_CONTROL_WRITE_MS))goto done;
    free(start_packet);start_packet=NULL;
    atomic_store(&session_phase,4);
    if(!in.data)in.data=malloc(76001);
    if(!in.data)goto done;
    uint64_t deadline=cb_now()+10000,finish_deadline=0,handoff_deadline=0,raw_deadline=0;
#ifdef CB_BOARD_V3_NON_TOUCH
    uint32_t audio_write_deadline=0;
#endif
    while(!finished&&!cb_power_shutting_down()&&!cb_reconfiguring&&cb_wifi_ready){
        trace_capture_end(s);
        /* Observe end before checking the queue: the producer publishes its
           last partial packet before releasing ended. An earlier empty peek
           cannot establish that every sample has been sent. */
        const bool capture_ended=atomic_load_explicit(&s->queue.ended,memory_order_acquire);
        if(atomic_load(&s->queue.failed)){session_error(s,"preview_queue_interrupted");break;}
        bool handoff=sent_finish&&successor_waiting(s);
        if(handoff&&!handoff_deadline)handoff_deadline=cb_now()+1500;
        if(!handoff)handoff_deadline=0;
        if(handoff&&cb_now()>=handoff_deadline){preempted=true;break;}
        /* A confirmed successor has only a bounded PCM backlog. During this
           grace period consume immediately available final bytes only. A
           partial WS frame may be abandoned by closing this old socket; it
           must never spend a fresh 3 s read budget ahead of the successor. */
        bool short_read=false;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_WS_INCREMENTAL_READ)
        short_read=ready&&!sent_finish;
#endif
        uint64_t before=cb_now();
        int received=read_event_wait(ws,&in,s,&ready,&finished,handoff?0:short_read?25:3000);
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_WS_INCREMENTAL_READ)
        for(unsigned extra=0;short_read&&!handoff&&received>=0&&!finished&&!in.started&&
            extra<6&&cb_now()-before<25&&esp_transport_poll_read(ws,0)>0;extra++)
            received=read_event_wait(ws,&in,s,&ready,&finished,0);
#endif
        atomic_fetch_add(&receive_ms,(unsigned)(cb_now()-before));if(received<0){preempted=handoff;break;}
        if(!ready){if(cb_now()>deadline){atomic_store(&failure_stage,F_READY_TIMEOUT);break;}if(!(s->direct&&atomic_load(&persistent_supported))){vTaskDelay(pdMS_TO_TICKS(1));continue;}}
#ifdef CB_BOARD_V3_NON_TOUCH
        /* A cold provider may still be opening. One optimistic packet is
           enough to overlap that setup without stalling the return path. */
        if(!ready&&atomic_load(&sent_bytes)){vTaskDelay(1);continue;}
#endif
        atomic_store(&session_phase,sent_finish?6:5);
        size_t size=0;const uint8_t *packet=cb_live_queue_peek(&s->queue,&size);bool write_failed=false;
        /* V3 gives incoming text a turn between complete WebSocket frames. */
#ifdef CB_BOARD_V3_NON_TOUCH
        const unsigned max_burst=1;
#else
        const unsigned max_burst=4;
#endif
        for(unsigned burst=0;packet&&burst<max_burst;burst++){
            unsigned write_budget=LIVE_CONTROL_WRITE_MS;
#ifdef CB_BOARD_V3_NON_TOUCH
            uint32_t now=(uint32_t)cb_now();
            if(!audio_write_deadline)audio_write_deadline=now+LIVE_AUDIO_WRITE_MS;
            int32_t remaining=(int32_t)(audio_write_deadline-now);
            int writable=esp_transport_poll_write(tls,0);
            if(!writable&&remaining>0)break;
            if(writable<0||remaining<=0){
                atomic_store(&write_result,writable<0?writable:0);
                atomic_store(&failure_stage,F_WRITE_AUDIO);
                write_failed=true;
                break;
            }
            write_budget=(unsigned)remaining;
            audio_write_deadline=0;
#endif
            before=cb_now();unsigned seq=atomic_load(&s->queue.tail),slot=seq%CB_LIVE_QUEUE_SLOTS;s->sent_at[slot].at=(uint32_t)before;s->sent_at[slot].seq=seq;
            bool sent=send_frame(tls,WS_TRANSPORT_OPCODES_BINARY,packet,size,F_WRITE_AUDIO,write_budget);atomic_fetch_add(&send_ms,(unsigned)(cb_now()-before));
            if(!sent){write_failed=true;break;}
            if(s->trace_mode&&(seq==0||seq%5==0))printf("CB_METRIC {\"v\":1,\"kind\":\"packet\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"event\":\"sent\",\"sequence\":%u,\"bytes\":%u,\"queueMs\":%u,\"sendMs\":%llu}\n",(unsigned long long)cb_now(),s->record.id,seq,(unsigned)size-8,(unsigned)((uint32_t)before-s->queue.queued_ms[slot]),(unsigned long long)(cb_now()-before));
            atomic_fetch_add(&sent_bytes,(unsigned)size-8);cb_live_queue_consume(&s->queue);packet=cb_live_queue_peek(&s->queue,&size);
#ifdef CB_BOARD_V3_NON_TOUCH
            if(!ready)break;
#endif
            /* Return text/receipts immediately when readable, even mid-backlog. */
            if(esp_transport_poll_read(ws,0)>0)break;
        }
        if(write_failed)break;
        if(ready&&!packet&&capture_ended&&!sent_finish){
            char *durable=s->save_mode?live_save_packet(s->record.id):NULL;
            if(s->save_mode&&!durable&&cb_now()-s->ended_at<2000){vTaskDelay(pdMS_TO_TICKS(1));continue;}
            const char *end=durable?durable:"{\"type\":\"finish\"}";
            bool with_save=durable!=NULL;
            bool sent=send_frame(tls,WS_TRANSPORT_OPCODES_TEXT,end,strlen(end),F_WRITE_FINISH,LIVE_CONTROL_WRITE_MS);free(durable);if(!sent)break;sent_finish=true;finish_deadline=cb_now()+35000;raw_deadline=cb_now()+1500;cb_live_trace(s->record.id,"finish_sent",cb_now()-s->started,with_save);if(successor_waiting(s))handoff_deadline=cb_now()+1500;}
        /* An offline-start take that recovered mid-sentence gets a chance to
           finish on this socket. Give raw delivery the shared TLS channel if
           the service has the end of speech but cannot confirm the audio. */
        if(sent_finish&&s->offline_start&&!s->audio_ack&&cb_pending&&cb_now()>=raw_deadline){
#ifdef CB_BOARD_V3_NON_TOUCH
            /* Backlog cannot cancel the exact Spark the user is still following.
               Recheck focus at a bounded rate until the normal finish deadline. */
            if(following_foreground_spark(s))raw_deadline=cb_now()+250;
            else
#endif
            {cb_live_trace(s->record.id,"raw_upload_handoff",cb_now()-s->started,0);preempted=true;break;}
        }
        if(sent_finish&&cb_now()>finish_deadline){atomic_store(&failure_stage,F_FINISH_TIMEOUT);break;}
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    success=finished&&sent_finish;
    /* Closing cancels the preview. Never append a cancel to a partial WS frame. */
done:
    trace_capture_end(s);
    if(preempted)atomic_store(&failure_stage,F_NONE);
    if(parent){int c,r,w;unsigned retries;cb_tls_upgrade_diagnostics(parent,&c,&r,&w,&retries);atomic_store(&parent_connect_result,c);atomic_store(&parent_read_result,r);atomic_store(&parent_write_result,w);atomic_store(&parent_retries,retries);}
#ifdef ESP_PLATFORM
    if(tls&&!success&&!preempted&&atomic_load(&session_phase)>3){
        esp_tls_error_handle_t failure=esp_transport_get_error_handle(cb_tls_session_raw());int code=0,flags=0,socket_error=0;
        if(failure){esp_tls_get_and_clear_error_type(failure,ESP_TLS_ERR_TYPE_SYSTEM,&socket_error);atomic_store(&connect_esp_error,esp_tls_get_and_clear_last_error(failure,&code,&flags));atomic_store(&connect_tls_error,code);atomic_store(&connect_tls_flags,flags);atomic_store(&connect_socket_error,socket_error);}
    }
#endif
    if(success)cb_tls_session_remember();
    bool keep=success&&!radio_paused&&!atomic_load(&connection_yield)&&s->direct&&atomic_load(&persistent_supported)&&connection_turns+1<8&&!cb_reconfiguring&&!cb_power_shutting_down()&&!cb_pm_standby_pending()&&cb_wifi_ready;
    if(keep)park_connection(tls,ws,parent,connection_turns+1);
    else{atomic_store(&connection_yield,false);if(ws){esp_transport_close(ws);esp_transport_destroy(ws);}else if(tls)esp_transport_close(tls);if(parent)esp_transport_destroy(parent);cb_cloud_tls_discard_http();if(!success&&atomic_load(&session_phase)==3)cb_tls_session_failed();cb_cloud_tls_release();}
    free(in.data);free(start_packet);memset(bearer,0,sizeof(bearer));memset(target,0,sizeof(target));
    if(success)atomic_store(&session_phase,7);
    else if(!preempted){xSemaphoreTake(cb_lock,portMAX_DELAY);bool empty=!last_error[0];xSemaphoreGive(cb_lock);if(empty)session_error(s,"preview_interrupted_raw_retained");}
}
/* Waiting must not hold worker_busy/TLS: the network task performs Wi-Fi and
 * trusted-clock maintenance. The I2S producer only writes the bounded queue. */
static bool wait_network(live_t *s){
    if(atomic_load(&s->queue.failed))return false;
    if(cb_power_shutting_down()||cb_reconfiguring||!cb_cloud_enabled()){
        atomic_store(&s->queue.failed,true);return false;
    }
    /* Give recent, visible speech a short reconnect window. The same PCM is
       already on its durable path and can take over after the window. */
    if(atomic_load(&s->queue.ended)&&s->offline_start){
#ifdef CB_BOARD_V3_NON_TOUCH
        cb_record_ui_t ui=cb_record_ui_snapshot();
        bool foreground=following_foreground_spark(s)||((ui.kanshan||ui.zhihu||ui.reading)&&
            ui.follow&&ui.focused&&!ui.actions&&!ui.history&&!ui.failure&&!strcmp(ui.id,s->turn)&&
            s->generation==atomic_load(&generation));
        if(s->direct&&atomic_load(&save_supported)&&foreground&&cb_now()-s->ended_at<4000){
            if(cb_wifi_ready&&cb_cloud_clock_ready())return false;
            return true;
        }
#endif
        atomic_store(&s->queue.failed,true);return false;
    }
    if(cb_wifi_ready&&cb_cloud_clock_ready()){
        /* Let the first authenticated status finish without worker_busy/TLS
         * ownership. Otherwise realtime preempts its own capability discovery
         * and the first capture falls back to ticket + bitmap for the entire turn. */
        if(!s->network_ready_at)s->network_ready_at=cb_now();
        if(!atomic_load(&service_known)&&cb_now()-s->network_ready_at<4000&&cb_now()-s->started<14000)return true;
        return false; /* Unknown/unreachable status still has a bounded legacy fallback. */
    }
    s->network_ready_at=0;
    if(cb_now()-s->started<14000)return true;
    atomic_store(&s->queue.failed,true);session_error(s,"preview_offline");return false;
}
static void service_prepare_request(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    unsigned now=(unsigned)cb_now(),after=atomic_load(&spark_prepare_after);
    if(after&&(int32_t)(now-after)>=0)
        (void)atomic_compare_exchange_strong(&spark_prepare_after,&after,0);
    unsigned spark_deadline=atomic_load(&spark_prepare_until);
    if(spark_deadline&&(int32_t)(now-spark_deadline)>=0)
        (void)atomic_compare_exchange_strong(&spark_prepare_until,&spark_deadline,0);
    if(spark_prepare_valid(spark_deadline)){
        if(parked_ws)return;
        if(cache_waiting()||confirmed_capture_waiting()||prepare_connection_before(spark_deadline)){
            if(!parked_ws){
                unsigned expected=spark_deadline;
                (void)atomic_compare_exchange_strong(&spark_prepare_until,&expected,0);
            }
        }
        return;
    }
#endif
    if(radio_paused||cache_waiting())return;
    if(!atomic_exchange(&prepare_requested,false))return;
    if((int32_t)(atomic_load(&prepare_until)-(unsigned)cb_now())<=0||confirmed_capture_waiting()||cb_pending)return;
    if(!cb_wifi_ready||!cb_cloud_clock_ready()||!atomic_load(&service_known)||!prepare_connection())
        atomic_store(&prepare_requested,true);
}
/* True means no start/PCM was sent: retain the producer's exact queue until
   the temporary radio lease ends. Once a socket sends, run never defers. */
static bool service_session(live_t *s){
    unsigned state=atomic_load_explicit(&s->state,memory_order_acquire);
    if(state!=1&&state!=2)return false;
    if(radio_paused){s->deferred=true;return true;}
    trace_capture_end(s);
    if(cb_record_provisional&&!atomic_load(&s->queue.ended))return false;
    /* No ASR session until manual-tap PCM admission has supplied a packet. */
    size_t admitted_bytes=0;
    if(!atomic_load(&s->queue.ended)&&!cb_live_queue_peek(&s->queue,&admitted_bytes))return false;
    if(wait_network(s))return false;
    if(!atomic_load(&s->queue.failed)){
        worker_busy=true;cb_pm_work_begin();run(s);cb_pm_work_end();worker_busy=false;
        if(s->deferred)return true;
        cb_network_upload_wake();
    }
    atomic_store(&s->queue.failed,true);
    /* The producer owns its bytes until end; never recycle mid-I2S. */
    unsigned expected=1;if(!atomic_compare_exchange_strong(&s->state,&expected,3)){trace_capture_end(s);atomic_store(&s->state,0);}
    return false;
}
static void task(void *unused){
    (void)unused;
    for(;;){
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(cb_pm_standby_pending()?2000:parked_ws?100:50));
        if(radio_paused){if(parked_ws)parked_close();continue;}
        if(parked_ws&&cache_waiting()&&!confirmed_capture_waiting())cb_live_http_yield();
        if(parked_ws&&!parked_valid()){
            /* An unexpectedly closed idle link may prepare again. Normal age
               and turn limits still give pending HTTP maintenance its turn. */
            bool renew=idle_status_parked&&!connection_yield&&cb_now()-parked_at<45000u&&parked_turns<8&&
                       !cb_pending&&cb_wifi_ready&&!cb_pm_standby_pending()&&!cb_reconfiguring&&!cb_power_shutting_down();
            parked_close();
            if(renew)cb_live_prepare();
        }
        service_parked_status();
        service_prepare_request();
        for(unsigned i=0;i<2;i++){
            if(service_session(&sessions[i]))break;
        }
    }
}
bool cb_live_start(void){
    if(!cb_cloud_enabled()){
        text_card=heap_caps_calloc(1,sizeof(*text_card),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        available=text_card!=NULL;return available;
    }
    for(unsigned i=0;i<2;i++){sessions[i].queue.memory=heap_caps_malloc(CB_LIVE_QUEUE_SLOTS*CB_LIVE_WIRE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);sessions[i].reading=heap_caps_calloc(1,sizeof(*sessions[i].reading),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!sessions[i].queue.memory||!sessions[i].reading)goto failed;}
    live_saves=heap_caps_calloc(4,sizeof(*live_saves),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    text_card=heap_caps_calloc(1,sizeof(*text_card),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!live_saves||!text_card)goto failed; /* Bitmap compatibility cache is allocated only when used. */
    available=xTaskCreate(task,"cb_cloud_live",8192,NULL,3,&worker)==pdPASS;if(available)return true;
failed:
    for(unsigned i=0;i<2;i++){free(sessions[i].queue.memory);sessions[i].queue.memory=NULL;free(sessions[i].reading);sessions[i].reading=NULL;}free(preview);preview=NULL;free(live_saves);live_saves=NULL;cb_text_card_free(text_card);text_card=NULL;return false;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool oc_choice_following(const cb_record_ui_t *ui){
    return choice_request&&choice.pending&&cb_choice_body_first(&choice)&&ui->oc&&ui->card&&
           ui->follow&&!strcmp(ui->id,choice.recording)&&preview_generation==atomic_load(&generation);
}
static void oc_choice_redraw_locked(void){
    if(choice.body)return;
    cb_record_ui_preview_changed_locked();
    cb_display_requested=cb_selected;
}
#endif

void cb_live_preview_poll(void){
    if(!available)return;
    cb_record_ui_t ui=cb_record_ui_snapshot();
    xSemaphoreTake(cb_lock,portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(oc_choice_following(&ui)&&!choice.body&&choice.reply!=CB_CHOICE_REPLY_FAILED&&
       !cb_pm_standby_pending()){
        unsigned elapsed=(unsigned)((cb_now()-choice_request_started)/1000);
        if(!choice.submitted&&elapsed>=30){
            cb_choice_result(&choice,false,false);
            oc_choice_redraw_locked();
        }else if(choice.submitted&&elapsed>=choice.elapsed+5){
            choice.elapsed=elapsed;
            oc_choice_redraw_locked();
        }
    }
#endif
    bool text=atomic_load(&text_active),traced=false;unsigned traced_revision=0;uint64_t traced_elapsed=0;
    /* First words and the final replacement are useful immediately. Coalesce
       only intermediate text revisions; a published final is not a new event. */
    bool immediate=text&&(!published_revision||(text_card&&text_card->final&&preview_revision>published_revision));
    if((preview_dirty||preview_revision>published_revision)&&!strcmp(preview_turn,ui.id)&&ui.follow&&ui.phase>=CB_UI_RECORDING&&ui.phase<CB_UI_FAILED&&(immediate||cb_now()-preview_published>=(text?600:2000))){
        published_revision=preview_revision;preview_dirty=false;preview_published=cb_now();
#ifdef CB_BOARD_V3_NON_TOUCH
        if(text&&text_card&&visible_text(text_card->text))cb_record_ui_home_live_locked(preview_turn);
        if((text&&text_card&&visible_text(text_card->text))||(!text&&preview))
            cb_record_ui_reading_text_locked(preview_turn);
#endif
        cb_record_ui_preview_changed_locked();traced=true;traced_revision=published_revision;traced_elapsed=cb_now()-preview_started;
    }
    xSemaphoreGive(cb_lock);
    if(traced){
#ifdef CB_BOARD_V3_NON_TOUCH
        if(immediate)cb_display_notify();
#endif
        cb_live_trace(ui.id,"text_published",traced_elapsed,traced_revision);
    }
}
static bool preview_ready_locked(const char *turn){
    return available&&published_revision&&selected_revision&&preview_generation==atomic_load(&generation)&&
        turn&&turn[0]&&!strcmp(preview_turn,turn)&&(atomic_load(&text_active)?(text_card&&visible_text(text_card->text)):preview!=NULL);
}
bool cb_live_preview_ready(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);bool ok=preview_ready_locked(cb_record_id);xSemaphoreGive(cb_lock);return ok;
}
bool cb_live_text_expected(void){
    if(!available||!cb_cloud_enabled()||!cb_settings_upload_allowed()||!atomic_load(&text_supported)||atomic_load(&asr_missing)||!cb_wifi_ready||!cb_cloud_clock_ready()||cb_reconfiguring||cb_power_shutting_down())return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);bool ok=strcmp(preview_owner,cb_record_id)||(!last_error[0]&&(!text_negotiated||atomic_load(&text_active)));xSemaphoreGive(cb_lock);return ok;
}
bool cb_live_preview_frame(uint8_t *frame,const char *recording_id){
    if(!available)return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);bool ok=preview_ready_locked(recording_id);
#ifdef CB_BOARD_V3_NON_TOUCH
    drawn_spark_owner[0]=0;
#endif
    if(ok){
        bool text=atomic_load(&text_active);
        if(text&&choice.value&&!choice.body)ok=cb_choice_draw(&choice,text_card,frame);
        else if(text){
            bool annotation=false;
#ifdef CB_BOARD_V3_NON_TOUCH
            const cb_record_ui_t ui=cb_record_ui_snapshot_locked();
            annotation=ui.reading&&ui.card&&!strcmp(ui.id,recording_id);
#endif
            ok=annotation?cb_text_card_draw_annotation(text_card,frame):cb_text_card_draw(text_card,frame);
#ifdef CB_BOARD_V3_NON_TOUCH
            if(ok&&ui.new_spark&&!ui.writing_requested&&!ui.ask&&!ui.reading&&!ui.spark_history&&
               !text_card->document&&!text_card->ask&&!strcmp(ui.id,recording_id)&&!strcmp(preview_id,recording_id)&&
               spark_text_generation==preview_generation&&cb_network_spark_owner_locked(spark_text_owner)){
                strcpy(drawn_spark_owner,spark_text_owner);
                strcpy(drawn_spark_id,recording_id);
            }
            if(ok && ui.spark_history && history_title){
                for(unsigned y=0;y<CB_SPARK_TITLE_HEIGHT;y++)
                    memcpy(frame+(180+y)*66+5,history_title+y*CB_SPARK_TITLE_ROW_BYTES,CB_SPARK_TITLE_ROW_BYTES);
            }
#endif
        }else memcpy(frame+154*66,preview+PREVIEW_PAGES*CB_FRAME_BYTES+154*66,(680-154)*66);
        drawn_revision=selected_revision;drawn_generation=preview_generation;drawn_answer_revision=answer_revision;
        drawn_document=text&&text_card->document;
        bool last=ok&&text&&text_card->final&&text_card->page+1==text_card->pages;
        drawn_final=last&&text_card->follow;
        if(ok&&drawn_document){cb_choice_body_drawn(&choice,last);cb_choice_body_hint(&choice,text_card,frame);}
    }
    if(ok&&drawn_document&&!(cb_choice_body_first(&choice)&&choice.body))strcpy(drawn_question_token,card_question_token);
    else drawn_question_token[0]=0;
    xSemaphoreGive(cb_lock);return ok;
}
void cb_live_preview_shown(bool ok){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    question_glass_verified=false;
    if(!ok){choice.body_shown=0;choice.body_end_shown=false;cb_record_ui_mindshell_shown_locked("");xSemaphoreGive(cb_lock);return;}
    if(drawn_revision&&drawn_generation==preview_generation&&preview_generation==atomic_load(&generation)){
        if(drawn_revision>shown_revision)shown_revision=drawn_revision;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(drawn_spark_owner[0]&&cb_network_spark_owner_locked(drawn_spark_owner))
            note_spark_text_locked(drawn_spark_owner,drawn_spark_id);
#endif
        if(drawn_document){cb_record_ui_mindshell_shown_locked(drawn_question_token);cb_choice_shown(&choice);question_glass_verified=choice.value&&choice.shown==choice.epoch&&!strncmp(drawn_question_token,"vtq_",4);}
        if(drawn_document&&drawn_revision>card_displayed_revision){card_displayed_revision=drawn_revision;cb_live_trace(preview_id,"card_displayed",cb_now()-preview_started,drawn_revision);}
        if(!drawn_answer_revision&&!drawn_document&&!first_displayed_seen){first_displayed_seen=true;atomic_store(&first_displayed_ms,(unsigned)(cb_now()-preview_started));cb_live_trace(preview_id,"displayed",cb_now()-preview_started,drawn_revision);}
        if(!drawn_answer_revision&&!drawn_document&&drawn_final&&drawn_revision>final_displayed_revision){final_displayed_revision=drawn_revision;cb_live_trace(preview_id,"final_displayed",cb_now()-preview_started,drawn_revision);}
        if(drawn_answer_revision>answer_displayed_revision){answer_displayed_revision=drawn_answer_revision;cb_live_trace(preview_id,"answer_displayed",cb_now()-preview_started,drawn_answer_revision);}
    }
    xSemaphoreGive(cb_lock);
}
bool cb_live_preview_key(const char *key,bool held){
    if(held||(strcmp(key,"left")&&strcmp(key,"right")))return false;
    cb_record_ui_t ui=cb_record_ui_snapshot();
    if(ui.reading&&(!ui.card||!ui.native_card))return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(!available||!ui.follow||!published_revision||strcmp(preview_turn,ui.id)){xSemaphoreGive(cb_lock);return false;}
    bool right=!strcmp(key,"right");
    if(atomic_load(&text_active)&&text_card->document){
        int previous=card_requested_page>=0?card_requested_page:(int)text_card->page;
        int desired=previous;
        if(right&&desired+1<(int)text_card->pages)desired++;
        else if(!right&&desired>0)desired--;
        if(desired!=previous&&choice.body&&cb_choice_body_first(&choice)){
            choice.body_end_shown=false;choice.epoch++;
        }
        card_requested_page=desired;
        if(desired>=(int)text_card->first_page&&desired<(int)(text_card->first_page+text_card->window_pages)){
            text_card->page=(unsigned)desired;selected_page=(unsigned)desired;cb_record_ui_history_locked(true);cb_record_ui_preview_changed_locked();
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        const bool refresh=desired!=previous&&ui.kanshan;
#endif
        xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(refresh){cb_display_notify();cb_network_wake();}
#endif
        return true;
    }
    if(atomic_load(&text_active)){bool ok=cb_text_card_key(text_card,right);if(ok){selected_page=text_card->page;page_follow=text_card->follow;cb_record_ui_history_locked(!page_follow);cb_record_ui_preview_changed_locked();}xSemaphoreGive(cb_lock);return ok;}
    unsigned next=selected_page;
    if(right&&next+1<page_total){next++;page_follow=false;}
    else if(right){next=page_total-1;page_follow=true;}
    else {if(next>page_first)next--;page_follow=false;}
    if(next<page_first)next=page_first;
    unsigned slot=next%PREVIEW_PAGES;
    if(page_revision[slot]&&page_index[slot]==next){selected_page=next;selected_revision=page_revision[slot];memcpy(preview+PREVIEW_PAGES*CB_FRAME_BYTES,preview+slot*CB_FRAME_BYTES,CB_FRAME_BYTES);cb_record_ui_history_locked(!page_follow);cb_record_ui_preview_changed_locked();}
    xSemaphoreGive(cb_lock);return true;
}
unsigned cb_live_feedback(void){
    if(cb_always_on||!cb_cloud_enabled())return 0;
    if(!available)return 1;
    if(atomic_load(&asr_missing))return 6;
    if(!cb_wifi_ready||!cb_cloud_clock_ready())return 2;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    unsigned state=last_error[0]?5:preview_revision?4:3;
    xSemaphoreGive(cb_lock);return state;
}
void cb_live_status(cJSON *j){
    static const char *states[]={"after_upload","unavailable","offline","connecting","receiving","error","unavailable"};
    cJSON_AddStringToObject(j,"livePreviewState",states[cb_live_feedback()]);
    xSemaphoreTake(cb_lock,portMAX_DELAY);cJSON_AddStringToObject(j,"livePreviewError",last_error);xSemaphoreGive(cb_lock);
    if(!cb_cloud_enabled())return;
    cJSON *live=cJSON_AddObjectToObject(j,"cloudLive");cJSON_AddNumberToObject(live,"parentConnectResult",atomic_load(&parent_connect_result));cJSON_AddNumberToObject(live,"parentReadResult",atomic_load(&parent_read_result));cJSON_AddNumberToObject(live,"parentWriteResult",atomic_load(&parent_write_result));cJSON_AddNumberToObject(live,"parentRetries",atomic_load(&parent_retries));cJSON_AddStringToObject(live,"previewRenderer",atomic_load(&text_active)?"device-text-v1":"bitmap");cJSON_AddBoolToObject(live,"available",available);cJSON_AddBoolToObject(live,"active",worker_busy);cJSON_AddNumberToObject(live,"sessionHttpStatus",atomic_load(&session_http));cJSON_AddNumberToObject(live,"sessionAttempts",atomic_load(&session_attempts));
    cJSON_AddNumberToObject(live,"prepareLockMisses",atomic_load(&prepare_contentions));
#ifdef CB_BOARD_V3_NON_TOUCH
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(cb_record_ui_snapshot_locked().kanshan&&text_card&&text_card->document){
        cJSON_AddNumberToObject(live,"kanshanPage",text_card->page+1);
        cJSON_AddNumberToObject(live,"kanshanPages",text_card->pages);
        cJSON_AddBoolToObject(live,"kanshanShown",card_displayed_revision==text_card->revision);
    }
    xSemaphoreGive(cb_lock);
#endif
    cJSON_AddNumberToObject(live,"coldPrepareAttempts",atomic_load(&cold_prepares));cJSON_AddNumberToObject(live,"coldPrepareReady",atomic_load(&cold_prepared));
    cJSON_AddNumberToObject(live,"idleStatusReceipts",atomic_load(&idle_status_receipts));cJSON_AddBoolToObject(live,"connectionParked",atomic_load(&connection_parked));cJSON_AddBoolToObject(live,"websocketReused",atomic_load(&websocket_reused));cJSON_AddNumberToObject(live,"preconnectMs",atomic_load(&preconnect_ms));
    static const char *phases[]={"idle","ticket","tls","connect","ready","stream","finish","done"};cJSON_AddStringToObject(live,"phase",phases[atomic_load(&session_phase)]);cJSON_AddNumberToObject(live,"sentBytes",atomic_load(&sent_bytes));cJSON_AddNumberToObject(live,"receiveMs",atomic_load(&receive_ms));cJSON_AddNumberToObject(live,"sendMs",atomic_load(&send_ms));cJSON_AddNumberToObject(live,"receivedBytes",atomic_load(&received_bytes));cJSON_AddBoolToObject(live,"noDelay",no_delay);cJSON_AddBoolToObject(live,"reusedConnection",reused_connection);cJSON_AddNumberToObject(live,"connectAttempts",connect_attempts);cJSON_AddNumberToObject(live,"tlsConnectMs",tls_connect_ms);cJSON_AddNumberToObject(live,"upgradeMs",upgrade_ms);cJSON_AddNumberToObject(live,"transportQueueMs",transport_queue_ms);
    cJSON_AddNumberToObject(live,"connectResult",atomic_load(&connect_result));cJSON_AddNumberToObject(live,"upgradeHttpStatus",atomic_load(&upgrade_http));cJSON_AddNumberToObject(live,"connectMs",atomic_load(&connect_ms));cJSON_AddNumberToObject(live,"espError",atomic_load(&connect_esp_error));cJSON_AddNumberToObject(live,"tlsError",atomic_load(&connect_tls_error));cJSON_AddNumberToObject(live,"tlsFlags",atomic_load(&connect_tls_flags));cJSON_AddNumberToObject(live,"socketErrno",atomic_load(&connect_socket_error));
    static const char *failures[]={"","read_poll","read_transport","read_frame","read_json","ready_identity","provider","write_start","write_audio","write_finish","ready_timeout","finish_timeout"};
    cJSON_AddStringToObject(live,"failureStage",failures[atomic_load(&failure_stage)]);cJSON_AddNumberToObject(live,"readResult",atomic_load(&read_result));cJSON_AddNumberToObject(live,"writeResult",atomic_load(&write_result));cJSON_AddNumberToObject(live,"writeErrno",atomic_load(&write_errno));cJSON_AddNumberToObject(live,"ioInternalFreeBytes",atomic_load(&io_internal_free));cJSON_AddNumberToObject(live,"writeRetries",atomic_load(&write_retries));cJSON_AddNumberToObject(live,"partialWrites",atomic_load(&partial_writes));
    cJSON_AddStringToObject(live,"connectionMode",atomic_load(&direct_active)?"direct":"ticket");cJSON_AddNumberToObject(live,"firstReadyMs",atomic_load(&first_ready_ms));cJSON_AddNumberToObject(live,"firstPreviewMs",atomic_load(&first_preview_ms));cJSON_AddNumberToObject(live,"firstDisplayedMs",atomic_load(&first_displayed_ms));
    xSemaphoreTake(cb_lock,portMAX_DELAY);cJSON_AddStringToObject(live,"error",last_error);cJSON_AddStringToObject(live,"recordingId",preview_id);cJSON_AddNumberToObject(live,"previewRevision",preview_revision);cJSON_AddNumberToObject(live,"displayedRevision",shown_revision);cJSON_AddNumberToObject(live,"previewPage",selected_page);cJSON_AddNumberToObject(live,"previewPages",page_total);cJSON_AddBoolToObject(live,"previewFollowing",page_follow);xSemaphoreGive(cb_lock);
}

unsigned cb_live_answer_revision(const char *id){
 xSemaphoreTake(cb_lock,portMAX_DELAY);unsigned revision=id&&!strcmp(preview_owner,id)?answer_revision:0;xSemaphoreGive(cb_lock);return revision;
}
bool cb_live_answer_result(const cJSON *result){
 const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"recordingId"));
 const char *question=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"messageId"));
 const cJSON *ai=cJSON_GetObjectItemCaseSensitive(result,"ai"),*p=cJSON_GetObjectItemCaseSensitive(ai,"textPreview");
 const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"state")),*message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"messageId"));
 const char *font=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,"font"));
 const char *text=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,"text"));
 const cJSON *r=cJSON_GetObjectItemCaseSensitive(p,"revision"),*batches=cJSON_GetObjectItemCaseSensitive(p,"glyphs");
 if(!available||!text_card||worker_busy||!cb_id_valid(id)||!cb_id_valid(question)||!cb_id_valid(message)||!state||strcmp(state,"done")||!font||strcmp(font,"mono24-v1")||cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p,"version"))!=1||!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(p,"final"))||!visible_text(text)||strlen(text)>4800||!cJSON_IsNumber(r)||r->valuedouble<1||r->valuedouble>UINT32_MAX||r->valuedouble!=(unsigned)r->valuedouble||!cJSON_IsArray(batches)||cJSON_GetArraySize(batches)<1||cJSON_GetArraySize(batches)>10)return false;
 cb_record_ui_t ui=cb_record_ui_snapshot();unsigned revision=(unsigned)r->valuedouble;
 if(!ui.ask||!ui.follow||ui.history||ui.failure||ui.phase<CB_UI_RECEIVED||ui.phase>=CB_UI_FAILED||strcmp(ui.id,id)||strcmp(ui.message,question)||revision<=cb_live_answer_revision(id))return false;
 cb_text_card_t *next=heap_caps_calloc(1,sizeof(*next),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 uint8_t *raw=heap_caps_malloc(128*77,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);bool ok=next&&raw;
 if(next)cb_text_card_reset(next);
 const cJSON *batch;
 cJSON_ArrayForEach(batch,batches){
  const char *data=cJSON_GetStringValue(batch);size_t size=0;
  if(!ok||!data||!strlen(data)||strlen(data)>13144||mbedtls_base64_decode(raw,128*77,&size,(const unsigned char *)data,strlen(data))||!cb_text_card_glyphs(next,raw,size)){ok=false;break;}
 }
 if(ok)ok=cb_text_card_context(next,CB_UI_ANSWER,"")&&cb_text_card_update(next,text,1,0,true)&&cb_text_card_rich(next,cJSON_GetObjectItemCaseSensitive(p,"richText"));
 free(raw);
 if(!ok){cb_text_card_free(next);return false;}
 next->page=0;next->follow=false;
 /* A new recording or navigation can arrive while glyphs decode. Publish
    only after repeating the identity/focus check under the UI lock. */
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool same=!strcmp(preview_owner,id)&&!worker_busy&&revision>answer_revision&&(!answer_message[0]||!strcmp(answer_message,message))&&cb_record_ui_answer_current_locked(id,question);
 if(same){
  cb_text_card_t *old=text_card;text_card=next;next=old;
  cb_record_ui_text_layout_locked(text_card->layout_version);
  answer_revision=revision;strcpy(answer_message,message);strcpy(preview_id,id);strcpy(preview_turn,id);
  text_card->revision=++preview_revision;selected_revision=published_revision=preview_revision;
  selected_page=page_first=0;page_count=page_total=text_card->pages;page_follow=false;
  preview_dirty=false;preview_published=cb_now();atomic_store(&text_active,true);last_error[0]=0;
  cb_record_ui_preview_changed_locked();cb_live_trace(id,"answer_received",cb_now()-preview_started,revision);
 }
 xSemaphoreGive(cb_lock);cb_text_card_free(next);return same;
}

bool cb_live_card_supported(void){return atomic_load(&card_supported);}
bool cb_live_card_query(char *out,size_t capacity,int *page){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(!atomic_load(&card_supported)&&!(cb_record_ui_snapshot_locked().kanshan&&cb_cloud_enabled())){
   xSemaphoreGive(cb_lock);return false;
 }
 *page=card_requested_page;
 snprintf(out,capacity,"cardPreviewVersion=1&cardLayoutVersion=2&mindShellChoiceVersion=1&taskQuestionVersion=1&cardPage=%d&afterCardRevision=%s",card_requested_page,card_revision);
 xSemaphoreGive(cb_lock);return true;
}
bool cb_live_card_pending(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool pending=atomic_load(&card_supported)&&text_card&&text_card->document&&card_requested_page>=0&&(unsigned)card_requested_page!=text_card->page;
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_record_ui_t ui=cb_record_ui_snapshot_locked();
 pending|=choice.reply!=CB_CHOICE_REPLY_FAILED&&oc_choice_following(&ui);
#endif
 xSemaphoreGive(cb_lock);return pending;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_live_oc_choice_following(const char *recording){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 cb_record_ui_t ui=cb_record_ui_snapshot_locked();
 bool same=!strcmp(ui.id,recording)&&oc_choice_following(&ui);
 xSemaphoreGive(cb_lock);return same;
}

/* An acknowledgement and unrelated/stale card windows may race the answer.
 * Only this submitted operation's active job may replace its waiting view. */
static bool oc_choice_consumes_result(const cJSON *result,const char *id,const char *message,int requested){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 cb_record_ui_t ui=cb_record_ui_snapshot_locked();
 if(!id||!message||strcmp(id,ui.id)||strcmp(message,ui.message)||!oc_choice_following(&ui)){
  xSemaphoreGive(cb_lock);return false;
 }
 const cJSON *ai=cJSON_GetObjectItemCaseSensitive(result,"ai");
 const char *job=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"jobId"));
 const char *op=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(choice_request,"id"));
 const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"state"));
 if(!op||!job||strcmp(op,job)||!state){
  xSemaphoreGive(cb_lock);return true;
 }
 bool queued=!strcmp(state,"queued"),running=!strcmp(state,"running");
 bool answer=!strcmp(state,"done"),next_question=!strcmp(state,"needs_input");
 cb_choice_reply_t stage=queued?CB_CHOICE_REPLY_QUEUED:running?CB_CHOICE_REPLY_RUNNING:
    (answer||next_question)?CB_CHOICE_REPLY_LOADING:CB_CHOICE_REPLY_FAILED;
 bool changed=!choice.submitted||stage!=choice.reply;
 if(!choice.submitted)cb_choice_result(&choice,true,false);
 if(choice.reply!=CB_CHOICE_REPLY_FAILED)choice.reply=stage;
 if(choice.reply!=CB_CHOICE_REPLY_FAILED)card_requested_page=-1;
 /* A completion without new, final text is only a receipt for the reply. */
 const cJSON *card=cJSON_GetObjectItemCaseSensitive(result,"cardPreview");
 bool completed=choice.reply==CB_CHOICE_REPLY_LOADING&&requested==-1&&
   cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(card,"final"))&&
   (answer||(next_question&&cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(card,"mindShellChoice"))));
 if(changed){
  choice.elapsed=(unsigned)((cb_now()-choice_request_started)/1000);
  oc_choice_redraw_locked();
 }
 xSemaphoreGive(cb_lock);return !completed;
}
#endif
bool cb_live_card_refresh_needed(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool needed=!text_card||!text_card->document||!text_card->final||choice.value||
  (card_requested_page>=0&&(unsigned)card_requested_page!=text_card->page);
 xSemaphoreGive(cb_lock);return needed;
}
static bool card_number(const cJSON *j,const char *name,unsigned *out){
 const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,name);
 if(!cJSON_IsNumber(v)||v->valuedouble<0||v->valuedouble>1000001||v->valuedouble!=(unsigned)v->valuedouble)return false;
 *out=(unsigned)v->valuedouble;return true;
}
static bool apply_card_result(const cJSON *result,int requested,unsigned history_session){
#ifndef CB_BOARD_V3_NON_TOUCH
 (void)history_session;
#endif
 const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"recordingId"));
 const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"messageId"));
#ifdef CB_BOARD_V3_NON_TOUCH
 if(!history_session&&oc_choice_consumes_result(result,id,message,requested))return false;
 if(history_session){
  const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"state"));
  if(!state||strcmp(state,"ready")||cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result,"noSpeech"))||
     cJSON_GetObjectItemCaseSensitive(result,"ai"))return false;
 }
#endif
 const cJSON *p=cJSON_GetObjectItemCaseSensitive(result,"cardPreview");
 const cJSON *task_question=cJSON_GetObjectItemCaseSensitive(p,"taskQuestion");
 const cJSON *mind_choice=cJSON_GetObjectItemCaseSensitive(p,"mindShellChoice");
 if(task_question&&mind_choice)return false;
 const char *question_token=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,task_question?"taskQuestionToken":"mindShellQuestionToken"));
 if(question_token&&(strlen(question_token)!=52||strncmp(question_token,task_question?"vtq_":"msq_",4)))return false;
 const cJSON *choice_value=task_question?task_question:mind_choice;
 const char *choice_token=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(choice_value,"questionToken"));
 if(choice_value&&(!question_token||!choice_token||strcmp(question_token,choice_token)))return false;
 const char *revision=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,"revision")),*base=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,"baseRevision"));
 const char *font=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,"font")),*title=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,"title")),*text=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p,"text"));
 const cJSON *batches=cJSON_GetObjectItemCaseSensitive(p,"glyphs");
 bool final=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(p,"final"));
 unsigned first,total,page;
 if(!available||!text_card||worker_busy||!cb_id_valid(id)||!cb_id_valid(message)||!revision||strlen(revision)!=64||!base||strlen(base)>64||!font||strcmp(font,"mono24-v1")||cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p,"version"))!=1||!title||!visible_text(text)||strlen(text)>CB_TEXT_CAP||!card_number(p,"firstPage",&first)||!card_number(p,"totalPages",&total)||!card_number(p,"page",&page)||!cJSON_IsArray(batches)||cJSON_GetArraySize(batches)>64)return false;
 for(const char *v=revision;*v;v++)if(!((*v>='0'&&*v<='9')||(*v>='a'&&*v<='f')))return false;
 cb_text_card_t *next=heap_caps_calloc(1,sizeof(*next),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 uint8_t *raw=heap_caps_malloc(128*77,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);bool ok=next&&raw;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool same=ok&&!worker_busy&&requested==card_requested_page&&!strcmp(preview_owner,id)&&cb_record_ui_card_current_locked(id,message);
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_record_ui_t ui=cb_record_ui_snapshot_locked();
 if(ui.spark_history!=history_session || (history_session &&
    (!final || task_question || mind_choice || !cb_live_spark_history_current_locked(history_session))))same=false;
 if(ui.reading&&(!final||cb_record_active||ui.phase!=CB_UI_TEXT_READY))same=false;
#endif
 if(same&&base[0]){
  if(strcmp(base,card_revision))same=false;
  else if(!cb_text_card_clone(next,text_card)){same=false;card_revision[0]=0;}
 }
 xSemaphoreGive(cb_lock);
 if(!same){free(raw);cb_text_card_free(next);return false;}
 const cJSON *batch;
 cJSON_ArrayForEach(batch,batches){
  const char *data=cJSON_GetStringValue(batch);size_t size=0;
  if(!data||!strlen(data)||strlen(data)>13144||mbedtls_base64_decode(raw,128*77,&size,(const unsigned char *)data,strlen(data))||!cb_text_card_glyphs(next,raw,size)){ok=false;break;}
 }
 if(ok){next->layout_version=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(p,"layoutVersion"))==2?2:1;ok=cb_text_card_document(next,title,text,first,total,page,final)&&cb_text_card_rich(next,cJSON_GetObjectItemCaseSensitive(p,"richText"));}
 free(raw);
 if(!ok){
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  if(requested==card_requested_page&&!strcmp(preview_owner,id))card_revision[0]=0;
  xSemaphoreGive(cb_lock);cb_text_card_free(next);return false;
 }
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 same=!worker_busy&&requested==card_requested_page&&!strcmp(preview_owner,id)&&(!base[0]||!strcmp(base,card_revision))&&cb_record_ui_card_current_locked(id,message);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(cb_record_ui_snapshot_locked().spark_history!=history_session ||
    (history_session&&!cb_live_spark_history_current_locked(history_session)))same=false;
#endif
 if(same){
#ifdef CB_BOARD_V3_NON_TOUCH
  if(history_session)history_title_locked(result);
#endif
  const unsigned question_epoch=choice.epoch;
  if(!(task_question?cb_choice_task_accept(&choice,task_question,id):cb_choice_accept(&choice,mind_choice,id))){xSemaphoreGive(cb_lock);cb_text_card_free(next);return false;}
  if(!choice.value||choice.epoch!=question_epoch){cJSON_Delete(choice_request);choice_request=NULL;}
#ifdef CB_BOARD_V3_NON_TOUCH
  if(cb_choice_body_first(&choice)&&!choice.body)cb_record_ui_history_locked(false);
#endif
  if(choice.body&&cb_choice_body_first(&choice)){
    choice.body_end_shown=false;choice.epoch++;
  }
  cb_text_card_t *old=text_card;text_card=next;next=old;
  strcpy(card_revision,revision);
#ifdef CB_BOARD_V3_NON_TOUCH
  /* Keep the server's default page until the answer arrives or the user pages. */
  if(final||requested>=0||(!ui.restored_oc&&(!ui.ask||ui.history)))
#endif
  card_requested_page=(int)page;
  strcpy(card_question_token,question_token?question_token:"");
  strcpy(preview_id,id);strcpy(preview_turn,id);text_card->revision=++preview_revision;
  selected_revision=published_revision=preview_revision;selected_page=page;page_first=first;page_count=text_card->window_pages;page_total=total;page_follow=false;
  preview_dirty=false;preview_published=cb_now();atomic_store(&text_active,true);last_error[0]=0;
  cb_record_ui_native_locked();cb_record_ui_preview_changed_locked();
  cb_live_trace(id,"card_received",cb_now()-preview_started,preview_revision);
 }
 xSemaphoreGive(cb_lock);cb_text_card_free(next);return same;
}

bool cb_live_card_result(const cJSON *result,int requested){
    return apply_card_result(result,requested,0);
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_live_spark_card_result(const cJSON *result,int requested,unsigned session){
    return session && apply_card_result(result,requested,session);
}
#endif
bool cb_live_choice_key(const char *key,bool held){
 if(held||cb_record_active)return false;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 cb_record_ui_t ui=cb_record_ui_snapshot_locked();
 if(!ui.follow||!ui.card||ui.actions||!ui.native_card||!choice.value||strcmp(ui.id,choice.recording)||preview_generation!=atomic_load(&generation)){xSemaphoreGive(cb_lock);return false;}
 bool body_first=cb_choice_body_first(&choice),was_body=choice.body;
 cb_choice_event_t event=cb_choice_key(&choice,key);
 if(body_first&&was_body!=choice.body){
  cb_record_ui_history_locked(choice.body);
  cb_record_ui_mindshell_shown_locked("");
 }
 if(event==CB_CHOICE_SUBMIT){
  if(!choice_request){char id[33];cb_id(id);choice_request=cb_choice_request(&choice,id);}
  choice_request_started=cb_now();if(!choice_request)cb_choice_result(&choice,false,false);
 }else if(!choice.pending&&!choice.error){cJSON_Delete(choice_request);choice_request=NULL;}
 if(event!=CB_CHOICE_NONE){cb_record_ui_preview_changed_locked();cb_display_requested=cb_selected;}
 bool read_action=body_first&&was_body&&!strcmp(key,"action");
 bool submitted=event==CB_CHOICE_SUBMIT&&choice_request;
 xSemaphoreGive(cb_lock);
 if(submitted)cb_network_wake();
 return event!=CB_CHOICE_NONE||read_action;
}
cJSON *cb_live_choice_request(void){
 cb_record_ui_t ui=cb_record_ui_snapshot();
 xSemaphoreTake(cb_lock,portMAX_DELAY);cJSON *out=NULL;
 if(choice_request&&choice.pending&&!choice.submitted&&ui.follow&&ui.card&&!strcmp(ui.id,choice.recording)&&preview_generation==atomic_load(&generation)){
  if(cb_now()-choice_request_started>30000){cb_choice_result(&choice,false,false);cb_record_ui_preview_changed_locked();cb_display_requested=cb_selected;}
  else out=cJSON_Duplicate(choice_request,true);
 }
 xSemaphoreGive(cb_lock);return out;
}
void cb_live_choice_result(const char *id,int status){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 const char *expected=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(choice_request,"id"));
 if(!expected)expected=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(choice_request,"operationId"));
 if(expected&&id&&!strcmp(id,expected)&&!choice.submitted&&(status==200||(status>=400&&status<500))){
  cb_choice_result(&choice,status==200,false);
#ifdef CB_BOARD_V3_NON_TOUCH
  if(status==200&&cb_choice_body_first(&choice))card_requested_page=-1;
#endif
  cb_record_ui_preview_changed_locked();cb_display_requested=cb_selected;
 }
 xSemaphoreGive(cb_lock);
}
void cb_live_choice_voice_context_locked(cb_context_t *context){cb_choice_voice_context(&choice,context);}
void cb_live_question_hidden_locked(void){question_glass_verified=false;choice.body_shown=0;choice.body_end_shown=false;cb_record_ui_mindshell_shown_locked("");}
void cb_live_question_status_locked(cJSON *out){
 /* An installed card or HTTP receipt is insufficient: only the exact native
  * question epoch acknowledged by the display driver can become a proof. */
 cb_record_ui_t ui=cb_record_ui_snapshot_locked();
 if(!question_glass_verified||cb_record_active||cb_display_busy||cb_notice[0]||!ui.focused||ui.history||!ui.ask||!ui.follow||!ui.card||!ui.native_card||ui.actions||ui.failure||!choice.value||strcmp(ui.id,choice.recording)||choice.shown!=choice.epoch||!drawn_document||strcmp(drawn_question_token,card_question_token)||strncmp(drawn_question_token,"vtq_",4)||preview_generation!=atomic_load(&generation))return;
 cJSON_ReplaceItemInObjectCaseSensitive(out,"bundleRevision",cJSON_CreateString(drawn_question_token));
 cJSON_ReplaceItemInObjectCaseSensitive(out,"frameId",cJSON_CreateString(ui.id));
 cJSON_ReplaceItemInObjectCaseSensitive(out,"displayState",cJSON_CreateString("ready"));
}
