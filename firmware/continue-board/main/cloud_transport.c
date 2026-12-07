#include "cloud_transport.h"
#include "cloud_dial.h"
#include "cloud_config.h"
#include "cloud_events.h"
#include "cloud_ui.h"
#include "device_panel.h"
#include "live_pcm.h"
#include "freertos/task.h"
#include "network_status.h"
#include "power_control.h"
#include "power_idle.h"
#include "peripherals.h"
#include "esp_crt_bundle.h"
#include "network_clock.h"
#include "tls_session.h"
#include "esp_tls_errors.h"
#ifdef ESP_PLATFORM
#include "esp_tls.h"
#endif
#include "latency_trace.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "upload_audio_cursor.h"
#endif
#include "esp_heap_caps.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <errno.h>
#include <sys/time.h>
static SemaphoreHandle_t transport_lock;
static esp_http_client_handle_t client;
static bool http_complete,reuse_granted;
static uint64_t http_completed_at;
static char http_origin[256];
static char failure[48];
static char last_phase[20],last_request[12];
static int last_http;static int64_t last_declared;
static int last_esp_error,last_tls_esp_error,last_tls_error,last_tls_flags,last_socket_errno;
static atomic_uint min_internal_free;
static atomic_uint foreground_waiters;
static atomic_uint audio_waiters;
static atomic_uint status_waiters;
enum { STATUS_PRIORITY_INTERVAL_MS = 3000, STATUS_PRIORITY_WAIT_MS = 1200 };
#ifdef CB_BOARD_V3_NON_TOUCH
enum { AUDIO_WRITE_BLOCK = 1024, AUDIO_WRITE_POLL_MS = CB_CLOUD_RAW_WRITE_POLL_MS, AUDIO_FIRST_WRITE_MS = 4000 };
typedef struct {
    const char *outcome;
    size_t sent,total;
    unsigned waits;
    bool reused_client;
} audio_write_report_t;
static audio_write_report_t last_audio_write;

#ifdef CB_V3_TRACE_AUDIO_SAMPLE
/* Lab build only. The receiver already receives the recording path; this
   random, short-lived tag lets the operator select only this trial's events. */
static void mark_sample_request(esp_http_client_handle_t connection,const char *path,bool chunk,bool binary){
    static char sample_id[CB_ID];
    static unsigned requests;
    static uint64_t first_sample_ms;
    const char header[]="X-Rejoinflow-Trace";
    esp_http_client_delete_header(connection,header);
    const uint64_t now=cb_now();
    if(!chunk||requests>=24||(first_sample_ms&&now-first_sample_ms>=20*60*1000))return;
    const char *id=path+sizeof("/v1/recordings/")-1;
    const char *route=binary?"/bytes/":"/chunks/";
    const char *suffix=strstr(id,route);
    if(!suffix)return;
    const size_t length=(size_t)(suffix-id);
    if(!length||length>=sizeof(sample_id))return;
    if(!sample_id[0]){memcpy(sample_id,id,length);sample_id[length]=0;}
    if(strlen(sample_id)!=length||memcmp(sample_id,id,length)!=0)return;
    if(esp_http_client_set_header(connection,header,CB_V3_TRACE_AUDIO_SAMPLE)==ESP_OK){
        if(!first_sample_ms)first_sample_ms=now;
        ++requests;
        printf("CB_METRIC {\"kind\":\"audio_trace\",\"%s\":%u,\"attempt\":%u,\"uptimeMs\":%llu}\n",
               binary?"offset":"sequence",(unsigned)strtoul(suffix+strlen(route),NULL,10),requests,(unsigned long long)cb_now());
    }
}
#endif

static const char *write_wait_reason(int n,int error){
    if(!n)return "poll_timeout";
    if(n==ESP_TLS_ERR_SSL_WANT_WRITE)return "tls_want_write";
    if(n==ESP_TLS_ERR_SSL_WANT_READ)return "tls_want_read";
    if(n==-ESP_ERR_HTTP_EAGAIN)return "http_again";
    if(n==-1&&error==EINTR)return "interrupted";
    if(n==-1&&(error==EAGAIN||error==EWOULDBLOCK))return "socket_again";
    return NULL;
}
#else
static const char *write_wait_reason(int n,int error){
    return n==0||n==ESP_TLS_ERR_SSL_WANT_WRITE||n==ESP_TLS_ERR_SSL_WANT_READ||
        n==-ESP_ERR_HTTP_EAGAIN||(n==-1&&(error==EAGAIN||error==EWOULDBLOCK||error==EINTR))?"wait":NULL;
}
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
static atomic_uint status_priority_after;
static atomic_uint history_waiters;
static bool status_priority_allowed(void){
    return !cb_always_on&&cb_wifi_ready&&!cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&
        !cb_pm_standby_pending()&&!cb_reconfiguring&&!cb_power_shutting_down();
}
#endif
bool cb_cloud_transport_init(void){transport_lock=xSemaphoreCreateMutex();atomic_store(&min_internal_free,UINT32_MAX);return transport_lock!=NULL;}
bool cb_cloud_clock_ready(void){return cb_network_clock_ready();}
void cb_cloud_transport_tick(void){cb_network_clock_tick();}
void cb_cloud_transport_error(const char *code){xSemaphoreTake(cb_lock,portMAX_DELAY);snprintf(failure,sizeof(failure),"%s",code?code:"");xSemaphoreGive(cb_lock);}
bool cb_cloud_tls_acquire(unsigned timeout_ms){
    if(timeout_ms)atomic_fetch_add(&foreground_waiters,1);
    bool taken=transport_lock&&xSemaphoreTake(transport_lock,pdMS_TO_TICKS(timeout_ms))==pdTRUE;
    if(timeout_ms)atomic_fetch_sub(&foreground_waiters,1);
    if(!taken)return false;
    /* A drained HTTP parser stays inert under this lock until WS is closed.
       Keep its TLS socket alive; cleanup afterwards must precede TLS destroy. */
    reuse_granted=client&&http_complete&&cb_now()-http_completed_at<30000&&
        !strcmp(http_origin,cb_cloud_config()->base_url)&&cb_tls_session_reusable(http_origin,cb_now());
    if(!reuse_granted)cb_cloud_tls_discard_http();
    return true;
}
bool cb_cloud_tls_reusable(void){return reuse_granted;}
void cb_cloud_tls_discard_http(void){if(client){esp_http_client_cleanup(client);client=NULL;cb_tls_session_close();}http_complete=false;reuse_granted=false;}
void cb_cloud_tls_release(void){cb_cloud_tls_discard_http();xSemaphoreGive(transport_lock);}
bool cb_cloud_transport_quiesce(unsigned timeout_ms){
    if(!transport_lock||xSemaphoreTake(transport_lock,pdMS_TO_TICKS(timeout_ms))!=pdTRUE)return false;
    cb_cloud_tls_discard_http();cb_tls_session_reset();xSemaphoreGive(transport_lock);return true;
}
static bool live_takes_raw_lane(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    return cb_live_busy()||(cb_record_active&&!cb_record_provisional&&!cb_always_on);
#else
    return false;
#endif
}
static bool handoff_expired(bool realtime,uint64_t *deadline,unsigned budget){
    if(realtime||!cb_live_busy())return false;
    uint64_t now=cb_now();if(!*deadline)*deadline=now+budget;return now>=*deadline;
}
static bool status_audio_handoff(unsigned grace_ms,uint64_t *deadline){
    /* A backed-off outbox is not a waiter. The uploader's real lock request
       starts one grace period; keep it even if that request later times out.
       Only this status owner closes its socket, after a short response has
       had the same chance to finish and preserve the warm HTTP connection. */
    if(!grace_ms)return false;
    uint64_t now=cb_now();
    if(!*deadline&&atomic_load(&audio_waiters))*deadline=now+grace_ms;
    return *deadline&&now>=*deadline;
}
static bool cache_foreground_handoff(bool background,bool cache_urgent,uint64_t *deadline){
    if(!background)return false;
    /* A due heartbeat gets a short drain window, while interactive navigation
       and non-background owners keep their existing priority. */
    if(!*deadline&&(atomic_load(&foreground_waiters)||(!cache_urgent&&atomic_load(&status_waiters))))
        *deadline=cb_now()+750;
    return *deadline&&cb_now()>=*deadline;
}
/* The radio lease must drain every owner, including foreground metadata and
   uploads. Only the owner may close its HTTP/TLS; written audio still takes
   the existing unknown-reply path below instead of discarding its original. */
static bool opportunistic_yield(bool idle,uint64_t until,bool result_status,bool standby_spark){
    return cb_live_radio_paused()||(idle&&
        ((until&&(cb_now()>=until||cb_live_busy()||cb_record_active||cb_cloud_ui_pending()||
            (result_status?(cb_rec_pressed||cb_audio_unsaved||(!standby_spark&&cb_pm_standby_pending())):cb_cloud_events_refresh_pending())))||
            atomic_load(&foreground_waiters)||(cb_pending&&!result_status)||cb_reconfiguring||cb_power_shutting_down()));
}

typedef struct {
    uint64_t prepare_until,cache_until,audio_deadline,cache_deadline;
    unsigned audio_handoff_ms;
    bool background,cache_urgent,opportunistic,result_status,standby_spark,raw_priority;
#ifdef CB_BOARD_V3_NON_TOUCH
    const char *recording;
    size_t recording_length;
    unsigned history_session;
    uint64_t history_check_at,history_handoff_at;
    bool status_post;
#endif
} request_drain_t;
enum { DRAIN_CONNECT, DRAIN_WRITE, DRAIN_READ };
static __attribute__((noinline)) bool request_drain(request_drain_t *d,unsigned step,const char **phase){
    if(d->raw_priority&&live_takes_raw_lane()){*phase="live_priority";return true;}
#ifdef CB_BOARD_V3_NON_TOUCH
    if(d->status_post&&(atomic_load(&history_waiters)||cb_network_receipt_card_waiting())){
        if(!d->history_handoff_at)d->history_handoff_at=cb_now()+750;
        if(cb_now()>=d->history_handoff_at){*phase="history_priority";return true;}
    }
    if(d->history_session){
        if(cb_rec_pressed||cb_record_active||cb_audio_unsaved||cb_pending||cb_live_busy()||
           cb_reconfiguring||cb_power_shutting_down()){*phase="history_cancel";return true;}
        if(cb_now()>=d->history_check_at){
            if(cb_network_spark_http_session(d->recording,d->recording_length)!=d->history_session){
                *phase="history_cancel";return true;
            }
            d->history_check_at=cb_now()+200;
        }
    }
#endif
    if(status_audio_handoff(d->audio_handoff_ms,&d->audio_deadline)){*phase="audio_priority";return true;}
    if(cache_foreground_handoff(d->background,d->cache_urgent,&d->cache_deadline)){*phase="front_priority";return true;}
    if(step==DRAIN_CONNECT&&d->cache_until&&cb_now()>=d->cache_until)return true;
    if(opportunistic_yield(d->opportunistic,d->prepare_until,d->result_status,d->standby_spark))return true;
    if(step!=DRAIN_WRITE&&d->background&&cb_network_defer_background()){*phase="audio_priority";return true;}
    return false;
}
static cJSON *request_mode(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status,bool prepare,uint64_t standby_spark_until,cb_chunk_wait_t *chunk_wait){
    *status=-1;
    uint64_t prepare_until=prepare?cb_now()+8000:0;
    if(cb_live_radio_paused())return NULL;
    if(!cb_cloud_enabled()||!cb_wifi_ready||cb_reconfiguring||cb_power_shutting_down())return NULL;
    if(!cb_cloud_clock_ready()){cb_cloud_transport_error("clock_unverified");return NULL;}
    if(!path||path[0]!='/'||strchr(path,'\r')||strchr(path,'\n'))return NULL;
    if(prepare&&(method!=HTTP_METHOD_POST||strcmp(path,"/handoff/preview")||cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(body,"openIfSingle"))))return NULL;
    const char prefix[]="/v1/recordings/";
    const char *entry=method==HTTP_METHOD_GET&&!strncmp(path,prefix,sizeof(prefix)-1)?path+sizeof(prefix)-1:NULL;
    /* The device makes this request with a one-MiB envelope even when the
       server returns only a few glyphs. Keep the usual bound on all other URLs. */
    size_t id_length=entry?strcspn(entry,"/?"):0;
    const char result_path[]="/screen-result";
    const char *suffix=entry?entry+id_length:NULL;
    bool result_card=id_length>0 && !strncmp(suffix,result_path,sizeof(result_path)-1) &&
        (suffix[sizeof(result_path)-1]==0 || suffix[sizeof(result_path)-1]=='?');
    /* The bare GET is the visible-list metadata read. Foreground cards
       supply their preview query and retain normal priority. */
    const char *query=result_card?suffix+sizeof(result_path)-1:NULL;
    bool result_status=query&&(!*query||!strcmp(query,"?sparkExcerptVersion=1"));
    const char cold_preview[]="?cardPreviewVersion=1&cardLayoutVersion=2&sparkExcerptVersion=1&cardPage=";
    bool visible_preview=query&&!strncmp(query,cold_preview,sizeof(cold_preview)-1);
#ifdef CB_BOARD_V3_NON_TOUCH
    unsigned history_session=0;
    const char native_query[]="?cardPreviewVersion=1&cardLayoutVersion=2&";
    const char *excerpt=query?strstr(query,"&sparkExcerptVersion=1"):NULL;
    if(!visible_preview&&query&&!strncmp(query,native_query,sizeof(native_query)-1)&&
       excerpt&&!strcmp(excerpt,"&sparkExcerptVersion=1")){
        history_session=cb_network_spark_http_session(entry,id_length);
        if(!history_session){*status=CB_CLOUD_LANE_BUSY;return NULL;}
    }
#endif
    const bool standby_spark=standby_spark_until!=0;
    if(standby_spark&&(!result_status||cap>16384))return NULL;
    if(result_status){
        prepare_until=cb_now()+5000;
        if(standby_spark&&standby_spark_until<prepare_until)prepare_until=standby_spark_until;
    }
    if(visible_preview){
        result_status=true; /* Foreground content precedes unrelated queued cloud events. */
        prepare_until=cb_now()+8000;
    }
    if(cap>(result_card?CB_NATIVE_CARD_RESPONSE_MAX:196608u))return NULL;
    bool binary=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    binary=chunk_wait&&chunk_wait->raw;
#endif
    bool audio_upload=method==HTTP_METHOD_PUT && !strncmp(path,prefix,sizeof(prefix)-1) &&
        strstr(path,binary?"/bytes/":"/chunks/");
    if(binary&&(!audio_upload||body||!chunk_wait->raw_bytes||!chunk_wait->raw_sha256))return NULL;
    bool upload_finish=method==HTTP_METHOD_POST&&!strncmp(path,"/v1/recordings/",15)&&
        strlen(path)>7&&!strcmp(path+strlen(path)-7,"/finish");
    bool upload_begin=method==HTTP_METHOD_POST&&!strcmp(path,"/v1/recordings");
    bool audio_waiter=audio_upload||upload_finish||upload_begin;
    bool raw_priority=false,upload_written=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    raw_priority=audio_waiter;
#endif
    bool status_request=!strcmp(path,"/v1/device/status");
    bool realtime=!strcmp(path,"/realtime/sessions"),idle_events=!strncmp(path,"/events?",8);
    bool background=method==HTTP_METHOD_GET&&(strstr(path,"/manifest")||!strncmp(path,"/v1/page-frames/",16)||
        !strncmp(path,"/v1/books/",10)||!strcmp(path,"/v1/device/settings"));
    bool cache_page=method==HTTP_METHOD_GET&&(strstr(path,"/manifest")||!strncmp(path,"/v1/page-frames/",16));
    if(background&&cb_panel_handoff_active()){*status=CB_CLOUD_LANE_BUSY;return NULL;}
    bool cache_urgent=cache_page&&(cb_cloud_events_refresh_pending()||cb_cloud_ui_pending());
    unsigned nav_ms=cache_urgent?cb_cloud_ui_remaining_ms():0;
    uint64_t cache_until=nav_ms?cb_now()+nav_ms:0;
    bool opportunistic=prepare||result_status||idle_events||(background&&!cache_urgent);
    const char *request_kind=prepare?"preheat":!strncmp(path,"/handoff/",9)?"handoff":result_card?"screen":realtime?"realtime":idle_events?"events":strstr(path,"/manifest")?"manifest":strstr(path,"/page-frames/")?"frame":strstr(path,"/recordings")?"audio":!strcmp(path,"/v1/device/status")?"status":"other";
    const char *trace_kind=audio_upload?"audio_chunk":upload_finish?"audio_finish":upload_begin?"audio_begin":request_kind;
    if(raw_priority&&live_takes_raw_lane()){
        *status=CB_CLOUD_LANE_BUSY;
        cb_http_trace_t trace=cb_http_trace_begin();
        cb_http_trace_end(&trace,trace_kind,"live_priority",*status,0);
        return NULL;
    }
    if((!realtime&&cb_live_busy())||(background&&cb_network_defer_background())||opportunistic_yield(opportunistic,prepare_until,result_status,standby_spark)){if(opportunistic)*status=CB_CLOUD_LANE_BUSY;return NULL;}
    bool bounded_status_wait=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    bool status_post=status_request&&method==HTTP_METHOD_POST;
    if(status_post&&status_priority_allowed()){
        /* Rate-limit the wait after either a confirmed response or a priority
           attempt, even when the network cannot deliver a new heartbeat. */
        uint32_t now=(uint32_t)cb_now(),after=atomic_load(&status_priority_after);
        if(!after||(int32_t)(now-after)>=0)
            bounded_status_wait=atomic_compare_exchange_strong(&status_priority_after,&after,now+STATUS_PRIORITY_INTERVAL_MS);
    }
#endif
    atomic_uint *waiters=bounded_status_wait?&status_waiters:&foreground_waiters;
    if(!opportunistic){atomic_fetch_add(waiters,1);cb_live_http_yield();}
    cb_http_trace_t trace=cb_http_trace_begin();
    unsigned lock_wait=opportunistic?0:status_request?(cb_always_on||bounded_status_wait?STATUS_PRIORITY_WAIT_MS:0):6000;
    if(cache_until&&lock_wait>nav_ms)lock_wait=nav_ms;
    if(audio_waiter)atomic_fetch_add(&audio_waiters,1);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(history_session)atomic_fetch_add(&history_waiters,1);
#endif
    bool taken=xSemaphoreTake(transport_lock,pdMS_TO_TICKS(lock_wait))==pdTRUE;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(history_session)atomic_fetch_sub(&history_waiters,1);
#endif
    if(audio_waiter)atomic_fetch_sub(&audio_waiters,1);
    if(!opportunistic)atomic_fetch_sub(waiters,1);
    cb_http_trace_phase(&trace,1);
    if(!taken){if(bounded_status_wait||opportunistic||cache_urgent||!strcmp(request_kind,"audio"))*status=CB_CLOUD_LANE_BUSY;
        if(strcmp(request_kind,"status"))cb_http_trace_end(&trace,trace_kind,"lock_timeout",*status,0);
        return NULL;}
    if(raw_priority&&live_takes_raw_lane()){
        *status=CB_CLOUD_LANE_BUSY;
        xSemaphoreGive(transport_lock);
        cb_http_trace_end(&trace,trace_kind,"live_priority",*status,0);
        return NULL;
    }
    if(cb_live_radio_paused()||(!realtime&&cb_live_busy())||opportunistic_yield(opportunistic,prepare_until,result_status,standby_spark)){if(opportunistic)*status=CB_CLOUD_LANE_BUSY;xSemaphoreGive(transport_lock);return NULL;}
#ifdef CB_BOARD_V3_NON_TOUCH
    if(bounded_status_wait&&!status_priority_allowed()){
        *status=CB_CLOUD_LANE_BUSY;xSemaphoreGive(transport_lock);return NULL;
    }
    bool warm_status=status_request&&http_complete&&cb_now()-http_completed_at<30000;
    audio_write_report_t audio_write={.reused_client=client&&http_complete};
    bool restart_audio_transport=false;
#endif
    http_complete=false;
    const cb_cloud_config_t *config=cb_cloud_config();char url[CB_CLOUD_ORIGIN_BYTES+400],bearer[80];
    int count=snprintf(url,sizeof(url),"%s/api/cloud/device%s",config->base_url,path);
    cJSON *result=NULL;char *encoded=NULL,*response=NULL;const char *phase="prepare";int esp_error=0,tls_result=0,tls_error=0,tls_flags=0,socket_error=0,observed_http=0;int64_t declared=-1;bool deferred=false;
    esp_transport_handle_t preempt_route=NULL;
    if(count<0||(size_t)count>=sizeof(url))goto done;
    snprintf(bearer,sizeof(bearer),"Bearer %s",config->token);
    if(!client){esp_transport_handle_t tls=cb_tls_session_get(config->base_url,cb_now());if(!tls)goto done;esp_http_client_config_t c={.transport=tls,.url=url,.timeout_ms=10000,.is_async=true,.buffer_size=1024,.disable_auto_redirect=true,.crt_bundle_attach=esp_crt_bundle_attach,.keep_alive_enable=true};client=esp_http_client_init(&c);}else if(esp_http_client_set_url(client,url)!=ESP_OK)goto done;
    if(!client)goto done;
    if(raw_priority){
        preempt_route=cb_tls_session_borrow();
        cb_cloud_dial_set_live_preempt(preempt_route,live_takes_raw_lane);
    }
    unsigned connect_budget=realtime?10000:25000;
    if(prepare_until)connect_budget=cb_now()<prepare_until?(unsigned)(prepare_until-cb_now()):0;
    if(cache_until){unsigned left=cb_now()<cache_until?(unsigned)(cache_until-cb_now()):0;if(connect_budget>left)connect_budget=left;}
    if(!connect_budget){deferred=true;goto done;}
    esp_http_client_set_timeout_ms(client,(int)connect_budget);
    if(!realtime&&cb_live_busy())goto done;
    encoded=body?cJSON_PrintUnformatted(body):NULL;if(body&&!encoded)goto done;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(CB_V3_TRACE_AUDIO_SAMPLE)
    mark_sample_request(client,path,audio_upload,binary);
#endif
    esp_http_client_set_method(client,method);esp_http_client_set_header(client,"Authorization",bearer);
    if(esp_http_client_set_header(client,"Content-Type",binary?"application/octet-stream":"application/json")!=ESP_OK)goto done;
    esp_http_client_set_header(client,"X-Continue-Display-Profile",CB_PROFILE);esp_http_client_set_header(client,"X-Continue-Frame-Encoding","rle-v1");
#ifdef CB_BOARD_V3_NON_TOUCH
    const char *capability_header="X-Continue-Raw-Upload",*digest_header="X-Content-SHA256";
    if(upload_begin){
        if(esp_http_client_set_header(client,capability_header,CB_CLOUD_BINARY_UPLOAD_PROTOCOL)!=ESP_OK)goto done;
    }else esp_http_client_delete_header(client,capability_header);
    if(binary){
        if(esp_http_client_set_header(client,digest_header,chunk_wait->raw_sha256)!=ESP_OK)goto done;
    }else esp_http_client_delete_header(client,digest_header);
#endif
    const char *payload=binary?(const char *)chunk_wait->raw:encoded;
    size_t length=binary?chunk_wait->raw_bytes:encoded?strlen(encoded):0;
    if(length>196608)goto done;
    phase="connect";cb_http_trace_phase(&trace,2);
    /* Async TLS yields between handshake steps. The owner closes its own
       socket; no cross-task close or concurrent TLS contexts on this board. */
    uint64_t connect_deadline=cb_now()+connect_budget,live_drain_deadline=0;
    request_drain_t drain={.prepare_until=prepare_until,.cache_until=cache_until,.audio_handoff_ms=status_request?750:0,
        .background=background,.cache_urgent=cache_urgent,.opportunistic=opportunistic,
        .result_status=result_status,.standby_spark=standby_spark,.raw_priority=raw_priority};
#ifdef CB_BOARD_V3_NON_TOUCH
    drain.recording=entry;drain.recording_length=id_length;drain.history_session=history_session;drain.status_post=status_post;
#endif
    do {
        if(request_drain(&drain,DRAIN_CONNECT,&phase)){deferred=true;goto done;}
        if(handoff_expired(realtime,&live_drain_deadline,750))goto done;
        errno=0;esp_error=esp_http_client_open(client,(int)length);
        if(esp_error==ESP_OK)break;
        if(esp_error!=ESP_ERR_HTTP_EAGAIN)goto done;
        if(cb_now()>=connect_deadline){esp_error=ESP_ERR_HTTP_CONNECT;goto done;}
        vTaskDelay(pdMS_TO_TICKS(10));
    } while(true);
    unsigned write_poll_ms=realtime?5000u:1000u,write_block=audio_upload?4096u:1024u;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(raw_priority)write_poll_ms=AUDIO_WRITE_POLL_MS;
    if(audio_upload){
        write_block=AUDIO_WRITE_BLOCK;
        audio_write.outcome="yielded";audio_write.total=length;
    }
#endif
    esp_http_client_set_timeout_ms(client,(int)write_poll_ms);phase="write";cb_http_trace_phase(&trace,3);
    uint64_t deadline=cb_now()+(audio_upload?60000:status_request?30000:12000);
    if(prepare_until&&deadline>prepare_until)deadline=prepare_until;
    if(cache_until&&deadline>cache_until)deadline=cache_until;
    uint64_t last_progress=cb_now();size_t sent=0;
    /* A short in-flight response is cheaper to drain than a new TLS handshake.
       Capture keeps running independently. One budget spans headers and body. */
    unsigned handoff_ms=750;
    while(sent<length&&cb_now()<deadline){
        if(request_drain(&drain,DRAIN_WRITE,&phase)){deferred=true;goto done;}
        if(handoff_expired(realtime,&live_drain_deadline,handoff_ms))goto done;
        size_t remaining=length-sent;errno=0;
        size_t attempt=remaining>write_block?write_block:remaining;
        int n=esp_http_client_write(client,payload+sent,(int)attempt);
        /* IDF async transports return zero for a poll timeout and propagate
           mbedTLS WANT_* without necessarily setting errno. Preserve both the
           pointer and length across waits on this TLS connection. */
        const char *wait_reason=write_wait_reason(n,errno);
        if(wait_reason){
            unsigned stall_ms=12000;
#ifdef CB_BOARD_V3_NON_TOUCH
            if(audio_upload){audio_write.waits++;if(!sent)stall_ms=AUDIO_FIRST_WRITE_MS;}
#endif
            if(cb_now()-last_progress>=stall_ms){
                esp_error=n?n:ESP_ERR_HTTP_EAGAIN;
#ifdef CB_BOARD_V3_NON_TOUCH
                if(audio_upload){audio_write.outcome=wait_reason;restart_audio_transport=true;}
#endif
                goto done;
            }
            vTaskDelay(pdMS_TO_TICKS(10));continue;
        }
        if(n<0 || (size_t)n>attempt){
            esp_error=n;
#ifdef CB_BOARD_V3_NON_TOUCH
            if(audio_upload){audio_write.outcome="write_error";restart_audio_transport=true;}
#endif
            goto done;
        }
        sent+=(size_t)n;last_progress=cb_now();
#ifdef CB_BOARD_V3_NON_TOUCH
        if(audio_upload)audio_write.sent=sent;
#endif
    }
    if(sent!=length){
        if(opportunistic_yield(opportunistic,prepare_until,result_status,standby_spark))deferred=true;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(audio_upload&&!deferred){audio_write.outcome="body_deadline";restart_audio_transport=true;}
#endif
        goto done;
    }
    upload_written=audio_upload||upload_finish||(raw_priority&&upload_begin);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(audio_upload)audio_write.outcome="complete";
    /* Draining an already-sent warm status can be cheaper than another TLS
       handshake. Keep an earlier audio deadline and the live capture deadline. */
    if(warm_status)drain.audio_handoff_ms=4500;
#endif
    if(audio_upload)deadline=cb_now()+12000;
    uint64_t header_deadline=deadline;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(audio_upload&&chunk_wait&&chunk_wait->extended)header_deadline+=8000;
#else
    (void)chunk_wait;
#endif
    /* IDF 5.5.4's setter preserves zero (only init applies its default).
       No-data becomes -ESP_ERR_HTTP_EAGAIN without discarding parser state;
       the outer loop yields and rechecks REC/deadline. Already-ready bytes
       may still drain inside IDF, so this is not a hard real-time guarantee. */
    phase="headers";cb_http_trace_phase(&trace,4);esp_http_client_set_timeout_ms(client,realtime?5000:0);
#ifdef CB_BOARD_V3_NON_TOUCH
    const uint64_t headers_started=cb_now();
#endif
    do {
        if(request_drain(&drain,DRAIN_READ,&phase)){deferred=true;goto done;}
#ifdef CB_BOARD_V3_NON_TOUCH
        if(chunk_wait&&chunk_wait->extended&&cb_now()>=deadline&&
           (atomic_load(&foreground_waiters)||cb_cloud_ui_pending())){
            phase="front_priority";deferred=true;goto done;
        }
#endif
        declared=esp_http_client_fetch_headers(client);
        int observed=esp_http_client_get_status_code(client);if(observed>0)observed_http=observed;
        if(declared!=-ESP_ERR_HTTP_EAGAIN)break;
#ifdef CB_BOARD_V3_NON_TOUCH
        /* Give a fully written original time for its ordinary reply. Only a
           still-silent peer yields to the explicit Sparks preparation window. */
        if(raw_priority&&!observed_http&&cb_now()-headers_started>=2000&&cb_live_spark_prepare_active()){
            phase="spark_prepare";deferred=true;goto done;
        }
#endif
        if(!realtime&&cb_live_busy()){
            if(!live_drain_deadline)live_drain_deadline=cb_now()+handoff_ms;
            if(cb_now()>=live_drain_deadline)goto done;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    } while(cb_now()<header_deadline);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(audio_upload&&chunk_wait){
        chunk_wait->headers_expired=declared==-ESP_ERR_HTTP_EAGAIN&&!observed_http&&cb_now()>=header_deadline;
        chunk_wait->headers_late=declared>=0&&cb_now()>=deadline;
        /* Keep the existing body deadline for promptly returned headers. A late
           reply must still finish within the same bounded extension. */
        if(chunk_wait->headers_late)deadline=header_deadline;
    }
#endif
    if(raw_priority&&live_takes_raw_lane()){phase="live_priority";deferred=true;goto done;}
    bool retry_peer=audio_waiter;
#ifdef CB_BOARD_V3_NON_TOUCH
    /* A completed TLS handshake alone does not establish HTTP reachability.
       A silent status or foreground card must also try the next DNS peer. */
    retry_peer|=status_request||(result_card&&!opportunistic);
#endif
    if(retry_peer&&declared<0&&!observed_http&&!cb_live_busy()&&!cb_live_radio_paused())
        cb_cloud_dial_no_http_reply();
    if(declared<0||declared>(int64_t)cap){if(opportunistic_yield(opportunistic,prepare_until,result_status,standby_spark))deferred=true;goto done;}
    if(declared>32768){handoff_ms=150;if(live_drain_deadline)live_drain_deadline-=600;}
    if(handoff_expired(realtime,&live_drain_deadline,handoff_ms))goto done;
    int code=observed_http;if(code>=300&&code<400){cb_cloud_transport_error("redirect_rejected");goto done;}
    /* fetch_headers reports zero for chunked responses. Their allowed maximum
       is often much larger than the actual Spark or the free PSRAM. */
    const size_t limit=declared>0?(size_t)declared:cap;
    size_t allocated=declared>0||limit<2048?limit:2048;
    phase="allocate_body";response=malloc(allocated+1);if(!response)goto done;
    phase="read_body";cb_http_trace_phase(&trace,5);size_t received=0;
#ifdef CB_BOARD_V3_NON_TOUCH
    /* A verified visible note may need more than the shared 12 s headers/body
       window. Only real bytes on a successful response earn additional time. */
    const uint64_t history_body_limit=history_session&&code==200?cb_now()+30000:0;
#endif
    while(cb_now()<deadline){
        if(request_drain(&drain,DRAIN_READ,&phase)){deferred=true;goto done;}
        if(!realtime&&cb_live_busy()){
            /* A small almost-complete response can keep the warm socket, but
               a stalled body must not delay capture for another full second. */
            uint64_t now=cb_now();
            if(!live_drain_deadline)live_drain_deadline=now+handoff_ms;
            if(now>=live_drain_deadline)goto done;
        }
        if(received==allocated&&allocated<limit){
            size_t next=allocated*2;
            if(next>limit)next=limit;
            char *expanded=realloc(response,next+1);
            if(!expanded){phase="allocate_body";goto done;}
            response=expanded;allocated=next;
        }
        size_t remaining=allocated-received;
        /* At the exact byte bound, let IDF consume a delayed chunk terminator.
           The spare byte catches (and rejects) any excess payload. */
        int read_size=remaining?(int)(remaining>1024?1024:remaining):1;
        int n=esp_http_client_read(client,response+received,read_size);
        if(n==-ESP_ERR_HTTP_EAGAIN){vTaskDelay(pdMS_TO_TICKS(10));continue;}
        if(n<0||(size_t)n>remaining)goto done;
        if(n==0){if(esp_http_client_is_complete_data_received(client))break;goto done;}
        received+=(size_t)n;if(esp_http_client_is_complete_data_received(client))break;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(history_body_limit){
            uint64_t progress_until=cb_now()+6000;
            if(progress_until>history_body_limit)progress_until=history_body_limit;
            if(progress_until>deadline)deadline=progress_until;
        }
#endif
    }
    if(!esp_http_client_is_complete_data_received(client)){if(opportunistic_yield(opportunistic,prepare_until,result_status,standby_spark))deferred=true;goto done;}
    response[received]=0;*status=code;if(received)result=cJSON_ParseWithLength(response,received);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(status_post&&code==200&&cJSON_IsObject(result))
        atomic_store(&status_priority_after,(uint32_t)cb_now()+STATUS_PRIORITY_INTERVAL_MS);
#endif
    /* The manual open/read API leaves nonpersistent connections open locally. */
    if(esp_http_client_is_persistent_connection(client)){
        http_complete=true;http_completed_at=cb_now();snprintf(http_origin,sizeof(http_origin),"%s",config->base_url);
        cb_tls_session_remember();
    }else cb_cloud_tls_discard_http();
    phase="complete";cb_cloud_transport_error(code==401||code==403?"unauthorized":code>=400?"http_failed":"");
done:
    if(preempt_route)cb_cloud_dial_set_live_preempt(preempt_route,NULL);
    if(raw_priority&&*status<0&&live_takes_raw_lane()){phase="live_priority";deferred=true;}
    if(prepare_until&&*status<0&&cb_now()>=prepare_until)deferred=true;
    if(cache_until&&*status<0&&cb_now()>=cache_until)deferred=true;
    if(deferred){*status=CB_CLOUD_LANE_BUSY;esp_error=0;}
    if(*status<0&&upload_written)
        *status=raw_priority&&audio_upload&&deferred?CB_CLOUD_CHUNK_REPLY_DEFERRED:CB_CLOUD_UPLOAD_REPLY_UNKNOWN;
    cb_http_trace_phase(&trace,6);
    if(*status<0&&client&&!deferred){
#ifdef ESP_PLATFORM
        esp_transport_handle_t raw=cb_tls_session_raw();esp_tls_error_handle_t errors=esp_transport_get_error_handle(raw);
        socket_error=esp_transport_get_errno(raw);
        if(errors)tls_result=esp_tls_get_and_clear_last_error(errors,&tls_error,&tls_flags);
#else
        socket_error=esp_http_client_get_errno(client);tls_result=esp_http_client_get_and_clear_last_tls_error(client,&tls_error,&tls_flags);
#endif
        if(!esp_error)esp_error=tls_result;
    }
    bool reset_transport=esp_error==ESP_ERR_HTTP_CONNECT;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(restart_audio_transport&&!deferred){
        /* Incomplete body: the uploader still owns this exact cursor. A new
           connection can replay it after the existing retry delay. */
        if(!cb_live_busy()&&!cb_live_radio_paused())cb_cloud_dial_no_http_reply();
        reset_transport=true;
    }
#endif
    xSemaphoreTake(cb_lock,portMAX_DELAY);snprintf(last_phase,sizeof(last_phase),"%s",phase);last_http=observed_http;last_declared=declared;snprintf(last_request,sizeof(last_request),"%s",request_kind);last_esp_error=esp_error;last_tls_esp_error=tls_result;last_tls_error=tls_error;last_tls_flags=tls_flags;last_socket_errno=socket_error;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(audio_write.outcome)last_audio_write=audio_write;
#endif
    xSemaphoreGive(cb_lock);
    if(*status<0&&client){esp_http_client_cleanup(client);client=NULL;cb_tls_session_close();if(!deferred){if(reset_transport)cb_tls_session_failed();cb_cloud_transport_error("transport_failed");}}
    unsigned available=(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),previous=atomic_load(&min_internal_free);
    if(available<previous)atomic_store(&min_internal_free,available);
    free(response);free(encoded);memset(bearer,0,sizeof(bearer));xSemaphoreGive(transport_lock);
    cb_http_trace_end(&trace,trace_kind,phase,*status,esp_error);
    if(!deferred)cb_network_state_cloud_http(*status);
    return result;
}
cJSON *cb_cloud_request(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){return request_mode(method,path,body,cap,status,false,0,NULL);}
#ifdef CB_BOARD_V3_NON_TOUCH
cJSON *cb_cloud_chunk_request(const char *path,const cJSON *body,size_t cap,int *status,cb_chunk_wait_t *wait){
    wait->headers_expired=false;
    wait->headers_late=false;
    return request_mode(HTTP_METHOD_PUT,path,body,cap,status,false,0,wait);
}
cJSON *cb_cloud_standby_spark_result(const char *path,size_t cap,int *status,uint64_t until){
    return request_mode(HTTP_METHOD_GET,path,NULL,cap,status,false,until,NULL);
}
#endif
cJSON *cb_cloud_prepare_request(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){return request_mode(method,path,body,cap,status,true,0,NULL);}
void cb_cloud_transport_status(cJSON *j){
    cb_cloud_dial_status(j);
    cJSON_AddBoolToObject(j,"cloudClockReady",cb_cloud_clock_ready());
    xSemaphoreTake(cb_lock,portMAX_DELAY);cJSON_AddStringToObject(j,"cloudError",failure);xSemaphoreGive(cb_lock);
    xSemaphoreTake(cb_lock,portMAX_DELAY);cJSON_AddStringToObject(j,"cloudTransportPhase",last_phase);cJSON_AddStringToObject(j,"cloudTransportRequest",last_request);cJSON_AddNumberToObject(j,"cloudTransportHttpStatus",last_http);cJSON_AddNumberToObject(j,"cloudTransportDeclaredBytes",(double)last_declared);cJSON_AddNumberToObject(j,"cloudTransportEspError",last_esp_error);cJSON_AddNumberToObject(j,"cloudTransportTlsEspError",last_tls_esp_error);cJSON_AddNumberToObject(j,"cloudTransportTlsError",last_tls_error);cJSON_AddNumberToObject(j,"cloudTransportTlsFlags",last_tls_flags);cJSON_AddNumberToObject(j,"cloudTransportSocketErrno",last_socket_errno);xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
    xSemaphoreTake(cb_lock,portMAX_DELAY);audio_write_report_t audio=last_audio_write;xSemaphoreGive(cb_lock);
    if(audio.outcome){
        cJSON *write=cJSON_AddObjectToObject(j,"cloudAudioWrite");
        if(write){
            cJSON_AddStringToObject(write,"outcome",audio.outcome);
            cJSON_AddNumberToObject(write,"sentBytes",audio.sent);
            cJSON_AddNumberToObject(write,"bodyBytes",audio.total);
            cJSON_AddNumberToObject(write,"waits",audio.waits);
            cJSON_AddBoolToObject(write,"reusedClient",audio.reused_client);
        }
    }
#endif
    cJSON_AddNumberToObject(j,"cloudLargestInternalBlock",heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    unsigned min=atomic_load(&min_internal_free);if(min==UINT32_MAX)cJSON_AddNullToObject(j,"cloudMinInternalFreeBytes");else cJSON_AddNumberToObject(j,"cloudMinInternalFreeBytes",min);
}
