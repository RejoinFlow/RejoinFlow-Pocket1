#define CB_TEST_LOCKS 1
#define MALLOC_CAP_SPIRAM 4
#include "app.h"
#include "freertos/task.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <stdarg.h>
static int trace_printf(const char *,...);
static void notify_live_worker(TaskHandle_t);
#ifdef CB_BOARD_V3_NON_TOUCH
#define CB_WS_INCREMENTAL_READ 1
static bool expected_receiver=true;
static const char spark_owner[]="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static const char other_spark_owner[]="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
#endif
#define printf trace_printf
#define xTaskNotifyGive notify_live_worker
#include "../main/live_pcm.c"
#undef xTaskNotifyGive
#undef printf
#include "frame_payload.h"
void cb_network_upload_wake(void){}
int cb_selected,cb_display_requested;
atomic_bool cb_display_busy;
char cb_notice[40];
void cb_id(char out[33]){static unsigned seq;snprintf(out,33,"choice_%u",++seq);}
atomic_uint cb_pending;
atomic_bool cb_always_on;
atomic_bool cb_record_active,cb_rec_pressed,cb_record_discard,cb_record_provisional,cb_wifi_ready,cb_reconfiguring;
SemaphoreHandle_t cb_lock=(void *)1;
char cb_boot_id[33]="0123456789abcdef0123456789abcdef",cb_record_id[CB_ID]="turn_a";
char cb_hardware_id[33]="aabbccddeeff";
#include "../main/protocol.c"
#include "cache-events-fixture.h"
static bool navigation_pending;
static bool bundle_installing;
bool cb_bundle_installing(void){return bundle_installing;}
bool cb_cloud_ui_pending(void){return navigation_pending;}
static cb_cloud_config_t config={.version=1,.enabled=1,.base_url="https://cloud.example",.device_id="device_a",.workspace_id="workspace_a"};
static uint64_t now=5000;static unsigned held,takes,packets,bytes,finishes,cancels,attached,closed;static bool connected,wrong_ready;
static unsigned live_wakes;
static void notify_live_worker(TaskHandle_t task){assert(task==worker);live_wakes++;}
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned display_wakes;
void cb_display_notify(void){assert(!held&&published_revision);display_wakes++;}
#endif
static unsigned durable_acks,identity_binds;static bool ack_ok=true;
bool cb_storage_ack(int slot,const cb_record_t *r,const cJSON *receipt){assert(!held);(void)slot;(void)r;(void)receipt;durable_acks++;return ack_ok;}
bool cb_record_ui_identity_locked(const char *id,const char *message){assert(held&&id&&message);identity_binds++;return true;}
bool cb_record_ui_thread_locked(const char *id,const char *thread){assert(held);(void)id;return thread!=NULL;}
bool cb_record_ui_saved_locked(const char *id,const cJSON *receipt){return cb_record_ui_identity_locked(id,cJSON_GetStringValue(cJSON_GetObjectItem(receipt,"messageId")));}
static int connect_code,upgrade_code=101,last_connect_timeout;static bool fail_connect_once;static bool direct_test;static unsigned start_packets,start_text_version;static char start_intent[8];
static bool delay_ready;
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned ready_delay_ms,packets_before_ready;
static uint64_t ready_due;
#endif
static const char direct_ready_event[]="{\"type\":\"ready\",\"sessionId\":\"session_a\",\"recordingId\":\"record_a\",\"textPreviewVersion\":1}";
static bool trace_ready;
static bool hold_finish,spawn_successor,successor_provisional,successor_failed,blocked_final_read;
static bool inject_blocked_final;
static uint64_t finish_at,commit_at,committed_at;
static unsigned end_after_packets,bytes_at_finish;
static bool upload_allowed=true,probe_publish,published_uninitialized,reject_answer_publish;
static bool ticket_reading_expected=true;
static bool start_append,start_task_question;
static unsigned ticket_calls,ticket_failures;static int ticket_failure_code=-1;
static bool pause_ticket,pause_after_pcm;
static cb_record_ui_t ui={.phase=CB_UI_RECORDING,.follow=true,.id="turn_a"};
static char wire[76001];static size_t wire_size,wire_pos;static const char *ready_event="{\"type\":\"ready\",\"sessionId\":\"session_a\"}";
static void enqueue(const char *value){assert(strlen(value)<sizeof(wire));strcpy(wire,value);wire_size=strlen(value);wire_pos=0;}
typedef struct {char event[32],id[CB_ID];uint64_t elapsed;unsigned revision;} trace_event_t;
static trace_event_t traces[256];static unsigned trace_count;
static int trace_printf(const char *format,...){
 char line[2048];va_list ap;va_start(ap,format);int n=vsnprintf(line,sizeof(line),format,ap);va_end(ap);
 if(!strncmp(line,"CB_METRIC ",10)){
  cJSON *j=cJSON_Parse(line+10);assert(j);const char *event=cJSON_GetStringValue(cJSON_GetObjectItem(j,"event"));
  if(event){assert(trace_count<sizeof(traces)/sizeof(*traces));trace_event_t *t=&traces[trace_count++];strcpy(t->event,event);strcpy(t->id,cJSON_GetStringValue(cJSON_GetObjectItem(j,"recordingId")));t->elapsed=(uint64_t)cJSON_GetNumberValue(cJSON_GetObjectItem(j,"elapsedMs"));t->revision=(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItem(j,"revision"));}
  cJSON_Delete(j);
 }
 fputs(line,stdout);return n;
}
static unsigned trace_events(const char *event){unsigned n=0;for(unsigned i=0;i<trace_count;i++)if(!strcmp(traces[i].event,event))n++;return n;}
uint64_t cb_now(void){return now;}
void cb_network_wake(void){assert(!held);}
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){
 (void)ticks;assert(h==cb_lock&&!held);
 /* This is the exact scheduling boundary at which an already-awake worker
    could observe the session before the producer acquires the UI lock. */
 if(probe_publish)for(unsigned i=0;i<2;i++)if(atomic_load(&sessions[i].state)==1&&sessions[i].generation!=preview_generation)published_uninitialized=true;
 held=1;takes++;return 1;
}
void xSemaphoreGive(SemaphoreHandle_t h){assert(h==cb_lock&&held);held=0;}
static bool cloud_enabled=true;
bool cb_cloud_enabled(void){return cloud_enabled;}
bool cb_settings_upload_allowed(void){return upload_allowed;}
bool cb_cloud_clock_ready(void){return true;}
const cb_cloud_config_t *cb_cloud_config(void){return &config;}
bool cb_cloud_origin(const char *s,char host[CB_CLOUD_ORIGIN_BYTES],unsigned *port){assert(!strcmp(s,config.base_url));strcpy(host,"cloud.example");*port=443;return true;}
bool cb_power_shutting_down(void){return false;}
bool cb_pm_standby_pending(void){return false;}
void cb_pm_work_begin(void){}
void cb_pm_work_end(void){}
cb_record_ui_t cb_record_ui_snapshot(void){assert(!held);return ui;}
bool cb_record_ui_answer_current_locked(const char *id,const char *question){assert(held);return !reject_answer_publish&&ui.ask&&ui.follow&&!ui.history&&!ui.failure&&ui.phase>=CB_UI_RECEIVED&&ui.phase<CB_UI_FAILED&&!strcmp(ui.id,id)&&!strcmp(ui.message,question);}
void cb_record_ui_history_locked(bool history){assert(held);ui.history=history;}
void cb_record_ui_preview_changed_locked(void){assert(held);ui.revision++;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_record_ui_foreground_spark_locked(const char *recording){
    assert(held);
    return ui.home_spark&&ui.follow&&!ui.actions&&!ui.history&&!ui.failure&&
        !strcmp(ui.id,recording)&&((ui.card&&ui.focused)||(ui.home_local&&cb_selected==CB_LOCAL_SPARK));
}
void cb_record_ui_home_live_locked(const char *id){
    assert(held&&id[0]);
    if(ui.home_local&&ui.follow&&!strcmp(id,ui.id)){ui.home_local=false;ui.card=true;}
}
void cb_record_ui_reading_text_locked(const char *id){assert(held&&id[0]);}
#endif
static bool pump_test_status,drop_test_status,refresh_test_status;
static const char *status_head_fragment="";
void vTaskDelay(uint32_t n){now+=n;
 if(pump_test_status){pump_test_status=false;service_parked_status();}
 if(commit_at&&now>=commit_at){commit_at=0;committed_at=now;cb_record_provisional=false;cb_live_committed();}}
int xTaskCreate(void (*fn)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **out){(void)fn;(void)name;(void)stack;(void)arg;(void)priority;*out=(void *)1;return 1;}
cJSON *cb_cloud_request(esp_http_client_method_t method,const char *path,const cJSON *body,size_t cap,int *status){assert(method==HTTP_METHOD_POST&&!strcmp(path,"/realtime/sessions")&&cap==8192);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(body,"recordingId")),"record_a"));const cJSON *reading=cJSON_GetObjectItem(cJSON_GetObjectItem(body,"context"),"reading");if(ticket_reading_expected){assert(reading&&!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(reading,"excerpt")),"A"));}else assert(!reading);if(reading){assert(cJSON_IsString(cJSON_GetObjectItem(reading,"bookVersion"))&&cJSON_IsNumber(cJSON_GetObjectItem(reading,"page")));assert(!cJSON_GetObjectItem(reading,"frameSha256"));}ticket_calls++;if(pause_ticket){pause_ticket=false;cb_live_radio_pause(true);*status=-1;return NULL;}if(ticket_failures){ticket_failures--;*status=ticket_failure_code;return NULL;}*status=200;return cJSON_Parse("{\"id\":\"session_a\",\"wsPath\":\"/api/cloud/device/realtime/ws?ticket=one_use_ticket\"}");}
static bool warm_http,other_owner,pause_on_acquire;
static unsigned speculative_acquires,warm_only_adapters;
bool cb_cloud_tls_acquire(unsigned timeout){
 if(pause_on_acquire){pause_on_acquire=false;cb_live_radio_pause(true);}
 if(!timeout){speculative_acquires++;return !other_owner&&!connected;}
 assert(timeout<=6000&&!connected);return true;
}
void cb_cloud_tls_release(void){assert(!connected);}
esp_transport_handle_t cb_tls_session_get(const char *origin,uint64_t clock){assert(!strcmp(origin,config.base_url)&&clock==now);attached++;return (void *)2;}
void cb_tls_session_remember(void){}
esp_transport_handle_t cb_tls_session_borrow(void){return (void *)2;}
bool cb_cloud_tls_reusable(void){return warm_http;}
void cb_cloud_tls_discard_http(void){}
esp_transport_handle_t cb_tls_upgrade_parent(esp_transport_handle_t t,const char *h,int p,bool r){assert(t==(void *)2&&!strcmp(h,"cloud.example")&&p==443&&r==warm_http);return t;}
void cb_tls_upgrade_warm_only(esp_transport_handle_t t){assert(t==(void *)2&&warm_http);warm_only_adapters++;}
void cb_tls_upgrade_diagnostics(esp_transport_handle_t t,int *c,int *r,int *w,unsigned *n){(void)t;*c=*r=*w=0;*n=0;}
void cb_tls_upgrade_window(esp_transport_handle_t adapter,uint64_t deadline,bool (*cancel)(void *),void *ctx){(void)adapter;(void)ctx;assert(!deadline || cancel);}
unsigned cb_tls_upgrade_connect_ms(esp_transport_handle_t t){(void)t;return 0;}
bool cb_tls_upgrade_reused(esp_transport_handle_t t){(void)t;return false;}
esp_transport_handle_t esp_transport_ssl_init(void){return (void *)2;}
esp_transport_handle_t esp_transport_ws_init(esp_transport_handle_t parent){assert(parent==(void *)2);return (void *)3;}
int esp_crt_bundle_attach(void *c){(void)c;return ESP_OK;}
void esp_transport_ssl_crt_bundle_attach(esp_transport_handle_t t,esp_err_t (*attach)(void *)){assert(t==(void *)2&&attach==esp_crt_bundle_attach);attached++;}
int esp_transport_ws_set_config(esp_transport_handle_t t,const esp_transport_ws_config_t *c){assert(t==(void *)3&&!c->propagate_control_frames);if(direct_test)assert((!strcmp(c->ws_path,"/api/cloud/device/realtime/direct")||!strcmp(c->ws_path,"/api/cloud/device/realtime/direct?connectionVersion=1")||!strcmp(c->ws_path,"/api/cloud/device/realtime/direct?connectionVersion=1&idleStatus=1"))&&c->auth&&!strcmp(c->auth,"Bearer synthetic"));else assert(!strcmp(c->ws_path,"/api/cloud/device/realtime/ws?ticket=one_use_ticket")&&!c->auth);return ESP_OK;}
int esp_transport_connect(esp_transport_handle_t t,const char *host,int port,int timeout){assert(t==(void *)3&&!strcmp(host,"cloud.example")&&port==443&&timeout>0&&timeout<=LIVE_CONNECT_BUDGET_MS);last_connect_timeout=timeout;if(fail_connect_once){fail_connect_once=false;now+=30;return -1;}if(connect_code<0){now+=(unsigned)timeout;return connect_code;}connected=true;if(direct_test){wire_size=wire_pos=0;return 0;}enqueue(wrong_ready?"{\"type\":\"ready\",\"sessionId\":\"other\"}":ready_event);return 0;}
int esp_transport_ws_get_upgrade_request_status(esp_transport_handle_t t){(void)t;return upgrade_code;}
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned delayed_final_ms,navigate_after_finish_ms;
static bool queue_receive_fixture;
static uint64_t resume_inbound_at;
static unsigned fixture_pcm,fixture_sliced_reads,fixture_pcm_during_gap;
static bool fixture_ack_read,fixture_final_read,fixture_words_sent;
static unsigned blocked_after_packets;
static uint64_t blocked_at;
static bool reopen_writable,preview_seen_while_blocked;

int esp_transport_poll_write(esp_transport_handle_t t,int timeout){
 assert(t==(void *)2&&timeout==0);
 if(!blocked_after_packets||packets<blocked_after_packets)return 1;
 assert(packets==blocked_after_packets);
 if(!blocked_at){
  blocked_at=now;
  enqueue("{\"type\":\"text_preview\",\"recordingId\":\"record_a\",\"font\":\"mono24-v1\",\"revision\":1,\"omittedChars\":0,\"text\":\"A\",\"final\":false}");
 }
 if(published_revision==1)preview_seen_while_blocked=true;
 if(!reopen_writable||now-blocked_at<100)return 0;
 blocked_after_packets=0;
 return 1;
}
#endif
int esp_transport_poll_read(esp_transport_handle_t t,int timeout){
 (void)t;
 if(end_after_packets&&packets==end_after_packets){
  end_after_packets=0;
  cb_live_end(false);
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(queue_receive_fixture&&fixture_ack_read&&!fixture_words_sent&&wire_pos==wire_size){
    fixture_words_sent=true;
    enqueue("{\"type\":\"text_preview\",\"recordingId\":\"record_a\",\"font\":\"mono24-v1\",\"revision\":1,\"omittedChars\":0,\"text\":\"A\",\"final\":false}");
 }
 if(ready_due){
    assert(packets==packets_before_ready);
    if(now>=ready_due){ready_due=0;enqueue(direct_ready_event);}
 }
 if(finish_at&&navigate_after_finish_ms&&now-finish_at>=navigate_after_finish_ms){
    navigate_after_finish_ms=0;ui.follow=false;
 }
 if(finish_at&&delayed_final_ms&&now-finish_at>=delayed_final_ms){
    delayed_final_ms=0;enqueue("{\"type\":\"finished\",\"recordingId\":\"record_a\"}");
 }
#endif
 if(blocked_final_read||wire_pos<wire_size)return 1;
 now+=timeout;return 0;
}
int esp_transport_read(esp_transport_handle_t t,char *out,int cap,int timeout){
 (void)t;
 if(blocked_final_read){assert(timeout==0);blocked_final_read=false;return -1;}
 size_t n=wire_size-wire_pos;if(n>(size_t)cap)n=(size_t)cap;if(n>3998)n=3998;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(queue_receive_fixture){
  if(strstr(wire,"\"type\":\"ack\"")){
   assert(timeout==25);fixture_sliced_reads++;
   if(wire_pos&&now<resume_inbound_at){now+=(unsigned)timeout;return 0;}
   if(!wire_pos&&n>8)n=8;
   if(wire_pos+n==wire_size)fixture_ack_read=true;
  }else if(strstr(wire,"\"type\":\"text_preview\"")){
   assert(timeout==0);
  }else{
   assert(timeout==3000);
   if(strstr(wire,"\"type\":\"finished\""))fixture_final_read=true;
  }
 }
#endif
 memcpy(out,wire+wire_pos,n);wire_pos+=n;return (int)n;
}
int esp_transport_ws_get_read_opcode(esp_transport_handle_t t){(void)t;return WS_TRANSPORT_OPCODES_TEXT;}
int esp_transport_ws_get_read_payload_len(esp_transport_handle_t t){(void)t;return (int)wire_size;}
bool esp_transport_ws_get_fin_flag(esp_transport_handle_t t){(void)t;return true;}
#ifdef CB_BOARD_V3_NON_TOUCH
static void queue_receive_fixture_packet(const char *data,int size){
 const uint8_t *packet=(const uint8_t *)data;
 if(fixture_ack_read)assert(fixture_words_sent&&published_revision==1);
 unsigned offset=fixture_pcm*(CB_LIVE_PCM_BYTES/2);
 assert(size==CB_LIVE_WIRE_BYTES&&packet[0]==fixture_pcm&&!packet[1]&&!packet[2]&&!packet[3]);
 assert(packet[4]==(uint8_t)offset&&packet[5]==(uint8_t)(offset>>8)&&!packet[6]&&!packet[7]);
 for(int i=8;i<size;i++)assert(packet[i]==0x40+fixture_pcm);
 if(!fixture_pcm){
  resume_inbound_at=now+100;
  enqueue("{\"type\":\"ack\",\"sequence\":0}");
 }else if(now<resume_inbound_at)fixture_pcm_during_gap++;
 fixture_pcm++;
}
#endif
int esp_transport_ws_send_raw(esp_transport_handle_t t,int opcode,const char *input,int size,int timeout){(void)timeout;assert(t==(void *)3);char *data=(char *)input;char first=data[0];data[0]^=0x5a;data[0]^=0x5a;assert(data[0]==first);/* IDF masks mutable input in place. */
 if(direct_test&&strstr(data,"\"type\":\"status\"")){
  cJSON *j=cJSON_ParseWithLength(data,size);assert(j);
  unsigned seq=(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItem(j,"seq"));
  assert(cJSON_GetNumberValue(cJSON_GetObjectItem(j,"after"))==42);
  assert(cJSON_IsObject(cJSON_GetObjectItem(j,"input")));cJSON_Delete(j);
  char response[256];snprintf(response,sizeof(response),"{\"type\":\"status_reply\",\"seq\":%u,\"result\":{\"ok\":true},\"refresh\":%s%s}",drop_test_status?seq+1:seq,refresh_test_status?"true":"false",status_head_fragment);
  enqueue(response);return size;
 }
 if(direct_test&&strstr(data,"\"type\":\"start\"")){cJSON *j=cJSON_ParseWithLength(data,size);assert(j);const cJSON *body=cJSON_GetObjectItem(j,"input");start_append=cJSON_HasObjectItem(body,"appendRecordingId");start_task_question=cJSON_HasObjectItem(body,"taskQuestionToken");start_text_version=cJSON_HasObjectItem(body,"textPreviewVersion")?(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItem(body,"textPreviewVersion")):0;assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(body,"recordingId")),"record_a"));const char *intent=cJSON_GetStringValue(cJSON_GetObjectItem(body,"captureIntent"));snprintf(start_intent,sizeof(start_intent),"%s",intent?intent:"");start_packets++;cJSON_Delete(j);if(!delay_ready)enqueue(wrong_ready?"{\"type\":\"ready\",\"sessionId\":\"session_a\",\"recordingId\":\"wrong\"}":trace_ready?"{\"type\":\"ready\",\"sessionId\":\"session_a\",\"recordingId\":\"record_a\",\"latencyTraceVersion\":1}":direct_ready_event);}else if((opcode&15)==WS_TRANSPORT_OPCODES_BINARY){assert(size>=10&&size<=6408);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(queue_receive_fixture)queue_receive_fixture_packet(data,size);
#endif
 packets++;bytes+=(unsigned)size-8;
 if(delay_ready){
    delay_ready=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(ready_delay_ms){ready_due=now+ready_delay_ms;packets_before_ready=packets;}
    else
#endif
        enqueue(direct_ready_event);
 }
 }else if(!strcmp(data,"{\"type\":\"finish\"}")){finishes++;finish_at=now;bytes_at_finish=bytes;
 if(spawn_successor){cb_record_t next={.id="record_b"};cb_live_begin(&next,"turn_a",1);uint8_t pcm[6400];memset(pcm,0x62,sizeof(pcm));cb_live_feed(pcm,sizeof(pcm));cb_record_provisional=successor_provisional;if(commit_at)commit_at=now+2000;if(successor_failed)cb_live_end(true);}
 if(hold_finish){wire_size=wire_pos=0;blocked_final_read=inject_blocked_final;}else enqueue("{\"type\":\"finished\",\"recordingId\":\"record_a\"}");
}else{assert(!strcmp(data,"{\"type\":\"cancel\"}"));cancels++;}return size;}
/* Fake the TLS record boundary and backpressure, not an always-successful WS. */
static unsigned short_mode,write_calls,write_limit;static bool sink_only;static uint8_t emitted[16400];static size_t emitted_size;
void esp_fill_random(void *out,size_t n){memset(out,0xa7,n);}
int esp_transport_write(esp_transport_handle_t t,const char *data,int size,int timeout){
 assert(t==(void *)2&&size>0&&timeout>0&&timeout<=1000);write_calls++;
 if(write_limit)assert((unsigned)size<=write_limit);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(blocked_after_packets&&!emitted_size&&((unsigned char)data[0]&15)==WS_TRANSPORT_OPCODES_BINARY&&
    !esp_transport_poll_write(t,0))return 0;
#endif
 if(short_mode==7&&((unsigned char)data[0]&15)==WS_TRANSPORT_OPCODES_BINARY)return 0;
 if(short_mode==4&&write_calls<=3){errno=ENOMEM;return -1;}
 if(short_mode==5){errno=ECONNRESET;return -1;}
 if(short_mode==6)return -1;
 if(short_mode==2)return -123;
 if(short_mode==3)return ESP_TLS_ERR_SSL_WANT_WRITE;
 if(short_mode==1&&write_calls==2)return ESP_TLS_ERR_SSL_WANT_WRITE;
 if(short_mode==1&&write_calls==3)return ESP_TLS_ERR_SSL_WANT_READ;
 if(short_mode==1&&write_calls==4)return 0;
 int n=size;if(short_mode==1&&n>4096)n=4096;
 assert(emitted_size+(size_t)n<=sizeof(emitted));memcpy(emitted+emitted_size,data,n);emitted_size+=(size_t)n;
 if(emitted_size>=6){
  size_t header=(emitted[1]&127)==126?8:6,payload=header==8?((size_t)emitted[2]<<8)|emitted[3]:emitted[1]&127;
  assert((emitted[0]&128)&&(emitted[1]&128));
  if(emitted_size==header+payload&&!sink_only){char decoded[16385];for(size_t i=0;i<payload;i++)decoded[i]=(char)(emitted[header+i]^emitted[header-4+i%4]);decoded[payload]=0;esp_transport_ws_send_raw((void *)3,emitted[0],decoded,(int)payload,timeout);if(pause_after_pcm&&(emitted[0]&15)==WS_TRANSPORT_OPCODES_BINARY){pause_after_pcm=false;cb_live_radio_pause(true);}emitted_size=0;}
 }
 return n;
}
static void test_short_writes(void){
 uint8_t input[6408],original[6408];for(unsigned i=0;i<sizeof(input);i++)input[i]=(uint8_t)i;memcpy(original,input,sizeof(input));
 cb_ws_write_stats_t stats;sink_only=true;short_mode=1;write_calls=0;emitted_size=0;
 assert(cb_ws_write_all((void *)2,2,input,sizeof(input),3000,0,&stats)==sizeof(input));
 assert(stats.partial==1&&stats.retries==3&&emitted_size==6416&&write_calls==5);
 assert(emitted[0]==0x82&&emitted[1]==0xfe&&emitted[2]==25&&emitted[3]==8);
 for(size_t i=0;i<sizeof(input);i++)assert((emitted[i+8]^emitted[4+i%4])==input[i]);
 assert(!memcmp(input,original,sizeof(input)));
 short_mode=2;emitted_size=0;assert(cb_ws_write_all((void *)2,2,input,6408,3000,0,&stats)==-1&&stats.last==-123&&!emitted_size);
 short_mode=3;uint64_t start=now;assert(cb_ws_write_all((void *)2,2,input,6408,10,0,&stats)==-1&&now-start==10&&!emitted_size);
 short_mode=4;emitted_size=0;write_calls=0;assert(cb_ws_write_all((void *)2,2,input,6408,3000,0,&stats)==6408&&stats.retries==3&&stats.last_errno==ENOMEM&&emitted_size==6416);
 short_mode=5;emitted_size=0;write_calls=0;assert(cb_ws_write_all((void *)2,2,input,6408,3000,0,&stats)==-1&&stats.last_errno==ECONNRESET&&write_calls==1&&!emitted_size);
 short_mode=6;emitted_size=0;write_calls=0;assert(cb_ws_write_all((void *)2,2,input,6408,3000,0,&stats)==-1&&stats.last_errno==0&&write_calls==1&&!emitted_size);
 assert(cb_ws_write_all((void *)2,1,input,16385,3000,0,&stats)==-1);
 short_mode=1;write_limit=1024;write_calls=0;emitted_size=0;
 assert(cb_ws_write_all((void *)2,2,input,sizeof(input),3000,write_limit,&stats)==sizeof(input));
 assert(stats.partial==0&&stats.retries==3&&write_calls==10&&emitted_size==6416);
 assert(emitted[0]==0x82&&emitted[1]==0xfe&&emitted[2]==25&&emitted[3]==8);
 for(size_t i=0;i<sizeof(input);i++)assert((emitted[i+8]^emitted[4+i%4])==input[i]);
 write_limit=0;
 short_mode=0;sink_only=false;emitted_size=0;
 puts("PASS WS TLS short-write recovery: one masked frame, 4096 + WANT_WRITE + WANT_READ + timeout + remainder; immutable PCM, exact bytes, bounded failure");
}
int esp_transport_close(esp_transport_handle_t t){assert(t==(void *)3);connected=false;closed++;return 0;}
int esp_transport_destroy(esp_transport_handle_t t){assert(t==(void *)2||t==(void *)3);return 0;}
int mbedtls_sha256(const unsigned char *input,size_t n,unsigned char *out,int is224){assert(!is224);BCRYPT_ALG_HANDLE a=NULL;BCRYPT_HASH_HANDLE h=NULL;assert(!BCryptOpenAlgorithmProvider(&a,BCRYPT_SHA256_ALGORITHM,NULL,0));assert(!BCryptCreateHash(a,&h,NULL,0,NULL,0,0));assert(!BCryptHashData(h,(PUCHAR)input,(ULONG)n,0));assert(!BCryptFinishHash(h,out,32,0));BCryptDestroyHash(h);BCryptCloseAlgorithmProvider(a,0);return 0;}
int mbedtls_base64_decode(unsigned char *out,size_t cap,size_t *n,const unsigned char *input,size_t size){DWORD actual=(DWORD)cap;if(!CryptStringToBinaryA((const char *)input,(DWORD)size,CRYPT_STRING_BASE64,out,&actual,NULL,NULL))return -1;*n=actual;return 0;}
static void test_failed_audio_sent_trace(void){
 cb_live_service_config(NULL);atomic_store(&direct_supported,true);direct_test=trace_ready=true;
 wrong_ready=delay_ready=false;strcpy(config.token,"synthetic");ui.phase=CB_UI_RECORDING;ui.follow=true;strcpy(ui.id,"turn_a");
 for(unsigned mode=0;mode<2;mode++){
  for(unsigned i=0;i<2;i++)atomic_store(&sessions[i].state,0);
  cb_record_t record={.id="record_a"};cb_live_begin(&record,"turn_a",0);
  uint8_t pcm[6400];memset(pcm,0x34,sizeof(pcm));cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);
  short_mode=mode?0:7;emitted_size=0;write_calls=0;unsigned before=trace_events("sent");
  run(&sessions[0]);
  if(!mode){assert(failure_stage==F_WRITE_AUDIO&&!sent_bytes&&write_result==0&&write_retries);assert(trace_events("sent")==before);}
  else assert(session_phase==7&&sent_bytes==sizeof(pcm)&&trace_events("sent")==before+1);
 }
 short_mode=0;direct_test=trace_ready=false;
 puts("PASS packet.sent requires successful complete frame: stalled audio retains raw and emits no sent event; successful packet emits exactly once");
}
static cJSON *preview_fill(unsigned revision,unsigned char fill){uint8_t *frame=malloc(CB_FRAME_WIRE_BYTES);memset(frame,fill,CB_FRAME_WIRE_BYTES);memcpy(frame,"CTF2",4);for(unsigned i=0;i<4;i++)frame[4+i]=(uint8_t)(revision>>(8*i));uint8_t hash[32];char hex[65];mbedtls_sha256(frame+8,CB_FRAME_BYTES,hash,0);for(unsigned i=0;i<32;i++)snprintf(hex+2*i,3,"%02x",hash[i]);DWORD size=0;CryptBinaryToStringA(frame,CB_FRAME_WIRE_BYTES,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,NULL,&size);char *encoded=malloc(size);assert(CryptBinaryToStringA(frame,CB_FRAME_WIRE_BYTES,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded,&size));cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"type","preview");cJSON_AddStringToObject(j,"recordingId","record_a");cJSON_AddStringToObject(j,"frame",encoded);cJSON_AddStringToObject(j,"sha256",hex);cJSON_AddNumberToObject(j,"revision",revision);free(frame);free(encoded);return j;}
static cJSON *preview_fixture(unsigned revision){return preview_fill(revision,0x5a);}
static void paged_fixture(live_t *s,unsigned revision,unsigned page,unsigned first,unsigned count){
 cJSON *j=preview_fill(revision,(unsigned char)(0x30+page));
 cJSON_AddNumberToObject(j,"pageIndex",page);cJSON_AddNumberToObject(j,"firstPage",first);cJSON_AddNumberToObject(j,"pageCount",count);cJSON_AddNumberToObject(j,"totalPages",first+count);
 preview_event(s,j);cJSON_Delete(j);
}
static void test_pages(live_t *s){
 s->generation=atomic_load(&generation);preview_generation=s->generation;strcpy(s->record.id,"record_a");strcpy(s->turn,"turn_a");
 ui.follow=true;ui.phase=CB_UI_RECORDING;ui.history=false;strcpy(ui.id,"turn_a");
 memset(page_revision,0,sizeof(page_revision));preview_revision=published_revision=selected_revision=0;page_follow=true;now+=2000;
 paged_fixture(s,10,2,0,3);cb_live_preview_poll();assert(selected_page==2&&page_count==3);
 paged_fixture(s,10,1,0,3);paged_fixture(s,10,0,0,3);assert(page_revision[0]==10&&page_revision[1]==10);
 assert(cb_live_preview_key("left",false)&&selected_page==1&&ui.history);
 uint8_t *frame=calloc(1,CB_FRAME_BYTES);assert(cb_live_preview_frame(frame,"turn_a")&&frame[160*66]==0x31);
 paged_fixture(s,11,3,0,4);cb_live_preview_poll();assert(selected_page==1&&!page_follow);
 assert(cb_live_preview_frame(frame,"turn_a")&&frame[160*66]==0x31);
 paged_fixture(s,12,9,2,8);assert(selected_page==1);assert(cb_live_preview_frame(frame,"turn_a")&&frame[160*66]==0x31); // pinned pixels survive ring reuse
 unsigned accepted=preview_revision;paged_fixture(s,13,10,0,11);assert(preview_revision==accepted); // over-cap rejected
 paged_fixture(s,12,2,2,8);assert(cb_live_preview_key("right",false)&&selected_page==2);
 paged_fixture(s,11,2,2,8);assert(preview_revision==12); // stale revision
 selected_page=9;assert(cb_live_preview_key("right",false)&&page_follow&&!ui.history);
 ui.follow=false;assert(!cb_live_preview_key("left",false));free(frame);
 puts("PASS paginated live cards: equal-revision pages, frozen history pixels, bounded ring, no auto-jump, explicit follow resume, stale/oversize rejection");
}
static void text_fixture(live_t *s,unsigned revision,const char *text,bool final){
 cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"recordingId",s->record.id);cJSON_AddStringToObject(j,"font","mono24-v1");cJSON_AddNumberToObject(j,"revision",revision);cJSON_AddNumberToObject(j,"omittedChars",0);cJSON_AddStringToObject(j,"text",text);cJSON_AddBoolToObject(j,"final",final);
 text_event(s,j,"text_preview");cJSON_Delete(j);
}
static live_t *begin_text_fixture(void){
 cb_record_t record={.id="record_a"};atomic_store(&sessions[0].state,0);cb_live_begin(&record,"turn_a",0);live_t *s=&sessions[0];assert(s->state==1);
 s->text_mode=true;atomic_store(&text_active,true);
 uint8_t glyphs[2*77]={0};glyphs[0]='A';glyphs[4]=12;glyphs[77]='B';glyphs[81]=12;assert(cb_text_card_glyphs(text_card,glyphs,sizeof(glyphs)));assert(cb_text_card_context(text_card,"",""));return s;
}
static void test_text_publication(void){
 uint64_t prior_now=now;now=100;ui.follow=true;ui.history=false;ui.phase=CB_UI_RECORDING;strcpy(ui.id,"turn_a");cb_record_active=true;
 live_t *s=begin_text_fixture();assert(!preview_published);
#ifdef CB_BOARD_V3_NON_TOUCH
 unsigned wakes=display_wakes;
#endif
 /* First words are ready before even the first 600 ms window has elapsed. */
 unsigned changed=ui.revision;text_fixture(s,1,"A",false);assert(published_revision==1&&ui.revision==changed+1&&preview_published==now);
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(display_wakes==wakes+1);
#endif
 cb_live_preview_poll();assert(ui.revision==changed+1);
 changed=ui.revision;cb_live_preview_poll();assert(ui.revision==changed);
 now+=10;text_fixture(s,2,"AB",false);cb_live_preview_poll();assert(published_revision==1&&ui.revision==changed);
 now=699;cb_live_preview_poll();assert(published_revision==1);now=700;cb_live_preview_poll();assert(published_revision==2&&ui.revision==changed+1);
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(display_wakes==wakes+1);
#endif
 /* Release keeps the final replacement eligible, even just after a partial. */
 now++;text_fixture(s,3,"A",false);cb_live_preview_poll();assert(published_revision==2);cb_live_end(false);cb_record_active=false;ui.phase=CB_UI_SAVED;
 changed=ui.revision;text_fixture(s,4,"AB",true);assert(published_revision==4&&ui.revision==changed+1&&text_card->final);cb_live_preview_poll();assert(ui.revision==changed+1);
 changed=ui.revision;text_fixture(s,4,"AB",true);text_fixture(s,5,"A",true);cb_live_preview_poll();assert(preview_revision==4&&ui.revision==changed);now++;cb_live_preview_poll();assert(ui.revision==changed);
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(display_wakes==wakes+2);
#endif
 /* A new recording has its own immediate first publication; the old socket
    cannot replace it even when both sessions share the same turn/record ID. */
 live_t old=*s;now+=10;ui.phase=CB_UI_RECORDING;cb_record_active=true;s=begin_text_fixture();assert(!preview_published&&!published_revision);
 text_fixture(s,1,"A",false);cb_live_preview_poll();assert(published_revision==1&&preview_published==now);
 text_fixture(&old,99,"B",true);assert(preview_revision==1&&!text_card->final);
 /* An explicit history page stays selected when the final text is published. */
 char passage[702];memset(passage,'A',700);passage[700]=0;text_fixture(s,2,passage,false);now+=600;cb_live_preview_poll();assert(published_revision==2&&page_total==2&&selected_page==1);
 assert(cb_live_preview_key("left",false)&&selected_page==0&&ui.history&&!page_follow);
 passage[700]='B';passage[701]=0;now++;text_fixture(s,3,passage,true);cb_live_preview_poll();assert(published_revision==3&&selected_page==0&&text_card->page==0&&ui.history&&!page_follow);
 cb_live_end(false);s=begin_text_fixture();changed=ui.revision;ui.follow=false;text_fixture(s,1,"A",false);cb_live_preview_poll();assert(!published_revision&&ui.revision==changed);
 ui.follow=true;ui.phase=CB_UI_FAILED;text_fixture(s,2,"AB",true);assert(!preview_revision&&!published_revision);ui.phase=CB_UI_RECORDING;text_fixture(s,3,"A",false);assert(published_revision==3);
 /* The compatibility bitmap channel still waits its full two-second window. */
 cb_live_end(false);atomic_store(&s->state,0);cb_record_t record={.id="record_a"};now=100;cb_live_begin(&record,"turn_a",0);s=&sessions[0];cJSON *bitmap=preview_fixture(1);preview_event(s,bitmap);cJSON_Delete(bitmap);cb_live_preview_poll();assert(!published_revision);
 now=1999;cb_live_preview_poll();assert(!published_revision);now=2000;cb_live_preview_poll();assert(published_revision==1);changed=ui.revision;cb_live_preview_poll();assert(ui.revision==changed);
 cb_live_end(false);now=prior_now+10000;
 puts("PASS immediate first/final text: 600ms intermediate coalescing, one final publication after release, new-record reset, stale session/follow/phase gates, history selection preserved, bitmap 2s compatibility, snapshot outside lock");
}

static void test_empty_text_and_timing(void){
 now+=100;ui.follow=true;ui.history=false;ui.phase=CB_UI_RECORDING;strcpy(ui.id,"turn_a");strcpy(cb_record_id,"turn_a");cb_record_active=true;
 live_t *s=begin_text_fixture();unsigned first=trace_events("first_text"),shown=trace_events("displayed"),final=trace_events("final_text"),final_shown=trace_events("final_displayed");
 unsigned revision=ui.revision,drawn=drawn_revision,drawn_gen=drawn_generation;
 text_fixture(s,1,"",false);text_fixture(s,2,"\n",false);text_fixture(s,3," \t\r\n\xc2\xa0\xe3\x80\x80\xe2\x80\x8b",false);cb_live_preview_poll();
 assert(!preview_revision&&!published_revision&&!first_preview_seen&&!first_preview_ms&&!cb_live_preview_ready()&&ui.revision==revision);
 assert(trace_events("first_text")==first&&trace_events("displayed")==shown&&drawn_revision==drawn&&drawn_generation==drawn_gen);
#ifdef CB_BOARD_V3_NON_TOUCH
 ui.home_local=true;ui.card=false;ui.phase=CB_UI_SAVED;
#endif
 now+=100;text_fixture(s,4,"A",false);assert(cb_live_preview_ready());cb_live_preview_poll();assert(published_revision==4&&cb_live_preview_ready());
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(ui.card&&!ui.home_local);
#endif
 assert(first_preview_ms==100&&trace_events("first_text")==first+1&&ui.revision==revision+1);
 unsigned query_revision=ui.revision;for(unsigned i=0;i<3;i++)assert(cb_live_preview_ready());
 assert(drawn_revision==drawn&&drawn_generation==drawn_gen&&ui.revision==query_revision&&!first_displayed_seen);
 strcpy(cb_record_id,"other_turn");assert(!cb_live_preview_ready());strcpy(cb_record_id,"turn_a");
 uint8_t *frame=calloc(1,CB_FRAME_BYTES);assert(cb_live_preview_frame(frame,"turn_a"));cb_live_preview_shown(true);assert(trace_events("displayed")==shown+1);
 now++;text_fixture(s,5,"",false);text_fixture(s,6,"\n",true);cb_live_preview_poll();assert(preview_revision==4&&published_revision==4&&!strcmp(text_card->text,"A")&&!text_card->final&&ui.revision==query_revision);
 assert(trace_events("final_text")==final&&trace_events("final_displayed")==final_shown);
 now++;text_fixture(s,7,"AB",true);cb_live_preview_poll();assert(published_revision==7&&trace_events("final_text")==final+1);
 /* A readiness query and a failed refresh are not display receipts. */
 assert(cb_live_preview_ready());cb_live_preview_shown(false);assert(trace_events("final_displayed")==final_shown);
 assert(cb_live_preview_frame(frame,"turn_a"));cb_live_preview_shown(true);cb_live_preview_shown(true);assert(trace_events("final_displayed")==final_shown+1&&final_displayed_revision==7);
 assert(!strcmp(traces[trace_count-1].id,"record_a")&&traces[trace_count-1].elapsed==102);
 cb_live_end(false);s=begin_text_fixture();text_fixture(s,1,"",true);cb_live_preview_poll();assert(!cb_live_preview_ready()&&!preview_revision&&!first_preview_seen&&!first_displayed_seen);
 atomic_store(&text_supported,true);assert(cb_live_text_expected());text_negotiated=true;atomic_store(&text_active,false);assert(!cb_live_text_expected());text_negotiated=false;atomic_store(&text_active,true);upload_allowed=false;assert(!cb_live_text_expected());upload_allowed=true;error("test_error");assert(!cb_live_text_expected());strcpy(cb_record_id,"new_turn");assert(cb_live_text_expected());strcpy(cb_record_id,"turn_a");last_error[0]=0;
 cb_wifi_ready=false;assert(!cb_live_text_expected());cb_wifi_ready=true;atomic_store(&asr_missing,true);assert(!cb_live_text_expected());atomic_store(&asr_missing,false);atomic_store(&text_supported,false);assert(!cb_live_text_expected());
 cb_live_end(false);free(frame);
 puts("PASS blank text: no first-text/display/publication, true first words immediate, empty final preserves real body, readiness is read-only/current-turn, one exact final display trace");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void test_spark_text_seen(void){
    ui=(cb_record_ui_t){.follow=true,.new_spark=true,.phase=CB_UI_RECORDING,.id="turn_a"};
    cb_record_active=true;
    live_t *s=begin_text_fixture();
    strcpy(s->record.id,s->turn);strcpy(s->record.owner,spark_owner);
    uint8_t *frame=calloc(1,CB_FRAME_BYTES);assert(frame);
    text_fixture(s,1," ",false);
    assert(!cb_live_preview_frame(frame,s->turn)&&!cb_live_spark_text_seen(spark_owner,s->turn));
    text_fixture(s,2,"AB",false);
    assert(cb_live_preview_frame(frame,s->turn));
    assert(!cb_live_spark_text_seen(spark_owner,s->turn));
    cb_live_preview_shown(false);
    assert(!cb_live_spark_text_seen(spark_owner,s->turn));
    expected_receiver=false;
    cb_live_preview_shown(true);
    assert(!cb_live_spark_text_seen(spark_owner,s->turn));
    expected_receiver=true;
    assert(cb_live_preview_frame(frame,s->turn));
    cb_live_preview_shown(true);
    assert(cb_live_spark_text_seen(spark_owner,s->turn));
    assert(!cb_live_spark_text_seen(other_spark_owner,s->turn));
    assert(!cb_live_spark_text_seen(spark_owner,"other"));
    cb_live_end(false);cb_record_active=false;ui=(cb_record_ui_t){0};free(frame);
}
#endif
static void test_session_publication(void){
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);sessions[0].text_mode=true;
 cb_record_t record={.id="init_record"};probe_publish=true;published_uninitialized=false;
 cb_live_begin(&record,"turn_a",0);probe_publish=false;
 assert(!published_uninitialized&&sessions[0].state==1&&!sessions[0].text_mode&&sessions[0].generation==preview_generation);
 cb_live_end(true);atomic_store(&sessions[0].state,0);
 puts("PASS session publication: worker cannot observe active session before all text/generation state is initialized");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void test_first_pcm_wake(void){
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
 cb_record_t record={.id="record_a"};cb_live_begin(&record,"turn_a",0);
 unsigned wakes=live_wakes;
 uint8_t pcm[CB_LIVE_PCM_BYTES]={0};
 cb_live_queue_t *queue=&sessions[0].queue;
 cb_live_feed(pcm,sizeof(pcm)-2);assert(live_wakes==wakes&&!queue->head);
 cb_live_feed(pcm,2);assert(live_wakes==wakes+1&&queue->head==1);
 cb_live_feed(pcm,sizeof(pcm));assert(live_wakes==wakes+1&&queue->head==2);
 cb_live_end(true);atomic_store(&sessions[0].state,0);
 puts("PASS V3 live scheduling: first complete PCM packet wakes worker once, no early or repeat wake");
}
#endif
static void test_bootstrap_capabilities(void){
 ticket_reading_expected=false;
 cb_record_provisional=cb_record_discard=false;cb_wifi_ready=true;worker_busy=false;
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
 atomic_store(&service_known,false);atomic_store(&direct_supported,false);atomic_store(&text_supported,false);
 cb_record_t record={.id="record_a"};cb_live_begin(&record,"turn_a",0);live_t *s=&sessions[0];
 uint8_t pcm[6400];memset(pcm,0x31,sizeof(pcm));cb_live_feed(pcm,sizeof(pcm));
 assert(!s->direct&&wait_network(s)&&!cb_live_busy()&&s->queue.total==sizeof(pcm));
 now+=1000;cJSON *cap=cJSON_Parse("{\"directRealtimeVersion\":1,\"textPreviewVersion\":1,\"asrConfigured\":true}");
 cb_live_service_config(cap);cJSON_Delete(cap);assert(!wait_network(s)&&!s->queue.failed);
 cb_live_end(false);direct_test=true;short_mode=0;emitted_size=0;strcpy(config.token,"synthetic");
 unsigned calls=ticket_calls,prior_bytes=bytes;run(s);
 assert(s->direct&&direct_active&&ticket_calls==calls&&start_text_version==1&&bytes==prior_bytes+sizeof(pcm)&&session_phase==7);
 /* Missing service discovery is bounded and cannot lose the queued PCM. */
 atomic_store(&s->state,0);atomic_store(&service_known,false);atomic_store(&direct_supported,false);atomic_store(&text_supported,false);
 cb_live_begin(&record,"turn_a",0);s=&sessions[0];cb_live_feed(pcm,sizeof(pcm));assert(wait_network(s));
 now+=3999;assert(wait_network(s));now++;assert(!wait_network(s)&&!s->queue.failed&&s->queue.total==sizeof(pcm));
 cb_live_end(false);direct_test=false;calls=ticket_calls;run(s);assert(ticket_calls==calls+1&&session_phase==7);
 atomic_store(&s->state,0);cb_live_service_config(NULL);cb_live_begin(&record,"turn_a",0);assert(!wait_network(&sessions[0]));cb_live_end(true);atomic_store(&sessions[0].state,0);
 ticket_reading_expected=true;
 puts("PASS cold capture: PCM queues during bounded status negotiation, late capabilities choose direct text on first turn, legacy/timeout retains audio and has no repeated gate");
}
static void test_finish_drains_tail(void){
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
 cb_record_provisional=cb_record_discard=false;cb_wifi_ready=true;
 direct_test=true;strcpy(config.token,"synthetic");atomic_store(&direct_supported,true);
 cb_record_t record={.id="record_a"};cb_live_begin(&record,"turn_a",0);
 live_t *s=&sessions[0];
 uint8_t pcm[CB_LIVE_PCM_BYTES+26];memset(pcm,0x41,sizeof(pcm));cb_live_feed(pcm,sizeof(pcm));
 unsigned prior_bytes=bytes,prior_finishes=finishes;
 /* After sending the full packet, the worker peeks an empty queue. The
    producer publishes the tail when the worker next polls the socket. */
 end_after_packets=packets+1;
 run(s);
 assert(!connected&&!end_after_packets&&session_phase==7&&finishes==prior_finishes+1);
 assert(bytes_at_finish==prior_bytes+sizeof(pcm)&&bytes==bytes_at_finish);
 assert(s->queue.tail==2&&s->queue.head==2);
 atomic_store(&s->state,0);direct_test=false;
 puts("PASS WSS sends the final partial PCM packet before finish when capture ends after an empty consumer peek");
}

static void test_finish_handoff(void){
 direct_test=true;strcpy(config.token,"synthetic");atomic_store(&direct_supported,true);short_mode=0;emitted_size=0;wrong_ready=false;cb_wifi_ready=true;
 for(unsigned mode=0;mode<7;mode++){
  cb_record_provisional=cb_record_discard=false;atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);atomic_store(&producing,-1);
  cb_record_t record={.id="record_a"};cb_live_begin(&record,"turn_a",0);live_t *s=&sessions[0];uint8_t pcm[6400];memset(pcm,0x41,sizeof(pcm));cb_live_feed(pcm,sizeof(pcm));
  unsigned ends=trace_events("capture_end");now+=40;cb_live_end(false);assert(trace_events("capture_end")==ends&&s->ended_at-s->started==40);
  hold_finish=mode!=5;inject_blocked_final=mode==4;spawn_successor=mode!=3;successor_provisional=mode==1||mode==6;successor_failed=mode==2;commit_at=mode==6?1:0;
  unsigned start_trace=trace_count;run(s);assert(!connected&&trace_events("capture_end")==ends+1&&s->end_traced);
  unsigned capture_trace=start_trace;while(capture_trace<trace_count&&strcmp(traces[capture_trace].event,"capture_end"))capture_trace++;assert(capture_trace<trace_count&&traces[capture_trace].elapsed==40&&!strcmp(traces[capture_trace].id,"record_a"));
  bool traced_finish=false;for(unsigned i=start_trace;i<trace_count;i++)if(!strcmp(traces[i].event,"finish_sent")){assert(traces[i].elapsed>=40&&!strcmp(traces[i].id,"record_a"));traced_finish=true;}assert(traced_finish);
  if(mode==0||mode>=4){assert((mode==6?now-committed_at<=1501:now-finish_at<=1500)&&!failure_stage&&!last_error[0]);assert(sessions[1].queue.total==6400&&!sessions[1].queue.failed);size_t n=0;const uint8_t *packet=cb_live_queue_peek(&sessions[1].queue,&n);assert(packet&&n==6408&&!memcmp(packet+8,"bbbb",4));session_error(s,"old_late_error");assert(!last_error[0]);}
  else {assert(now-finish_at>=35000&&failure_stage==F_FINISH_TIMEOUT);if(mode==3)assert(!strcmp(last_error,"preview_interrupted_raw_retained"));}
  assert(s->queue.total==6400&&!memcmp(pcm,"AAAA",4));cb_record_provisional=false;
  cb_live_end(true);hold_finish=spawn_successor=successor_provisional=successor_failed=inject_blocked_final=false;
 }
 /* A generation that has failed while sampling still keeps its PCM owned
    until end, and end schedules worker-side tracing instead of logging here. */
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);cb_record_t record={.id="record_a"};cb_live_begin(&record,"turn_a",0);live_t *s=&sessions[0];atomic_store(&s->state,3);atomic_store(&s->queue.failed,true);unsigned ends=trace_events("capture_end");now+=9;cb_live_end(false);assert(s->state==2&&trace_events("capture_end")==ends);trace_capture_end(s);assert(trace_events("capture_end")==ends+1);
 direct_test=false;cb_record_provisional=false;atomic_store(&s->state,0);atomic_store(&sessions[1].state,0);
 puts("PASS segment finish handoff: confirmed queued successor gets 1500ms grace, provisional/failed/missing successors retain 35s final budget, original PCM and successor errors isolated, producer traces deferred");
}

#ifdef CB_BOARD_V3_NON_TOUCH
static void test_slow_ready_one_pcm_packet(void){
 const cb_record_ui_t previous_ui=ui;
 const bool prior_direct=direct_supported,prior_persistent=persistent_supported,prior_direct_test=direct_test;
 direct_supported=direct_test=persistent_supported=true;
 cb_record_active=cb_record_provisional=cb_record_discard=false;cb_wifi_ready=true;
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
 ui=(cb_record_ui_t){.phase=CB_UI_RECORDING,.follow=true,.id="turn_a"};
 cb_record_t record={.id="record_a"};
 cb_live_begin(&record,"turn_a",0);
 uint8_t pcm[CB_LIVE_PCM_BYTES]={0};
 for(unsigned i=0;i<3;i++)cb_live_feed(pcm,sizeof(pcm));
 cb_live_end(false);
 unsigned before=packets;delay_ready=true;ready_delay_ms=400;
 run(&sessions[0]);
 assert(!ready_due&&!delay_ready&&packets_before_ready==before+1&&packets==before+3&&session_phase==7);
 ready_delay_ms=0;
 if(parked_ws)parked_close();
 direct_supported=prior_direct;persistent_supported=prior_persistent;direct_test=prior_direct_test;
 ui=previous_ui;atomic_store(&sessions[0].state,0);
 puts("PASS V3 waits after one optimistic PCM packet until the realtime service is ready");
}
static void test_receive_slice_with_pcm(void){
 const cb_record_ui_t previous_ui=ui;
 const bool prior_direct=direct_supported,prior_persistent=persistent_supported;
 const bool prior_direct_test=direct_test,prior_text=text_supported;
 direct_supported=direct_test=true;persistent_supported=false;
 cb_record_active=cb_record_provisional=cb_record_discard=false;cb_wifi_ready=true;
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
 ui=(cb_record_ui_t){.phase=CB_UI_RECORDING,.follow=true,.id="turn_a"};
 cb_record_t record={.id="record_a"};
 cb_live_begin(&record,"turn_a",0);
 uint8_t glyph[77]={'A',0,0,0,12};
 assert(cb_text_card_glyphs(text_card,glyph,sizeof(glyph))&&cb_text_card_context(text_card,"",""));
 text_supported=true;
 uint8_t pcm[CB_LIVE_PCM_BYTES];
 for(unsigned i=0;i<8;i++){memset(pcm,0x40+i,sizeof(pcm));cb_live_feed(pcm,sizeof(pcm));}
 cb_live_end(false);
 fixture_pcm=fixture_sliced_reads=fixture_pcm_during_gap=0;
 fixture_ack_read=fixture_final_read=fixture_words_sent=false;queue_receive_fixture=true;
 unsigned previous_finish=finishes,previous_bytes=bytes;
 uint64_t began=now;
 run(&sessions[0]);
 assert(session_phase==7&&fixture_pcm==8&&bytes-previous_bytes==8*CB_LIVE_PCM_BYTES);
 assert(fixture_pcm_during_gap>0&&fixture_sliced_reads>=2&&fixture_ack_read&&published_revision==1);
 assert(finishes==previous_finish+1&&fixture_final_read&&now-began<1000);
 queue_receive_fixture=false;direct_supported=prior_direct;persistent_supported=prior_persistent;
 direct_test=prior_direct_test;text_supported=prior_text;ui=previous_ui;atomic_store(&sessions[0].state,0);
 puts("PASS V3 streams exact queued PCM during a partial ACK and publishes the waiting transcript before the next audio write");
}
static void test_receive_while_pcm_blocked(void){
 const cb_record_ui_t previous_ui=ui;
 const bool prior_direct=direct_supported,prior_persistent=persistent_supported;
 const bool prior_direct_test=direct_test,prior_text=text_supported;
 const unsigned prior_trace_count=trace_count;
 direct_supported=direct_test=text_supported=true;persistent_supported=false;
 cb_record_active=cb_record_provisional=cb_record_discard=false;cb_wifi_ready=true;
 for(unsigned attempt=0;attempt<2;attempt++){
  atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
  ui=(cb_record_ui_t){.phase=CB_UI_RECORDING,.follow=true,.id="turn_a"};
  cb_record_t record={.id="record_a"};
  cb_live_begin(&record,"turn_a",0);
  uint8_t glyph[77]={'A',0,0,0,12};
  assert(cb_text_card_glyphs(text_card,glyph,sizeof(glyph))&&cb_text_card_context(text_card,"",""));
  uint8_t pcm[CB_LIVE_PCM_BYTES*2]={0};
  cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);
  unsigned previous_bytes=bytes,previous_finishes=finishes,previous_wakes=display_wakes;
  blocked_after_packets=packets+1;blocked_at=0;reopen_writable=!attempt;preview_seen_while_blocked=false;
  run(&sessions[0]);
  assert(blocked_at&&preview_seen_while_blocked&&first_preview_ms&&published_revision==1&&display_wakes==previous_wakes+1);
  if(reopen_writable){
   assert(!failure_stage&&session_phase==7&&finishes==previous_finishes+1);
   assert(bytes==previous_bytes+sizeof(pcm)&&atomic_load(&sessions[0].queue.tail)==2);
  }else{
   assert(failure_stage==F_WRITE_AUDIO&&finishes==previous_finishes);
   assert(now-blocked_at>=5000&&now-blocked_at<5100);
   assert(bytes==previous_bytes+CB_LIVE_PCM_BYTES&&atomic_load(&sessions[0].queue.tail)==1);
  }
  blocked_after_packets=0;
 }
 direct_supported=prior_direct;persistent_supported=prior_persistent;direct_test=prior_direct_test;
 text_supported=prior_text;ui=previous_ui;atomic_store(&sessions[0].state,0);
 trace_count=prior_trace_count;
 puts("PASS V3 publishes first words while the next PCM frame is blocked, then resumes or times out without consuming unsent audio");
}
static void test_foreground_spark_wifi_recovery(void){
 const cb_record_ui_t previous_ui=ui;
 bool prior_direct=direct_supported,prior_save=save_supported,prior_test=direct_test;
 direct_test=direct_supported=save_supported=true;
 cb_record_t record={.id="record_a"};
 uint8_t pcm[358];memset(pcm,0x41,sizeof(pcm));
 for(unsigned scenario=0;scenario<4;scenario++){
  cb_wifi_ready=false;cb_record_active=cb_record_provisional=false;
  sessions[0].state=sessions[1].state=0;
  ui=(cb_record_ui_t){.home_spark=true,.focused=true,.card=true,.follow=true,.phase=CB_UI_SAVED,.id="turn_a"};
  cb_live_begin(&record,"turn_a",0);cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);
  live_t *s=&sessions[0];
  assert(wait_network(s)&&!cb_live_busy()&&s->queue.total==sizeof(pcm));
  now+=scenario==2?4000:500;
  if(scenario==1)ui.follow=false;
  if(scenario==3)atomic_fetch_add(&generation,1);
  cb_wifi_ready=true;
  assert(!wait_network(s));
  if(scenario==0){
   unsigned before=bytes;
   assert(!s->queue.failed&&!service_session(s)&&bytes-before==sizeof(pcm));
  }else assert(s->queue.failed);
 }
 sessions[0].state=0;direct_test=prior_test;direct_supported=prior_direct;save_supported=prior_save;ui=previous_ui;
 puts("PASS released foreground Spark recovers buffered speech after Wi-Fi wake; timeout, navigation and successor yield to durable upload");
}
static void test_foreground_spark_finish(void){
 cb_record_ui_t previous=ui;
 int previous_selection=cb_selected;
 direct_test=true;strcpy(config.token,"synthetic");
 atomic_store(&direct_supported,true);short_mode=0;emitted_size=0;
 cb_pending=12;
 for(unsigned mode=0;mode<5;mode++){
  cb_record_provisional=cb_record_discard=false;
  atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);atomic_store(&producing,-1);
  ui=(cb_record_ui_t){.home_spark=true,.follow=true,.focused=mode!=1,.card=mode!=1,
      .home_local=mode==1,.phase=CB_UI_SAVED,.id="turn_a"};
  cb_selected=mode==1?CB_LOCAL_SPARK:0;
  cb_wifi_ready=false;
  cb_record_t record={.id="record_a"};cb_live_begin(&record,"turn_a",0);live_t *s=&sessions[0];
  assert(s->offline_start);
  uint8_t pcm[6400];memset(pcm,0x41,sizeof(pcm));cb_live_feed(pcm,sizeof(pcm));
  cb_wifi_ready=true;cb_live_end(false);
  finish_at=0;hold_finish=true;
  delayed_final_ms=mode==4?0:2800;
  navigate_after_finish_ms=mode==2?1900:0;
  if(mode==3)strcpy(ui.id,"different-turn");
  unsigned handoffs=trace_events("raw_upload_handoff");
  run(s);
  assert(finish_at&&!connected&&s->queue.total==sizeof(pcm)&&!s->audio_ack);
  if(mode<=1){
   assert(session_phase==7&&now-finish_at>=2800&&trace_events("raw_upload_handoff")==handoffs);
  }else if(mode==4){
   assert(failure_stage==F_FINISH_TIMEOUT&&now-finish_at>=35000&&
       trace_events("raw_upload_handoff")==handoffs);
  }else{
   assert(now-finish_at<2800&&trace_events("raw_upload_handoff")==handoffs+1);
  }
  delayed_final_ms=navigate_after_finish_ms=0;
 }
 hold_finish=false;finish_at=0;cb_pending=0;ui=previous;
 cb_selected=previous_selection;direct_test=false;
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
 puts("PASS V3 Spark WSS: exact current Spark/cloud final survives pending raw audio; navigation and other turns release the lane; normal deadline and originals preserved");
}
#endif

void cb_tls_session_failed(void){}
static void test_live_saves(void){
 cb_record_t record={.id="durable_1",.owner="owner",.bytes=6400,.duration_ms=200};strcpy(record.context.kind,"inspiration");memset(record.hash,'a',64);
 cb_record_extra_t extra={.session_id="durable_turn",.session_ended=true};
 cb_live_persisted(2,&record,&extra,NULL);char *packet=live_save_packet(record.id);assert(packet);
 cJSON *end=cJSON_Parse(packet),*save=cJSON_GetObjectItem(end,"save"),*http=cb_upload_metadata(&record,&extra,NULL,true);cb_upload_add_raw_proof(http,&record,true);
 assert(cJSON_Compare(save,http,true));free(packet);cJSON_Delete(end);cJSON_Delete(http);
 cJSON *event=cJSON_CreateObject();cJSON_AddStringToObject(event,"recordingId",record.id);cJSON *receipt=cJSON_AddObjectToObject(event,"receipt");
 cJSON_AddStringToObject(receipt,"id",record.id);cJSON_AddStringToObject(receipt,"status","draft");cJSON_AddNumberToObject(receipt,"bytes",record.bytes);cJSON_AddStringToObject(receipt,"hash",record.hash);cJSON_AddStringToObject(receipt,"messageId","message_1");
 unsigned before=durable_acks,bindings=identity_binds;cb_record_t result;
 live_save_receipt(record.id,event);assert(!cb_live_saved_poll("owner",&result)&&durable_acks==before);
 cJSON_SetValuestring(cJSON_GetObjectItem(receipt,"status"),"saved");cJSON_SetValuestring(cJSON_GetObjectItem(receipt,"hash"),"bad");live_save_receipt(record.id,event);assert(!cb_live_saved_poll("owner",&result)&&durable_acks==before);
 cJSON_SetValuestring(cJSON_GetObjectItem(receipt,"hash"),record.hash);live_save_receipt("other",event);assert(!cb_live_saved_poll("owner",&result));
 live_save_receipt(record.id,event);worker_busy=true;assert(cb_live_saved_poll("owner",&result));assert(durable_acks==before+1&&identity_binds==bindings+1&&!strcmp(result.id,record.id));worker_busy=false;
 live_save_receipt(record.id,event);assert(!cb_live_saved_poll("owner",&result)&&durable_acks==before+1);
 cb_live_persisted(2,&record,&extra,NULL);packet=live_save_packet(record.id);free(packet);live_save_receipt(record.id,event);assert(!cb_live_saved_poll("different_owner",&result)&&durable_acks==before+1);
 cb_live_persisted(2,&record,&extra,NULL);packet=live_save_packet(record.id);free(packet);live_save_receipt(record.id,event);ack_ok=false;assert(!cb_live_saved_poll("owner",&result)&&identity_binds==bindings+1);ack_ok=true;
 cJSON_Delete(event);
 /* A full receipt mailbox cannot evict a confirmed save to admit more metadata. */
 for(int i=0;i<10;i++){snprintf(record.id,sizeof(record.id),"bounded_%d",i);cb_live_persisted(i,&record,&extra,NULL);}
 assert(!live_save_packet("bounded_0"));packet=live_save_packet("bounded_9");assert(packet);free(packet);
 for(int i=0;i<4;i++){free(live_saves[i].packet);cJSON_Delete(live_saves[i].receipt);memset(&live_saves[i],0,sizeof(live_saves[i]));}
 puts("PASS WSS saved receipts: shared HTTP metadata, strict identity/hash/status, duplicate/owner rejection, flash ACK failure retains original, drain during next live capture, bounded metadata");
}


static void test_answer_fast_path(void){
 ui=(cb_record_ui_t){.ask=true,.follow=true,.phase=CB_UI_TEXT_READY,.id="turn_a",.message="question_a"};
 strcpy(preview_owner,ui.id);answer_revision=0;answer_message[0]=0;worker_busy=false;
 uint32_t codes[]={'A','I',0x56de,0x7b54};uint8_t glyphs[4*77]={0};
 for(unsigned i=0;i<4;i++){for(unsigned j=0;j<4;j++)glyphs[i*77+j]=(uint8_t)(codes[i]>>(j*8));glyphs[i*77+4]=codes[i]<128?12:24;}
 DWORD count=0;CryptBinaryToStringA(glyphs,sizeof(glyphs),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,NULL,&count);char *encoded=malloc(count);assert(CryptBinaryToStringA(glyphs,sizeof(glyphs),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded,&count));
 cJSON *reply=cJSON_Parse("{\"recordingId\":\"turn_a\",\"messageId\":\"question_a\",\"ai\":{\"state\":\"done\",\"messageId\":\"answer_a\",\"textPreview\":{\"version\":1,\"font\":\"mono24-v1\",\"revision\":8,\"final\":true,\"text\":\"A\",\"glyphs\":[]}}}");assert(reply);
 cJSON *p=cJSON_GetObjectItem(cJSON_GetObjectItem(reply,"ai"),"textPreview");cJSON_AddItemToArray(cJSON_GetObjectItem(p,"glyphs"),cJSON_CreateString(encoded));free(encoded);
 cb_text_card_t *before=text_card;
 ui.follow=false;assert(!cb_live_answer_result(reply)&&text_card==before);ui.follow=true;
 ui.ask=false;assert(!cb_live_answer_result(reply)&&text_card==before);ui.ask=true;
 ui.history=true;assert(!cb_live_answer_result(reply)&&text_card==before);ui.history=false;
 strcpy(ui.id,"new_record");assert(!cb_live_answer_result(reply)&&text_card==before);strcpy(ui.id,"turn_a");
 cJSON_ReplaceItemInObjectCaseSensitive(p,"text",cJSON_CreateString("B"));assert(!cb_live_answer_result(reply)&&text_card==before);
 cJSON_ReplaceItemInObjectCaseSensitive(p,"text",cJSON_CreateString("A"));
 cJSON *rich=cJSON_Parse("{\"version\":1,\"rows\":[{\"start\":1,\"end\":1,\"kind\":\"heading\",\"indent\":0,\"bold\":[]}]} ");cJSON_AddItemToObject(p,"richText",rich);
 assert(!cb_live_answer_result(reply)&&text_card==before&&cb_live_answer_revision("turn_a")==0);
 cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(rich,"rows"),0),"start"),0);
 reject_answer_publish=true;assert(!cb_live_answer_result(reply)&&text_card==before);reject_answer_publish=false;
 assert(cb_live_answer_result(reply)&&text_card!=before&&!strcmp(text_card->text,"A")&&!strcmp(text_card->title,"AI回答"));
 assert(text_card->rich&&text_card->rows[0].kind==1&&!text_card->ask&&text_card->page==0&&!text_card->follow&&cb_live_answer_revision("turn_a")==8&&cb_live_answer_revision("other")==0);
 unsigned asr_shown=trace_events("displayed"),asr_final=trace_events("final_displayed");uint8_t *answer_frame=calloc(1,CB_FRAME_BYTES);assert(answer_frame&&cb_live_preview_frame(answer_frame,"turn_a"));cb_live_preview_shown(true);cb_live_preview_shown(true);free(answer_frame);
 assert(trace_events("answer_displayed")==1&&trace_events("displayed")==asr_shown&&trace_events("final_displayed")==asr_final);
 unsigned visual=ui.revision;assert(!cb_live_answer_result(reply)&&ui.revision==visual);
 cJSON_Delete(reply);puts("PASS answer fast path: complete card validates before replacement, exact question identity, no note/browse/new-record steal, answer label, first page, duplicate suppression");
}


static void test_conversation_window(void){
 ui=(cb_record_ui_t){.ask=true,.follow=true,.focused=true,.phase=CB_UI_TEXT_READY,.id="turn_a",.message="question_a"};
 atomic_store(&card_supported,true);card_revision[0]=0;card_requested_page=-1;worker_busy=false;strcpy(preview_owner,ui.id);
 const uint32_t labels[]={0x8bf7,0x9009,0x62e9,0x8bed,0x97f3,0x8865,0x5145,0x6309,0x4f4f,0x8bf4,0x8bdd};
 uint8_t raw[(95+sizeof(labels)/sizeof(*labels))*77]={0};
 for(unsigned i=0;i<95;i++){raw[i*77]=(uint8_t)(32+i);raw[i*77+4]=12;}
 raw[('A'-32)*77+5]=raw[('1'-32)*77+5]=0x80;
 for(unsigned i=0;i<sizeof(labels)/sizeof(*labels);i++){
  uint8_t *glyph=raw+(95+i)*77;
  glyph[0]=(uint8_t)labels[i];glyph[1]=(uint8_t)(labels[i]>>8);glyph[4]=24;
 }
 DWORD size=0;CryptBinaryToStringA(raw,sizeof(raw),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,NULL,&size);char *encoded=malloc(size);assert(encoded&&CryptBinaryToStringA(raw,sizeof(raw),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded,&size));
 cJSON *root=cJSON_Parse("{\"recordingId\":\"turn_a\",\"messageId\":\"question_a\",\"cardPreview\":{\"version\":1,\"font\":\"mono24-v1\",\"title\":\"Conversation\",\"firstPage\":10,\"totalPages\":30,\"page\":13,\"final\":false,\"baseRevision\":\"\",\"glyphs\":[]}}");
 cJSON *p=cJSON_GetObjectItem(root,"cardPreview");char revision[65];memset(revision,'a',64);revision[64]=0;cJSON_AddStringToObject(p,"revision",revision);
 char body[2048]="question\nAI answer";for(unsigned i=2;i<88;i++)strcat(body,"\nline");cJSON_AddStringToObject(p,"text",body);
 cJSON_AddItemToArray(cJSON_GetObjectItem(p,"glyphs"),cJSON_CreateString(encoded));free(encoded);
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_context_t source={.kind="reply",.thread_id="previous-oc",.reply_id="cached-question"};
 unsigned capture_generation=atomic_load(&generation);
 xSemaphoreTake(cb_lock,0);
 assert(cb_live_resume_oc_locked(&source,"turn_a","question_a"));
 xSemaphoreGive(cb_lock);
 assert(ui.restored_oc&&ui.follow&&!ui.card&&!ui.native_card&&!strcmp(ui.thread,"previous-oc")&&
        preview_generation!=capture_generation&&card_requested_page==-1&&!strcmp(preview_owner,"turn_a")&&!choice.value);
 cJSON *saved=cJSON_Duplicate(root,true);assert(saved);
 cJSON *saved_page=cJSON_GetObjectItem(saved,"cardPreview");
 cJSON_ReplaceItemInObject(saved_page,"firstPage",cJSON_CreateNumber(0));
 cJSON_ReplaceItemInObject(saved_page,"page",cJSON_CreateNumber(0));
 cJSON_ReplaceItemInObject(saved,"messageId",cJSON_CreateString("different-question"));
 assert(!cb_live_card_result(saved,-1)&&!ui.native_card);
 cJSON_ReplaceItemInObject(saved,"messageId",cJSON_CreateString("question_a"));
 assert(!cb_live_card_result(saved,0)&&!ui.native_card);
 assert(cb_live_card_result(saved,-1)&&ui.native_card&&text_card->page==0);
 ui.follow=false;assert(!cb_live_card_result(saved,0));ui.follow=true;
 /* An explicitly opened ordinary history row takes page zero, preserves the
    fallback until publication, and rejects other sessions, owners and REC. */
 cb_record_ui_t oc_ui=ui;
 int previous_selection=cb_selected,previous_page=card_requested_page;cb_selected=CB_LOCAL_SPARK;
 strcpy(cb_local_spark_selection,"turn_a");
 const char receiver[65]="receiver";
 xSemaphoreTake(cb_lock,0);cb_live_request_spark_locked(receiver,"turn_a","question_a","note-thread");xSemaphoreGive(cb_lock);
 if(!cloud_enabled){
    assert(!ui.spark_history && ui.restored_oc && card_requested_page==previous_page);
 }else{
 unsigned session=ui.spark_history;
 assert(session && !ui.ask && !ui.card && card_requested_page==0);
 bool advertised=atomic_exchange(&card_supported,false);
 char cold_query[192];int cold_page=-1;
 assert(!cb_live_card_query(cold_query,sizeof(cold_query),&cold_page));
 assert(cb_live_spark_cold_query(session,cold_query,sizeof(cold_query),&cold_page));
 assert(cold_page==0&&!strcmp(cold_query,"cardPreviewVersion=1&cardLayoutVersion=2&sparkExcerptVersion=1&cardPage=0&afterCardRevision="));
 assert(!cb_live_spark_cold_query(session+1,cold_query,sizeof(cold_query),&cold_page));
 expected_receiver=false;assert(!cb_live_spark_cold_query(session,cold_query,sizeof(cold_query),&cold_page));expected_receiver=true;
 cb_rec_pressed=true;assert(!cb_live_spark_cold_query(session,cold_query,sizeof(cold_query),&cold_page));cb_rec_pressed=false;
 cJSON_AddStringToObject(saved,"state","ready");
 cJSON_ReplaceItemInObject(saved_page,"final",cJSON_CreateBool(true));
 assert(!cb_live_card_result(saved,0));
 assert(!cb_live_spark_card_result(saved,0,session+1));
 expected_receiver=false;assert(!cb_live_spark_card_result(saved,0,session));expected_receiver=true;
 cb_rec_pressed=true;assert(!cb_live_spark_card_result(saved,0,session));cb_rec_pressed=false;
 cJSON_ReplaceItemInObject(saved,"messageId",cJSON_CreateString("other-message"));
 assert(!cb_live_spark_card_result(saved,0,session));
 cJSON_ReplaceItemInObject(saved,"messageId",cJSON_CreateString("question_a"));
 assert(cb_live_spark_card_result(saved,0,session)&&ui.native_card&&text_card->page==0);
 assert(!cb_live_spark_cold_query(session,cold_query,sizeof(cold_query),&cold_page));
 assert(!cb_live_card_supported());atomic_store(&card_supported,advertised);
 assert(cb_live_preview_key("right",false)&&text_card->page==1);
 ui.follow=false;assert(!cb_live_spark_card_result(saved,1,session));
 puts("PASS historical Spark cards bind receiver, recording and message, can page and cancel on REC or Back");
 }
 cb_selected=previous_selection;ui=oc_ui;
 cJSON_Delete(saved);card_requested_page=-1;card_revision[0]=0;
 puts("PASS previously shown OC restores exact thread and message at first page; stale or abandoned cards cannot publish");
#endif
 assert(cb_live_card_result(root,-1)&&ui.native_card&&text_card->document&&text_card->page==13&&text_card->pages==30);
#ifdef CB_BOARD_V3_NON_TOUCH
 ui.restored_oc=false;ui.ask=true;ui.history=false;
 assert(cb_live_card_result(root,-1)&&card_requested_page==-1);
 cJSON_ReplaceItemInObject(p,"page",cJSON_CreateNumber(14));
 assert(cb_live_card_result(root,-1)&&text_card->page==14&&card_requested_page==-1);
 cJSON_ReplaceItemInObject(p,"page",cJSON_CreateNumber(13));
 assert(cb_live_card_result(root,-1)&&text_card->page==13&&card_requested_page==-1);
#endif
 assert(cb_live_card_refresh_needed());text_card->final=true;assert(!cb_live_card_refresh_needed());text_card->final=false;
 for(unsigned i=0;i<4;i++)assert(cb_live_preview_key("left",false));
 assert(card_requested_page==9&&text_card->page==10&&cb_live_card_pending());
 assert(cb_live_card_refresh_needed());
 assert(!cb_live_card_result(root,-1)&&!cb_live_card_result(root,13)); /* Old automatic or explicit pages cannot steal navigation. */
 cJSON_ReplaceItemInObject(p,"firstPage",cJSON_CreateNumber(6));cJSON_ReplaceItemInObject(p,"page",cJSON_CreateNumber(9));
 cJSON_ReplaceItemInObject(p,"baseRevision",cJSON_CreateString(revision));memset(revision,'b',64);cJSON_ReplaceItemInObject(p,"revision",cJSON_CreateString(revision));
 cJSON_ReplaceItemInObject(p,"glyphs",cJSON_CreateArray());ui.ask=false;ui.history=true;
 assert(cb_live_card_result(root,9)&&text_card->page==9&&!cb_live_card_pending()&&strstr(text_card->text,"question"));
 ui.follow=false;assert(!cb_live_card_result(root,9));ui.follow=true;
 ui.card=true;ui.ask=true;
 cJSON *options=cJSON_Parse("{\"version\":1,\"jobId\":\"frozen-job\",\"expectedRevision\":4,\"questionIndex\":0,\"questionCount\":1,\"questionToken\":\"msq_0123456789abcdef0123456789abcdef0123456789abcdef\",\"question\":\"Choose\",\"multiSelect\":false,\"options\":[{\"label\":\"Actual AI option\"}]}");
 assert(cb_choice_accept(&choice,options,ui.id));
 text_card->final=true;assert(cb_live_card_refresh_needed());
#ifdef CB_BOARD_V3_NON_TOUCH
 /* An OC result spans two pages. Action opens options from a confirmed
    body page; right navigation can open them only after the final page. */
 const unsigned actual_pages=text_card->pages;
 text_card->pages=text_card->page+2;
 uint8_t *body_frame=malloc(CB_FRAME_BYTES);assert(body_frame&&!choice.body);
 assert(cb_live_choice_key("action",false)&&!choice_request); /* Automatic selector must be shown first. */
 memset(body_frame,255,CB_FRAME_BYTES);
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("back",false)&&choice.body);
 const unsigned original_layout=text_card->layout_version;
 for(unsigned layout=1;layout<=2;layout++){
  text_card->layout_version=layout;
  memset(body_frame,255,CB_FRAME_BYTES);assert(cb_text_card_draw(text_card,body_frame));
  const unsigned top=layout==2?740:636,number_x=476-7*12;
  assert(body_frame[top*66+52/8]&(0x80u>>(52%8)));
  assert(!(body_frame[top*66+number_x/8]&(0x80u>>(number_x%8))));
  uint8_t number[24][28];
  for(unsigned row=0;row<24;row++)memcpy(number[row],body_frame+(top+row)*66+38,28);
  cb_choice_body_hint(&choice,text_card,body_frame);
  assert(!(body_frame[top*66+52/8]&(0x80u>>(52%8))));
  for(unsigned row=0;row<24;row++)assert(!memcmp(number[row],body_frame+(top+row)*66+38,28));
 }
 text_card->layout_version=original_layout;
 memset(body_frame,255,CB_FRAME_BYTES);
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(!cb_live_choice_key("right",false)&&choice.body);
 assert(cb_live_choice_key("action",false)&&!choice.body&&!ui.history);
 assert(cb_live_choice_key("action",false)&&!cb_live_choice_request()); /* No choice shown yet. */
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("back",false)&&choice.body&&text_card->page==9);
 assert(cb_live_choice_key("action",false)&&choice.body); /* Return paint still pending. */
 assert(cb_live_preview_key("right",false)&&text_card->page==10);
 assert(!cb_live_choice_key("right",false)); /* Input can beat panel BUSY. */
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("right",false)&&!choice.body&&!ui.history);
 assert(!cb_live_choice_request());
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("left",false)&&choice.body&&text_card->page==10);
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("action",false)&&!choice.body);
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("right",false));
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("action",false)&&choice.voice);
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 assert(cb_live_choice_key("left",false)&&!choice.voice);
 assert(cb_live_preview_frame(body_frame,ui.id));cb_live_preview_shown(true);
 text_card->pages=actual_pages;text_card->page=selected_page=card_requested_page=9;
 free(body_frame);
#else
 choice.drawn=choice.epoch;cb_choice_shown(&choice);
#endif
 cb_record_active=true;assert(!cb_live_choice_key("action",false));cb_record_active=false;
 assert(cb_live_choice_key("action",false));cJSON *request=cb_live_choice_request();assert(request&&cJSON_GetArrayItem(cJSON_GetObjectItem(request,"selected"),0)->valueint==0);
 char operation[CB_ID];strcpy(operation,cJSON_GetStringValue(cJSON_GetObjectItem(request,"id")));cJSON_Delete(request);
 cb_live_choice_result(operation,503);request=cb_live_choice_request();assert(request&&!strcmp(operation,cJSON_GetStringValue(cJSON_GetObjectItem(request,"id"))));cJSON_Delete(request);
 cb_live_choice_result(operation,200);assert(!cb_live_choice_request());
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(cb_live_oc_choice_following(ui.id)&&cb_live_card_pending()&&card_requested_page==-1);
 cJSON *ai=cJSON_AddObjectToObject(root,"ai");
 cJSON *job=cJSON_AddStringToObject(ai,"jobId","old-job"),*state=cJSON_AddStringToObject(ai,"state","done");
 cJSON_SetBoolValue(cJSON_GetObjectItem(p,"final"),1);
 assert(!cb_live_card_result(root,-1)&&choice.submitted&&choice.reply==CB_CHOICE_REPLY_QUEUED);
 assert(cJSON_SetValuestring(job,operation)&&cJSON_SetValuestring(state,"running"));
 assert(!cb_live_card_result(root,-1)&&choice.pending&&choice.reply==CB_CHOICE_REPLY_RUNNING);
 now+=4999;cb_live_preview_poll();assert(!choice.elapsed);
 now++;cb_live_preview_poll();assert(choice.elapsed==5);
 assert(cJSON_SetValuestring(state,"done"));
 assert(!cb_live_card_result(root,9)&&choice.pending&&choice.reply==CB_CHOICE_REPLY_LOADING);
 cJSON_ReplaceItemInObject(p,"page",cJSON_CreateNumber(10));
 assert(cJSON_SetValuestring(cJSON_GetObjectItem(p,"baseRevision"),revision));
 assert(cb_live_card_result(root,-1)&&!choice.value&&!choice_request&&text_card->page==10);

 assert(cb_choice_accept(&choice,options,ui.id));choice.drawn=choice.epoch;cb_choice_shown(&choice);
 assert(cb_live_choice_key("action",false));request=cb_live_choice_request();assert(request);
 strcpy(operation,cJSON_GetStringValue(cJSON_GetObjectItem(request,"id")));cJSON_Delete(request);
 cb_live_choice_result(operation,200);
 assert(cJSON_SetValuestring(job,operation)&&cJSON_SetValuestring(state,"failed"));
 assert(!cb_live_card_result(root,-1)&&choice.reply==CB_CHOICE_REPLY_FAILED&&!cb_live_card_pending());
 assert(!cb_live_choice_request()); /* An accepted but failed reply cannot re-submit the old choice. */
 card_requested_page=9;cJSON_ReplaceItemInObject(p,"page",cJSON_CreateNumber(9));
 cJSON_DeleteItemFromObject(root,"ai");cJSON_SetBoolValue(cJSON_GetObjectItem(p,"final"),0);
 puts("PASS V3 OC auto-opens choices after a physical draw, keeps exact operation progress, follows the reply, and never replays a failed accepted choice");
#endif
 cb_choice_clear(&choice);cJSON_Delete(choice_request);choice_request=NULL;cJSON_Delete(options);
#ifdef CB_BOARD_V3_NON_TOUCH
  ui.ask=ui.card=ui.native_card=false;ui.reading=true;
  cb_text_card_t *prior_card=text_card;
  assert(!cb_live_preview_key("right",false));
  cJSON *final=cJSON_GetObjectItemCaseSensitive(p,"final");
  cJSON *base=cJSON_GetObjectItemCaseSensitive(p,"baseRevision");
  assert(cJSON_SetValuestring(base,revision));
  memset(revision,'c',64);
  assert(cJSON_SetValuestring(cJSON_GetObjectItemCaseSensitive(p,"revision"),revision));
  assert(!cb_live_card_result(root,9)&&text_card==prior_card); /* No partial review. */
  cJSON_SetBoolValue(final,1);
  ui.phase=CB_UI_SAVED;assert(!cb_live_card_result(root,9));
  ui.phase=CB_UI_TEXT_READY;
  cb_record_active=true;assert(!cb_live_card_result(root,9));cb_record_active=false;
  cJSON *msg=cJSON_GetObjectItemCaseSensitive(root,"messageId");
  assert(cJSON_SetValuestring(msg,"wrong-message"));
  assert(!cb_live_card_result(root,9)&&text_card==prior_card);
  assert(cJSON_SetValuestring(msg,ui.message));
  assert(cb_live_card_result(root,9)&&ui.native_card&&text_card->final);
  puts("PASS reader native transcript accepts only the exact final message after capture rolls off");
#endif
 cJSON_Delete(root);atomic_store(&card_supported,false);
 puts("PASS native conversation windows: questions retained, notes/history allowed, global page navigation, glyph delta and stale request rejection");
}

static void test_connection_reuse(void){
    atomic_store(&direct_supported,true);atomic_store(&persistent_supported,true);direct_test=true;short_mode=0;emitted_size=0;
    cb_wifi_ready=true;cb_record_provisional=true;wire_size=wire_pos=0;
    unsigned starts=start_packets,connects=attached;
    atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
    cb_pending=0;warm_http=false;prepare_connection();
    assert(!connection_parked&&attached==connects&&start_packets==starts);
    warm_http=true;other_owner=true;prepare_connection();other_owner=false;
    unsigned acquired=speculative_acquires;
    cb_record_provisional=false;atomic_store(&sessions[0].state,1);
    prepare_connection();assert(!connection_parked&&speculative_acquires==acquired);
    atomic_store(&sessions[0].state,0);cb_pending=1;prepare_connection();assert(speculative_acquires==acquired);
    cb_pending=0;cb_record_provisional=true;
    prepare_connection();assert(connection_parked&&connected&&start_packets==starts&&attached==connects&&warm_only_adapters==1);
    cb_live_radio_pause(true);assert(!parked_valid()&&!cb_live_park_grace()&&!cb_live_status_parked()&&connection_yield);parked_close();unsigned paused_acquires=speculative_acquires;cb_live_prepare();service_prepare_request();assert(prepare_connection()&&!connection_parked&&!prepare_requested&&speculative_acquires==paused_acquires);cb_live_radio_pause(false);assert(prepare_requested);service_prepare_request();assert(connection_parked&&connected&&!prepare_requested&&start_packets==starts);
    cb_live_radio_pause(true);cb_live_radio_pause(false);assert(prepare_requested&&connection_yield);parked_close();service_prepare_request();assert(connection_parked&&connected&&!prepare_requested);
    parked_close();unsigned before_late_pause=attached;pause_on_acquire=true;assert(prepare_connection()&&cb_live_radio_paused()&&!connected&&!connection_parked&&attached==before_late_pause);run(&sessions[0]);assert(attached==before_late_pause);cb_live_radio_pause(false);service_prepare_request();assert(connection_parked&&connected&&start_packets==starts);
    puts("PASS radio lease: worker-owned idle socket closes, preheat/status/renew stay paused, release restores preparation without starting audio");
    assert(cb_live_park_grace());now+=2999;assert(cb_live_park_grace());
    cb_pending=1;assert(!cb_live_park_grace());cb_pending=0;now++;assert(!cb_live_park_grace()&&parked_valid());
    /* Mere handshake, including a provisional/cancelled gesture, sends no start. */
    assert(start_packets==starts);cb_live_http_yield();park_connection(parked_tls,parked_ws,parked_parent,0);assert(!parked_valid()&&!cb_live_park_grace());parked_close();assert(!connected&&!connection_parked);
    prepare_connection();assert(parked_valid());now+=20000;assert(!parked_valid());parked_close();
    prepare_connection();assert(parked_valid());strcpy(config.token,"changed");assert(!parked_valid());strcpy(config.token,"synthetic");parked_close();
    idle_status_advertised=true;prepare_connection();connects=attached;starts=start_packets;
    now+=5000;assert(cb_live_park_grace()&&cb_live_status_parked());
    cJSON *snapshot=cJSON_CreateObject(),*ack=NULL;
    drop_test_status=true;pump_test_status=true;
    assert(!cb_live_status_exchange(snapshot,42,&ack)&&!ack&&connection_yield);
    parked_close();drop_test_status=false;prepare_connection();
    pump_test_status=true;
    assert(cb_live_status_exchange(snapshot,42,&ack)&&cJSON_IsTrue(cJSON_GetObjectItem(ack,"ok")));
    assert(idle_status_receipts==1&&attached==connects&&start_packets==starts&&parked_valid());
    cJSON_Delete(ack);cJSON_Delete(snapshot);
    cb_record_provisional=false;ui.follow=true;ui.phase=CB_UI_RECORDING;cb_record_t capture={.id="record_a"};uint8_t pcm[6400]={0};
    for(unsigned turn=0;turn<2;turn++){
        atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
        cb_live_begin(&capture,"turn_a",0);cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);
        if(turn==0)delay_ready=true;
        run(&sessions[0]);assert(session_phase==7&&websocket_reused&&connection_parked&&connected&&attached==connects);
        assert(connect_ms==0&&upgrade_ms==0&&tls_connect_ms==0&&parked_turns==turn+1);
    }
    assert(start_packets==starts+2&&!delay_ready);cb_live_http_yield();parked_close();
    atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);cb_record_active=false;
    ui.card=false;prepare_connection();snapshot=cJSON_CreateObject();ack=NULL;refresh_test_status=true;drop_test_status=true;pump_test_status=true;
    assert(!cb_live_status_exchange(snapshot,42,&ack)&&!cb_cloud_events_refresh_pending());parked_close();
    drop_test_status=false;prepare_connection();pump_test_status=true;assert(cb_live_status_exchange(snapshot,42,&ack));
    unsigned cache_hint=cb_cloud_events_refresh_pending();assert(cache_hint&&connection_yield&&!cb_cloud_events_cursor());cJSON_Delete(ack);cJSON_Delete(snapshot);parked_close();
    unsigned cache_acquires=speculative_acquires;prepare_requested=false;cb_live_prepare();service_prepare_request();assert(prepare_connection()&&!connection_parked&&!prepare_requested&&speculative_acquires==cache_acquires&&cb_cloud_events_refresh_pending()==cache_hint);
    unsigned newer_hint=cb_cloud_events_refresh_hint();cb_cloud_events_refresh_complete(cache_hint);assert(cb_cloud_events_refresh_pending()==newer_hint);cb_cloud_events_refresh_complete(newer_hint);assert(!cb_cloud_events_refresh_pending());
    ui.card=ui.ask=ui.follow=true;ui.failure=0;
    cb_cloud_events_refresh_head(100);unsigned foreground_hint=cb_cloud_events_refresh_pending();
    assert(foreground_hint&&!cb_cloud_events_cursor());cb_live_prepare();service_prepare_request();assert(connection_parked&&!connection_yield);
    status_head_fragment=",\"eventCursor\":100";snapshot=cJSON_CreateObject();pump_test_status=true;assert(cb_live_status_exchange(snapshot,42,&ack));cJSON_Delete(ack);
    assert(connection_parked&&!connection_yield&&cb_cloud_events_refresh_pending()==foreground_hint);
    status_head_fragment=",\"eventCursor\":101";pump_test_status=true;assert(cb_live_status_exchange(snapshot,42,&ack));cJSON_Delete(ack);
    unsigned advanced_hint=cb_cloud_events_refresh_pending();assert(advanced_hint!=foreground_hint&&!connection_yield);
    const char *invalid_heads[]={",\"eventCursor\":1.5",",\"eventCursor\":-1",",\"eventCursor\":9007199254740992",",\"eventCursor\":\"private\""};
    for(unsigned i=0;i<4;i++){status_head_fragment=invalid_heads[i];pump_test_status=true;assert(cb_live_status_exchange(snapshot,42,&ack));cJSON_Delete(ack);assert(cb_cloud_events_refresh_pending()==advanced_hint);}
    status_head_fragment="";cJSON_Delete(snapshot);
    cb_cloud_events_refresh_head(100);assert(cb_cloud_events_refresh_pending()==advanced_hint&&!cb_cloud_events_cursor());
    cb_cloud_events_refresh_complete(cb_cloud_events_refresh_pending());parked_close();ui.card=false;cache_acquires=speculative_acquires;
    navigation_pending=true;cb_live_prepare();assert(!prepare_requested&&prepare_connection()&&speculative_acquires==cache_acquires);navigation_pending=false;
    bundle_installing=true;cb_live_prepare();service_prepare_request();
    assert(!prepare_requested&&prepare_connection()&&speculative_acquires==cache_acquires&&prepare_cancelled(NULL));
    cb_record_active=true;cb_record_provisional=false;assert(!prepare_cancelled(NULL));cb_record_active=false;
    bundle_installing=false;
    refresh_test_status=false;cb_live_prepare();service_prepare_request();assert(connection_parked&&!prepare_requested);parked_close();
    puts("PASS WS cache refresh: authenticated matching sequence only, survives owner close, no cursor side effect, preheat waits through new generation and pending navigation");
    puts("PASS cache install admission: no idle preconnect while staging without a refresh hint; genuine capture still wins");
    /* The prepared link just released its TLS owner. Exercise the same
       request pump as the worker, without a reusable HTTP connection. */
    warm_http=false;other_owner=true;cb_record_provisional=false;cb_record_active=false;
    atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
    unsigned cold_before=cold_prepares,miss_before=prepare_contentions;
    atomic_store(&prepare_until,(unsigned)now+5000);prepare_requested=true;service_known=true;
    service_prepare_request();
    assert(prepare_requested && prepare_contentions==miss_before+1 && !connection_parked);
    other_owner=false;service_prepare_request();
    assert(!prepare_requested && connection_parked && cold_prepares==cold_before+1 && cold_prepared>0 && start_packets==starts+2);
    cb_live_http_yield();parked_close();
    assert(prepare_connection() && !connection_parked && cold_prepares==cold_before+1);
    now+=30000;connect_code=-1;uint64_t failed_at=now;
    assert(prepare_connection() && !connection_parked && now-failed_at==8000 && !worker_busy);
    connect_code=0;now+=30000;other_owner=true;atomic_store(&prepare_until,(unsigned)now+10);prepare_requested=true;
    service_prepare_request();assert(prepare_requested);now+=10;service_prepare_request();
    assert(!prepare_requested && cold_prepares==cold_before+2);other_owner=false;
    puts("PASS WAN prep: contention retry, cold verified WSS before REC with no ASR start, cooldown, bounded failure and expired request");
    idle_status_advertised=false;warm_http=false;direct_test=false;atomic_store(&persistent_supported,false);
    puts("PASS prepared WSS: no job before confirmation, expiry/token/yield close, two turns without reconnect, PCM pipelines before ready, finish waits for ready");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void test_sparks_warm_window(void){
    atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);
    cb_record_active=cb_record_provisional=cb_rec_pressed=false;prepare_requested=false;
    cb_wifi_ready=service_known=direct_supported=persistent_supported=idle_status_advertised=true;
    direct_test=true;cb_pending=0;warm_http=true;navigation_pending=true;
    cb_live_prepare_sparks();service_prepare_request();
    assert(!prepare_requested&&!connection_parked);
    navigation_pending=false;cb_live_prepare_sparks();service_prepare_request();
    assert(!prepare_requested&&connection_parked&&parked_valid());
    now+=44999;assert(parked_valid()&&cb_live_park_grace());
    now++;assert(!parked_valid()&&!cb_live_park_grace());parked_close();
    cb_pending=3;other_owner=true;
    unsigned misses=prepare_contentions,cold=cold_prepares,opens=attached,starts=start_packets;
    const uint64_t began=now;
    cb_live_prepare_sparks();assert(cb_live_spark_prepare_active());
    service_prepare_request();
    assert(cb_live_spark_prepare_active()&&prepare_contentions==misses+1&&!connection_parked);
    now+=7500;other_owner=false;service_prepare_request();
    assert(cb_live_spark_prepare_active()&&cb_live_park_grace()&&last_connect_timeout==500&&
           spark_parked&&parked_valid()&&cold_prepares==cold&&attached==opens&&start_packets==starts);
    /* Re-entering Sparks during the same window cannot slide its deadline. */
    cb_live_prepare_sparks();now=began+7999;assert(cb_live_park_grace());
    now++;service_prepare_request();
    assert(!spark_prepare_until&&!cb_live_spark_prepare_active()&&!cb_live_park_grace()&&!parked_valid());
    parked_close();
    now=began+29999;cb_live_prepare_sparks();assert(!cb_live_spark_prepare_active());
    now++;warm_http=false;idle_status_advertised=false;cb_live_prepare_sparks();service_prepare_request();
    assert(!cb_live_spark_prepare_active()&&!connection_parked&&cold_prepares==cold&&attached==opens);
    /* A negotiated cold attempt uses only the window remaining after the
       current HTTP owner leaves, and a failure does not start another. */
    now+=30000;idle_status_advertised=true;other_owner=true;
    cb_live_prepare_sparks();service_prepare_request();
    assert(cb_live_spark_prepare_active()&&!connection_parked&&cold_prepares==cold&&attached==opens);
    now+=2000;other_owner=false;connect_code=-1;const uint64_t cold_began=now;
    service_prepare_request();
    assert(now-cold_began==6000&&last_connect_timeout==6000&&cold_prepares==cold+1&&
           attached==opens+1&&!cb_live_spark_prepare_active()&&!connection_parked);
    cb_live_prepare_sparks();service_prepare_request();
    assert(cold_prepares==cold+1&&attached==opens+1&&!connected);
    now+=30000;connect_code=0;cb_live_prepare_sparks();service_prepare_request();
    assert(last_connect_timeout==8000&&cold_prepares==cold+2&&attached==opens+2&&
           cb_live_spark_prepare_active()&&cb_live_park_grace()&&start_packets==starts);
    cb_live_http_yield();parked_close();
    now+=30000;warm_http=true;cb_live_prepare_sparks();cb_live_http_yield();service_prepare_request();
    assert(!cb_live_spark_prepare_active()&&!connection_parked&&!connected);
    now+=30000;cb_live_prepare_sparks();service_prepare_request();
    assert(cb_live_spark_prepare_active()&&cb_live_park_grace()&&last_connect_timeout==2500);
    cb_live_radio_pause(true);
    assert(!cb_live_spark_prepare_active()&&!cb_live_park_grace()&&!parked_valid());parked_close();
    cb_live_radio_pause(false);prepare_requested=false;
    assert(!connected&&start_packets==starts);cb_pending=0;
    idle_status_advertised=false;persistent_supported=false;warm_http=false;direct_test=false;
    puts("PASS V3 Sparks warm window: absolute expiry, one negotiated cold attempt, no repeat or unnegotiated dial, HTTP/radio yield and no ASR start");
}
#endif
static void test_radio_deferred(void){
 bool previous_direct=direct_supported,previous_ticket=ticket_reading_expected;
 cb_record_t record={.id="record_a"};uint8_t pcm[14];memset(pcm,0x36,sizeof(pcm));
 for(unsigned test=0;test<4;test++){
  cb_record_active=cb_record_provisional=false;cb_wifi_ready=true;cb_pending=0;radio_paused=false;prepare_requested=false;producing=-1;
  sessions[0].state=sessions[1].state=0;direct_supported=test!=2;direct_test=test!=2;persistent_supported=false;ticket_reading_expected=false;service_known=true;warm_http=false;
  wrong_ready=delay_ready=false;short_mode=0;emitted_size=0;ui.phase=CB_UI_RECORDING;ui.follow=true;strcpy(ui.id,"turn_a");
  cb_live_begin(&record,"turn_a",0);cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);live_t *s=&sessions[0];assert(s->state==2&&!s->queue.failed);
  size_t length;const uint8_t *queued=cb_live_queue_peek(&s->queue,&length);assert(queued&&length==sizeof(pcm)+8);uint8_t snapshot[22];memcpy(snapshot,queued,sizeof(snapshot));unsigned head=s->queue.head,tail=s->queue.tail,prior_packets=packets,prior_starts=start_packets;
  if(test==0)cb_live_radio_pause(true);else if(test==1)pause_on_acquire=true;else if(test==2)pause_ticket=true;else pause_after_pcm=true;
  bool deferred=service_session(s);assert(!worker_busy);
  if(test<3){assert(deferred&&s->deferred&&s->state==2&&!s->queue.failed&&s->queue.head==head&&s->queue.tail==tail&&packets==prior_packets&&start_packets==prior_starts);queued=cb_live_queue_peek(&s->queue,&length);assert(length==sizeof(snapshot)&&!memcmp(queued,snapshot,sizeof(snapshot)));cb_live_radio_pause(false);assert(!service_session(s)&&!s->deferred&&s->state==0&&packets==prior_packets+1);}
  else{assert(!deferred&&!s->deferred&&s->state==0&&packets==prior_packets+1);cb_live_radio_pause(false);assert(!service_session(s)&&packets==prior_packets+1);}
  prepare_requested=false;assert(!connected&&!connection_parked);
 }
 direct_supported=previous_direct;ticket_reading_expected=previous_ticket;direct_test=false;
 puts("PASS radio race: before-run, after-TLS-lock and ticket pauses retain exact ended PCM queue for one later send; pause after transmitted PCM never defers or replays");
}

int main(int argc,char **argv){
 setvbuf(stdout,NULL,_IONBF,0);
 test_short_writes();
 cb_wifi_ready=cb_record_active=true;assert(cb_live_start());assert(!preview&&sizeof(*text_card)<60000);cb_record_t record={.id="record_a"};cb_frozen_reading_t *source=calloc(1,sizeof(*source));strcpy(source->book_id,"book");strcpy(source->chapter_id,"chapter");memset(source->book_version,'a',64);memset(source->frame_hash,'b',64);memset(source->source_revision,'c',64);source->end_offset=1;strcpy(source->excerpt,"A");assert(cb_reading_valid(source));cb_live_begin_reading(&record,"turn_a",0,source);strcpy(source->excerpt,"B");free(source);live_t *s=&sessions[0];assert(s->state==1);uint8_t pcm[6414];memset(pcm,0x31,sizeof(pcm));unsigned before=takes;cb_live_feed(pcm,sizeof(pcm));assert(takes==before&&!memcmp(pcm,"1111",4));cb_live_end(false);run(s);assert(packets==2&&bytes==6414&&finishes==1&&!cancels&&attached==1&&closed==1&&!connected);
 assert(atomic_load(&session_http)==200&&atomic_load(&session_attempts)==1);
 unsigned calls=ticket_calls;ticket_failures=1;ticket_failure_code=-1;run(s);assert(ticket_calls==calls+2&&atomic_load(&session_attempts)==2);
 calls=ticket_calls;ticket_failures=1;ticket_failure_code=401;run(s);assert(ticket_calls==calls+1&&!strcmp(last_error,"preview_unauthorized"));
 wrong_ready=true;run(s);assert(packets==2&&finishes==2&&cancels==0&&closed==3);wrong_ready=false;assert(ui.revision>0);unsigned error_revision=ui.revision;error(last_error);assert(ui.revision==error_revision);
 /* Upgrade denial and TLS timeout retain exact numeric diagnostics, no PCM. */
 unsigned prior_packets=packets;connect_code=-1;upgrade_code=0;run(s);
 assert(connect_result==-1&&upgrade_http==0&&connect_ms==LIVE_CONNECT_BUDGET_MS&&packets==prior_packets&&!strcmp(last_error,"preview_tls_connect_failed"));
 upgrade_code=403;run(s);assert(upgrade_http==403&&packets==prior_packets&&!strcmp(last_error,"preview_upgrade_unauthorized"));
 connect_code=0;upgrade_code=101;
 /* A known legacy service has no bootstrap delay, including an old status
    response with no cloudSpeech object. */
 cb_live_service_config(NULL);assert(service_known&&!direct_supported&&!text_supported);
 /* A temporarily offline start must queue PCM and allow network maintenance. */
 atomic_store(&s->state,0);cb_wifi_ready=false;cb_live_begin(&record,"turn_a",0);s=&sessions[0];
 assert(s->state==1&&!cb_live_busy()&&wait_network(s));cb_live_feed(pcm,sizeof(pcm));
 assert(s->queue.total==sizeof(pcm));now+=1000;cb_wifi_ready=true;assert(!wait_network(s)&&!s->queue.failed);cb_live_end(false);
 /* Release before any connection: immediately yield the transport to raw upload. */
 atomic_store(&s->state,0);cb_wifi_ready=false;cb_live_begin(&record,"turn_a",0);s=&sessions[0];
 cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);assert(!wait_network(s)&&s->queue.failed&&!cb_live_busy());
 atomic_store(&s->state,0);cb_live_begin(&record,"turn_a",0);s=&sessions[0];
 s->started=now;assert(wait_network(s));now+=14000;assert(!wait_network(s)&&s->queue.failed&&!strcmp(last_error,"preview_offline"));
 cb_wifi_ready=true;atomic_store(&s->queue.failed,false);s->generation=atomic_load(&generation);preview_generation=s->generation;
 cJSON *j=preview_fixture(1);char *encoded=cJSON_PrintUnformatted(j);enqueue(encoded);free(encoded);incoming_t incoming={.data=malloc(76001)};bool ready=false,finished=false;while(wire_pos<wire_size)assert(read_event_wait((void *)3,&incoming,s,&ready,&finished,3000)==0);assert(preview_revision==1&&!published_revision);unsigned prior_ui=ui.revision;cb_live_preview_poll();assert(published_revision==1&&ui.revision==prior_ui+1);
 uint8_t *frame=malloc(CB_FRAME_BYTES);memset(frame,0xff,CB_FRAME_BYTES);assert(cb_live_preview_frame(frame,"turn_a"));for(unsigned i=0;i<CB_FRAME_BYTES;i++)assert(frame[i]==(i>=154*66&&i<680*66?0x5a:0xff));cb_live_preview_shown(false);assert(!shown_revision);cb_live_preview_shown(true);assert(shown_revision==1);
 /* Negotiate compressed frames, validate exact decoded size and original hash. */
 cJSON *compressed=preview_fixture(2);const char *base=cJSON_GetStringValue(cJSON_GetObjectItem(compressed,"frame"));uint8_t *raw=malloc(CB_FRAME_WIRE_BYTES),*packed=malloc(CB_FRAME_WIRE_BYTES*2);size_t raw_size=0,used=0;assert(!mbedtls_base64_decode(raw,CB_FRAME_WIRE_BYTES,&raw_size,(const unsigned char *)base,strlen(base)));
 for(size_t i=0;i<raw_size;){unsigned count=1;while(i+count<raw_size&&raw[i+count]==raw[i]&&count<255)count++;packed[used++]=(uint8_t)count;packed[used++]=raw[i];i+=count;}
 DWORD packed_size=0;assert(CryptBinaryToStringA(packed,(DWORD)used,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,NULL,&packed_size));char *packed_text=malloc(packed_size);assert(CryptBinaryToStringA(packed,(DWORD)used,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,packed_text,&packed_size));cJSON_ReplaceItemInObjectCaseSensitive(compressed,"frame",cJSON_CreateString(packed_text));cJSON_AddStringToObject(compressed,"frameEncoding","rle-v1");assert(cb_frame_payload(compressed,cJSON_GetStringValue(cJSON_GetObjectItem(compressed,"sha256")),raw)&&!memcmp(raw,"CTF2",4));preview_event(s,compressed);assert(preview_revision==2);preview_revision=1;page_revision[0]=1;
 cJSON_ReplaceItemInObjectCaseSensitive(compressed,"frame",cJSON_CreateString("AAA="));preview_event(s,compressed);assert(preview_revision==1);assert(!cb_frame_payload(compressed,cJSON_GetStringValue(cJSON_GetObjectItem(compressed,"sha256")),raw));free(raw);free(packed);free(packed_text);cJSON_Delete(compressed);
 /* A final preview arriving after key release remains eligible. */
 cb_record_active=false;ui.phase=CB_UI_SAVED;now+=2000;
 cJSON *late=preview_fixture(2);preview_event(s,late);assert(preview_revision==2);cb_live_preview_poll();assert(published_revision==2);assert(cb_live_preview_frame(frame,"turn_a"));
 ui.follow=false;cJSON *abandoned=preview_fixture(3);preview_event(s,abandoned);assert(preview_revision==2);cJSON_Delete(late);cJSON_Delete(abandoned);
 ui.follow=true;ui.phase=CB_UI_RECORDING;cb_record_active=true;preview_revision=published_revision=1;
 cJSON_ReplaceItemInObjectCaseSensitive(j,"revision",cJSON_CreateNumber(2));cJSON_ReplaceItemInObjectCaseSensitive(j,"sha256",cJSON_CreateString("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));preview_event(s,j);assert(preview_revision==1);
 atomic_fetch_add(&generation,1);cJSON *newer=preview_fixture(3);cJSON_ReplaceItemInObjectCaseSensitive(newer,"revision",cJSON_CreateNumber(3));preview_event(s,newer);assert(preview_revision==1);preview_generation++;shown_revision=0;cb_live_preview_shown(true);assert(!shown_revision);
 assert(!ws_path("https://evil.example/?ticket=x")&&!ws_path("/api/cloud/device/realtime/ws?ticket=x&other=y")&&!ws_path("/api/cloud/device/realtime/ws?ticket="));
 if(argc>1){
  FILE *file=fopen(argv[1],"rb");assert(file);size_t length=fread(wire,1,sizeof(wire)-1,file);assert(length>0&&!ferror(file)&&feof(file));fclose(file);wire[length]=0;wire_size=length;wire_pos=0;
  cJSON *fixture=cJSON_Parse(wire);assert(fixture);const char *recording=cJSON_GetStringValue(cJSON_GetObjectItem(fixture,"recordingId"));unsigned revision=(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItem(fixture,"revision"));assert(cb_id_valid(recording)&&revision>0);strcpy(s->record.id,recording);s->generation=atomic_load(&generation);preview_generation=s->generation;preview_revision=published_revision=shown_revision=0;preview_published=0;incoming.used=0;incoming.started=false;incoming.remaining=0;
  while(wire_pos<wire_size){assert(read_event_wait((void *)3,&incoming,s,&ready,&finished,3000)==0);}assert(preview_revision==revision);cb_live_preview_poll();assert(published_revision==revision);memset(frame,0xff,CB_FRAME_BYTES);assert(cb_live_preview_frame(frame,s->turn));
  uint8_t *expected=malloc(CB_FRAME_WIRE_BYTES);size_t decoded=0;const char *encoded_frame=cJSON_GetStringValue(cJSON_GetObjectItem(fixture,"frame"));assert(!mbedtls_base64_decode(expected,CB_FRAME_WIRE_BYTES,&decoded,(const unsigned char *)encoded_frame,strlen(encoded_frame)));if(cJSON_GetObjectItem(fixture,"frameEncoding")){uint8_t *raw=malloc(CB_FRAME_WIRE_BYTES);assert(cb_bitmap_rle(raw,CB_FRAME_WIRE_BYTES,expected,decoded));memcpy(expected,raw,CB_FRAME_WIRE_BYTES);free(raw);decoded=CB_FRAME_WIRE_BYTES;}assert(decoded==CB_FRAME_WIRE_BYTES);for(unsigned i=0;i<CB_FRAME_BYTES;i++)assert(frame[i]==(i>=154*66&&i<680*66?expected[i+8]:0xff));cb_live_preview_shown(true);assert(shown_revision==revision);free(expected);cJSON_Delete(fixture);printf("PASS real renderer fixture: %zu-byte JSON, revision %u, fragmented receive, CTF2/hash verified, exact body pixels, local chrome preserved, shown receipt\n",length,revision);
 }
 if(argc>2){
  FILE *file=fopen(argv[2],"rb");assert(file);size_t length=fread(wire,1,sizeof(wire)-1,file);assert(length>0&&!ferror(file)&&feof(file));fclose(file);wire[length]=0;cJSON *fixture=cJSON_Parse(wire);assert(fixture);const char *sha=cJSON_GetStringValue(cJSON_GetObjectItem(fixture,"sha256"));assert(cb_hash_valid(sha));uint8_t *pixels=malloc(CB_FRAME_WIRE_BYTES);assert(cb_frame_payload(fixture,sha,pixels));uint8_t digest[32];char hex[65];assert(!mbedtls_sha256(pixels+8,CB_FRAME_BYTES,digest,0));for(unsigned i=0;i<32;i++)snprintf(hex+2*i,3,"%02x",digest[i]);assert(!strcmp(hex,sha));assert(!cb_frame_payload(fixture,"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",pixels));free(pixels);cJSON_Delete(fixture);printf("PASS real gateway JSON frame consumer: %zu bytes, CTF2 magic/exact base64 length/expected hash/pixel hash verified\n",length);
 }
 /* Direct negotiation uses one authenticated socket, no ticket request. */
 short_mode=1;write_calls=0;emitted_size=0;
 direct_test=true;strcpy(config.token,"synthetic");atomic_store(&direct_supported,true);atomic_store(&s->state,0);cb_wifi_ready=true;ui.follow=true;ui.phase=CB_UI_RECORDING;
 cb_live_begin(&record,"turn_a",0);s=&sessions[0];cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);
 unsigned prior_calls=ticket_calls,prior_bytes=bytes;fail_connect_once=true;run(s);assert(atomic_load(&connect_attempts)==2);assert(ticket_calls==prior_calls&&start_packets==1&&bytes==prior_bytes+sizeof(pcm)&&session_http==0&&session_phase==7);
 /* Even an authenticated server must identify this recording before PCM. */
 cb_live_queue_init(&s->queue,s->queue.memory);cb_live_queue_push(&s->queue,pcm,sizeof(pcm));cb_live_queue_end(&s->queue,false);prior_bytes=bytes;wrong_ready=true;run(s);assert(bytes==prior_bytes&&start_packets==2&&ticket_calls==prior_calls);wrong_ready=false;direct_test=false;short_mode=0;
 puts("PASS direct WS: negotiated native auth, start input, matching ready recording before PCM, mismatched ready rejects, no HTTP ticket or fallback");
 cJSON *speech=cJSON_CreateObject();cJSON_AddBoolToObject(speech,"asrConfigured",false);cb_live_service_config(speech);assert(cb_live_feedback()==6);cJSON_ReplaceItemInObjectCaseSensitive(speech,"asrConfigured",cJSON_CreateBool(true));cb_live_service_config(speech);assert(cb_live_feedback()!=6);cJSON_Delete(speech);
 test_pages(s);
 test_text_publication();test_live_saves();
 test_empty_text_and_timing();
#ifdef CB_BOARD_V3_NON_TOUCH
 test_spark_text_seen();
#endif
 test_bootstrap_capabilities();
 test_finish_drains_tail();
 test_finish_handoff();
#ifdef CB_BOARD_V3_NON_TOUCH
 test_foreground_spark_finish();
 test_first_pcm_wake();
 test_slow_ready_one_pcm_packet();
 test_receive_slice_with_pcm();
 test_receive_while_pcm_blocked();
 test_foreground_spark_wifi_recovery();
#endif
 test_session_publication();
 for(unsigned mode=0;mode<4;mode++){
  cJSON *cap=cJSON_CreateObject();if(mode)cJSON_AddNumberToObject(cap,"captureIntentVersion",1);cb_live_service_config(cap);cJSON_Delete(cap);
  atomic_store(&direct_supported,true);direct_test=true;short_mode=0;emitted_size=0;
  atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);ui.follow=true;ui.phase=CB_UI_RECORDING;cb_wifi_ready=true;
  cb_record_t capture={.id="record_a"};if(mode!=2)strcpy(capture.context.frame_id,"action-ai");if(mode==3)strcpy(capture.context.revision,"vtq_0123456789abcdef0123456789abcdef0123456789abcdef");
  cb_live_begin(&capture,"turn_a",0);s=&sessions[0];assert(text_card->ask==(mode!=2));cb_live_feed(pcm,sizeof(pcm));cb_live_end(false);run(s);
  assert(!strcmp(start_intent,mode==0?"":mode==2?"note":"ask"));assert(session_phase==7);
  if(mode==3)assert(start_task_question&&!start_append);
 }
 direct_test=false;atomic_store(&capture_intent_supported,false);
 puts("PASS capture intent: Action isolated locally; negotiated ask/note on start; old server receives no unknown field");

 const char *text_fixture=getenv("CB_TEXT_FIXTURE");
 if(text_fixture){
  FILE *file=fopen(text_fixture,"rb");assert(file);size_t n=fread(wire,1,sizeof(wire)-1,file);assert(n&&feof(file));fclose(file);wire[n]=0;cJSON *events=cJSON_Parse(wire);assert(cJSON_IsArray(events));
  cb_text_card_reset(text_card);s->text_mode=true;atomic_store(&text_active,true);s->generation=atomic_load(&generation);preview_generation=s->generation;ui.follow=true;ui.phase=CB_UI_RECORDING;strcpy(ui.id,s->turn);preview_revision=published_revision=shown_revision=0;preview_published=0;
  const cJSON *first=cJSON_GetArrayItem(events,0);strcpy(s->record.id,cJSON_GetStringValue(cJSON_GetObjectItem(first,"recordingId")));
  cJSON *event;unsigned snapshots=0;incoming.used=0;incoming.started=false;incoming.remaining=0;
  cJSON_ArrayForEach(event,events){char *payload=cJSON_PrintUnformatted(event);enqueue(payload);free(payload);while(wire_pos<wire_size)assert(read_event_wait((void *)3,&incoming,s,&ready,&finished,3000)==0);const char *type=cJSON_GetStringValue(cJSON_GetObjectItem(event,"type"));if(!strcmp(type,"text_preview")){snapshots++;assert(preview_revision==snapshots);now+=600;cb_live_preview_poll();assert(published_revision==snapshots);assert(cb_live_preview_frame(frame,s->turn));cb_live_preview_shown(true);assert(shown_revision==snapshots);}}
  assert(snapshots>=2&&text_card->final&&text_card->glyph_count);unsigned last=preview_revision;
  cJSON *stale=cJSON_Parse("{\"type\":\"text_preview\",\"recordingId\":\"wrong\",\"font\":\"mono24-v1\",\"revision\":999,\"text\":\"\",\"omittedChars\":0,\"final\":false}");text_event(s,stale,"text_preview");assert(preview_revision==last);cJSON_Delete(stale);cJSON_Delete(events);
  puts("PASS actual text wire: fragmented glyph/context/snapshot, native card draw, 600ms publication, real display receipt gating, wrong recording rejected");
 }

 test_connection_reuse();
#ifdef CB_BOARD_V3_NON_TOUCH
 test_sparks_warm_window();
#endif
 test_radio_deferred();
 test_answer_fast_path();
 test_conversation_window();
 /* Receiving/drawing a task question is not proof that its pixels reached
    the display. Verify the same callback used by the production driver. */
 cJSON *tq=cJSON_Parse("{\"version\":1,\"draftId\":\"draft\",\"expectedVersion\":1,\"questionToken\":\"vtq_0123456789abcdef0123456789abcdef0123456789abcdef\",\"question\":\"Which time?\",\"choices\":[]}");
 cb_choice_clear(&choice);assert(cb_choice_task_accept(&choice,tq,"task-record"));
 ui=(cb_record_ui_t){.ask=true,.card=true,.native_card=true,.follow=true,.focused=true};strcpy(ui.id,"task-record");
 cb_record_active=false;cb_display_busy=false;preview_generation=drawn_generation=atomic_load(&generation);drawn_revision=1;drawn_document=true;choice.drawn=choice.epoch;
 strcpy(card_question_token,"vtq_0123456789abcdef0123456789abcdef0123456789abcdef");strcpy(drawn_question_token,card_question_token);
 cJSON *proof=cJSON_Parse("{\"bundleRevision\":\"old\",\"frameId\":\"old\",\"displayState\":\"unconfirmed\"}");
 xSemaphoreTake(cb_lock,0);cb_live_question_status_locked(proof);xSemaphoreGive(cb_lock);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"displayState")),"unconfirmed"));
 cb_live_preview_shown(false);assert(choice.shown!=choice.epoch);
 cb_live_preview_shown(true);xSemaphoreTake(cb_lock,0);cb_live_question_status_locked(proof);xSemaphoreGive(cb_lock);
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"bundleRevision")),card_question_token));assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"frameId")),"task-record"));
 cJSON_ReplaceItemInObject(proof,"displayState",cJSON_CreateString("unconfirmed"));cb_display_busy=true;
 xSemaphoreTake(cb_lock,0);cb_live_question_status_locked(proof);xSemaphoreGive(cb_lock);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"displayState")),"unconfirmed"));cb_display_busy=false;
 ui.follow=false;xSemaphoreTake(cb_lock,0);cb_live_question_status_locked(proof);xSemaphoreGive(cb_lock);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"displayState")),"unconfirmed"));
 ui.follow=true;cb_live_preview_shown(false);xSemaphoreTake(cb_lock,0);cb_live_question_status_locked(proof);xSemaphoreGive(cb_lock);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"displayState")),"unconfirmed"));
 cb_live_preview_shown(true);xSemaphoreTake(cb_lock,0);cb_live_question_hidden_locked();cb_live_question_status_locked(proof);xSemaphoreGive(cb_lock);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"displayState")),"unconfirmed"));
 cJSON_Delete(proof);cJSON_Delete(tq);cb_choice_clear(&choice);
 puts("PASS task question display proof: receive/draw/failure cannot ACK, actual shown callback binds exact token/recording, busy and abandoned cards reject");
 test_failed_audio_sent_trace();
 /* LAN must allocate its card renderer even though no cloud stream exists. */
 cloud_enabled=false;cb_text_card_free(text_card);text_card=NULL;available=false;
 atomic_store(&sessions[0].state,0);atomic_store(&sessions[1].state,0);atomic_store(&producing,-1);
 assert(cb_live_start()&&available&&text_card);
 cb_record_t lan_record={.id="lan-first"};strcpy(lan_record.context.frame_id,"action-ai");
 unsigned lan_generation=atomic_load(&generation);cb_live_begin(&lan_record,"lan-first",0);
 assert(preview_generation>lan_generation&&!strcmp(preview_owner,"lan-first")&&text_card->ask&&atomic_load(&producing)==-1);
 strcpy(lan_record.id,"lan-second");cb_live_begin(&lan_record,"lan-first",1);assert(!strcmp(preview_owner,"lan-first"));
 test_conversation_window();assert(cb_live_preview_frame(frame,"turn_a"));
 puts("PASS LAN native card: real renderer initialized without cloud streaming, recording generation reset, segmented owner preserved, received card draws");
 free(frame);free(incoming.data);cJSON_Delete(j);cJSON_Delete(newer);puts("PASS real live module with synthetic transport: ready identity before PCM, exact packets/finish, writable masked control frames, fragmented 70 KB preview/hash/current-generation checks, 2 s publication, header/footer preservation, actual-show receipt; no durable ACK or physical TLS claim");
}

bool cb_record_ui_card_current_locked(const char *id,const char *message){assert(held);return !reject_answer_publish&&ui.follow&&!ui.failure&&ui.phase>=CB_UI_SAVED&&ui.phase<CB_UI_FAILED&&!strcmp(ui.id,id)&&!strcmp(ui.message,message);}
void cb_record_ui_native_locked(void){ui.native_card=true;}
#ifdef CB_BOARD_V3_NON_TOUCH
char cb_local_spark_selection[CB_ID];
cb_bundle_t cb_bundle;
atomic_bool cb_audio_unsaved;
bool cb_panel_active(void){return false;}
bool cb_display_is_standby_locked(void){return false;}
bool cb_network_spark_owner_locked(const char owner[65]){
    assert(held);return expected_receiver&&(!strcmp(owner,"receiver")||!strcmp(owner,spark_owner));
}
void cb_network_spark_history_wake(void){assert(held);}
void cb_record_ui_resume_spark_locked(const char *recording,const char *message,const char *thread){
 static unsigned generation;
 assert(held);
 ui=(cb_record_ui_t){.spark_history=++generation,.follow=true,.focused=true,.phase=CB_UI_TEXT_READY};
 strcpy(ui.id,recording);strcpy(ui.message,message);strcpy(ui.thread,thread);
}
void cb_record_ui_resume_oc_locked(const cb_context_t *context,const char *recording,const char *message){
 assert(held);
 ui=(cb_record_ui_t){.restored_oc=true,.ask=true,.oc=true,.follow=true,.focused=true,.phase=CB_UI_TEXT_READY};
 strcpy(ui.id,recording);strcpy(ui.message,message);strcpy(ui.thread,context->thread_id);
}
void cb_record_ui_resume_kanshan_locked(const cb_context_t *context,const char *recording,const char *message){
    cb_record_ui_resume_oc_locked(context,recording,message);
    ui.kanshan=true;ui.oc=ui.restored_oc=false;
}
#endif
void cb_record_ui_text_layout_locked(unsigned version){assert(held);ui.compact_text=version==2;}
void cb_record_ui_mindshell_shown_locked(const char *token){assert(held);assert(token);}
cb_record_ui_t cb_record_ui_snapshot_locked(void){assert(held);return ui;}
