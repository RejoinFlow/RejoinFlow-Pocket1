void *xSemaphoreCreateMutex(void);
#include <windows.h>
#include "../main/cloud_transport.c"
#include "../main/record_ui.h"
#include <assert.h>
#include "cache-events-fixture.h"
SemaphoreHandle_t cb_lock;
atomic_bool cb_wifi_ready=true,cb_reconfiguring,cb_always_on;
atomic_bool cb_record_active,cb_rec_pressed,cb_audio_unsaved,cb_record_provisional;
static bool standby_pending;
bool cb_pm_standby_pending(void){return standby_pending;}
atomic_uint cb_pending;
static bool busy,hold_network_lane;static uint64_t clock_ms;static int scenario,timeout,opens,cleanups,reads,transport_closes,headers,read_waits;
static uint64_t live_at;static bool tls_reusable=true,realtime_request;
static bool persistent_response=true;
static const char *request_type;
static bool request_offer,request_digest;
static const uint8_t *binary_body;
static size_t binary_length,binary_written;
static const char sample_digest[]="2d01893d876ab62dda8ef6b49bc51bb00182a72bf52281616120858fea6a37ec";
static unsigned lane_wait,yields,state_reports;
static uint64_t urgent_at;
static uint64_t navigation_until,refresh_at;
unsigned cb_cloud_ui_remaining_ms(void){return navigation_until>clock_ms?(unsigned)(navigation_until-clock_ms):0;}
bool cb_cloud_ui_pending(void){return cb_cloud_ui_remaining_ms()!=0;}
/* Model the SDK's *inner* loop: a positive timeout may be paid for every
 * fragment; zero returns EAGAIN (or accumulated body bytes) at the first gap. */
static unsigned fragment_period,header_fragments,body_fragments,body_used;
static uint64_t next_fragment,busy_at;
static int header_goal,declared_bytes;
static uint64_t connect_ready_at;
static HANDLE status_at_headers,audio_at_lock,status_released;
static DWORD status_owner_thread;
static uint64_t status_released_at;
static int status_thread_result,audio_thread_result;
static unsigned owner_stage;
static uint64_t owner_ready_after;
static const char *waiter_path="/v1/recordings";
static esp_http_client_method_t waiter_method=HTTP_METHOD_POST;
static void owner_waiter_gate(void){SetEvent(status_at_headers);assert(WaitForSingleObject(audio_at_lock,5000)==WAIT_OBJECT_0);}
static const char body_json[]={"{\"ok\":true}"};
static void observe_rec(void){if(busy_at&&clock_ms>=busy_at&&!busy){busy=true;live_at=clock_ms;}}
static bool fragment_ready(void){
 if(clock_ms<next_fragment){
  uint64_t gap=next_fragment-clock_ms;
  if((uint64_t)timeout<gap){clock_ms+=(unsigned)timeout;observe_rec();return false;}
  clock_ms=next_fragment;observe_rec();
 }
 next_fragment+=fragment_period;return true;
}
uint64_t cb_now(void){return clock_ms;}
bool cb_power_shutting_down(void){return false;}
static bool handoff_panel_active;
bool cb_panel_handoff_active(void){return handoff_panel_active;}
bool cb_live_busy(void){return busy;}
#ifdef CB_BOARD_V3_NON_TOUCH
static uint64_t spark_prepare_at,spark_prepare_until,fixture_headers_at,fixture_status_at;
static unsigned history_session;
static cb_record_ui_t receipt_ui;
static const char *verified_id="";
static bool fixture_routine_heartbeat;
bool cb_network_receipt_card_waiting(void){
 return fixture_routine_heartbeat&&atomic_load(&foreground_waiters)&&cb_record_ui_receipt_card(&receipt_ui,verified_id);
}
static uint64_t leave_history_at;
static const char warm_history[]="/v1/recordings/test-id/screen-result?cardPreviewVersion=1&cardLayoutVersion=2&mindShellChoiceVersion=1&taskQuestionVersion=1&cardPage=0&afterCardRevision=&sparkExcerptVersion=1";
unsigned cb_network_spark_http_session(const char *recording,size_t length){
 return !cb_pending&&!cb_rec_pressed&&!(leave_history_at&&clock_ms>=leave_history_at)&&length==7&&
        !memcmp(recording,"test-id",length)?history_session:0;
}
bool cb_live_spark_prepare_active(void){return spark_prepare_at&&clock_ms>=spark_prepare_at&&clock_ms<spark_prepare_until;}
#endif
static bool radio_paused,pause_on_lock,press_rec_on_lock;
static uint64_t radio_pause_at;
bool cb_live_radio_paused(void){return radio_paused;}
static uint64_t saved_at;
bool cb_network_defer_background(void){return saved_at&&clock_ms>=saved_at;}
void cb_live_http_yield(void){yields++;}
bool cb_cloud_enabled(void){return true;}
static bool clock_ready=true;
bool cb_network_clock_ready(void){return clock_ready;}
void cb_network_clock_tick(void){}
void cb_network_state_cloud_http(int status){(void)status;state_reports++;}
static unsigned no_reply_count;
static bool suppress_http_status;
void cb_cloud_dial_no_http_reply(void){no_reply_count++;}
void cb_cloud_dial_status(cJSON *out){(void)out;}
static cb_cloud_config_t cfg={.base_url="https://synthetic.example",.token="synthetic-test-only"};
const cb_cloud_config_t *cb_cloud_config(void){return &cfg;}
esp_transport_handle_t cb_tls_session_get(const char *o,uint64_t t){(void)o;(void)t;return (void *)2;}
esp_transport_handle_t cb_tls_session_borrow(void){return (void *)2;}
static bool (*dial_preempt)(void);
void cb_cloud_dial_set_live_preempt(esp_transport_handle_t t,bool (*should_yield)(void)){
 assert(t==(void *)2);dial_preempt=should_yield;
}
void cb_tls_session_remember(void){}
bool cb_tls_session_reusable(const char *o,uint64_t t){(void)o;(void)t;return tls_reusable;}
void cb_tls_session_close(void){transport_closes++;}
static unsigned tls_failures;
void cb_tls_session_failed(void){assert(!client&&transport_closes>0);tls_failures++;}
static unsigned tls_resets;
void cb_tls_session_reset(void){tls_resets++;}
int esp_crt_bundle_attach(void *c){(void)c;return 0;}
void vTaskDelay(unsigned t){clock_ms+=t;if(radio_pause_at&&clock_ms>=radio_pause_at)radio_paused=true;if(scenario==1)busy=true;if(urgent_at&&clock_ms>=urgent_at)foreground_waiters=1;if(refresh_at&&clock_ms>=refresh_at){refresh_at=0;cb_cloud_events_refresh_hint();}observe_rec();}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c){assert(c->is_async&&c->disable_auto_redirect&&c->crt_bundle_attach);return (void *)3;}
int esp_http_client_cleanup(esp_http_client_handle_t c){(void)c;if(scenario==13||scenario==14)assert(GetCurrentThreadId()==status_owner_thread);cleanups++;return 0;}
int esp_http_client_set_url(esp_http_client_handle_t c,const char *s){(void)c;(void)s;return 0;}
int esp_http_client_set_timeout_ms(esp_http_client_handle_t c,int ms){(void)c;timeout=ms;return 0;}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool audio_put;
#endif
int esp_http_client_set_method(esp_http_client_handle_t c,esp_http_client_method_t m){
 (void)c;(void)m;
#ifdef CB_BOARD_V3_NON_TOUCH
 audio_put=m==HTTP_METHOD_PUT;
#endif
 return 0;
}
int esp_http_client_set_header(esp_http_client_handle_t c,const char *a,const char *b){
 (void)c;
 if(!strcmp(a,"Content-Type"))request_type=b;
 if(!strcmp(a,"X-Continue-Raw-Upload")){assert(!strcmp(b,"binary-offset-v1"));request_offer=true;}
 if(!strcmp(a,"X-Content-SHA256")){assert(!strcmp(b,sample_digest));request_digest=true;}
 return 0;
}
int esp_http_client_delete_header(esp_http_client_handle_t c,const char *name){
 (void)c;
 if(!strcmp(name,"X-Continue-Raw-Upload"))request_offer=false;
 if(!strcmp(name,"X-Content-SHA256"))request_digest=false;
 return 0;
}
int esp_http_client_open(esp_http_client_handle_t c,int n){(void)c;opens++;
 if(binary_body)assert((size_t)n==binary_length&&request_digest&&!request_offer&&!strcmp(request_type,"application/octet-stream"));
 if(scenario==13&&GetCurrentThreadId()==status_owner_thread&&owner_stage==0){owner_waiter_gate();return ESP_ERR_HTTP_EAGAIN;}
 return scenario==1||((scenario==8||scenario==12)&&clock_ms<connect_ready_at)?ESP_ERR_HTTP_EAGAIN:0;}
static const char *write_expected;
static size_t request_offset;
static unsigned write_attempts;
static const char *retry_bytes;
static int retry_length;
int esp_http_client_write(esp_http_client_handle_t c,const char *b,int n){
 (void)c;
 if(binary_body){
  assert((size_t)n<=binary_length-binary_written&&!memcmp(b,binary_body+binary_written,(size_t)n));
  binary_written+=(size_t)n;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(audio_put||dial_preempt){assert(timeout==AUDIO_WRITE_POLL_MS&&n<=AUDIO_WRITE_BLOCK);}
 else
#endif
 assert(timeout==(realtime_request?5000:1000));
 if(scenario==13&&GetCurrentThreadId()==status_owner_thread&&owner_stage==1){owner_waiter_gate();return 0;}
 if(scenario==10){
#ifdef CB_BOARD_V3_NON_TOUCH
  if(audio_put)clock_ms+=(unsigned)timeout;
#endif
  return 0;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(scenario==16){
  if(write_attempts++==0)return 2; /* Some body bytes went out, then the socket blocked. */
  clock_ms+=(unsigned)timeout;observe_rec();return 0;
 }
 if(scenario==15){
  if(write_attempts++==0){assert(!memcmp(b,write_expected,13));return 13;}
  assert(!memcmp(b,write_expected+13,(size_t)n));
  return ESP_TLS_ERR_SSL_WANT_WRITE;
 }
#endif
 if(scenario==9){
  assert(!memcmp(b,write_expected+request_offset,(size_t)n));
  if(retry_bytes)assert(b==retry_bytes&&n==retry_length);
  retry_bytes=b;retry_length=n;
  switch(write_attempts++){
   case 0:return 0;
   case 1:return ESP_TLS_ERR_SSL_WANT_WRITE;
   case 2:n=13;break;
   case 3:return ESP_TLS_ERR_SSL_WANT_READ;
   case 4:errno=EINTR;return -1;
  }
  retry_bytes=NULL;
  request_offset+=(size_t)n;
 }
 return n;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c){
 (void)c;assert(timeout==(realtime_request?5000:0));
#ifdef CB_BOARD_V3_NON_TOUCH
 if(scenario==17)return fixture_headers_at&&clock_ms>=fixture_headers_at?11:-ESP_ERR_HTTP_EAGAIN;
#endif
 if((scenario==13||scenario==14)&&GetCurrentThreadId()==status_owner_thread&&owner_stage==2){
  owner_waiter_gate();
  if(!owner_ready_after||clock_ms<1000000+owner_ready_after)return -ESP_ERR_HTTP_EAGAIN;
 }
 if(scenario==2){busy=true;return -ESP_ERR_HTTP_EAGAIN;}
 if(scenario==4&&headers++==0)return -ESP_ERR_HTTP_EAGAIN;
 if(scenario==6||scenario==12){
  while((int)header_fragments<header_goal){if(!fragment_ready())return -ESP_ERR_HTTP_EAGAIN;header_fragments++;}
 }
 return scenario==11?0:scenario==7?declared_bytes:11;
}
int esp_http_client_get_status_code(esp_http_client_handle_t c){
 (void)c;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(scenario==17)return fixture_status_at&&clock_ms>=fixture_status_at?200:0;
#endif
 return suppress_http_status?0:200;
}
int esp_http_client_read(esp_http_client_handle_t c,char *b,int n){
 (void)c;assert(n>0&&n<=1024);assert(timeout==(realtime_request?5000:0));
 if(scenario==13&&GetCurrentThreadId()==status_owner_thread&&owner_stage==3){owner_waiter_gate();return -ESP_ERR_HTTP_EAGAIN;}
 if(scenario==11){
  unsigned left=(unsigned)declared_bytes-body_used;
  if(!left){reads++;return 0;}
  if((unsigned)n>left)n=(int)left;
  for(int i=0;i<n;i++,body_used++)b[i]=body_used<11?body_json[body_used]:' ';
  return n;
 }
 if(scenario==5){if(!busy){busy=true;live_at=clock_ms;}return -ESP_ERR_HTTP_EAGAIN;}
 if(scenario==4&&read_waits++==0)return -ESP_ERR_HTTP_EAGAIN;
 if(scenario==7){
  int at=0;
  while(at<n&&body_used<(unsigned)declared_bytes){
   if(!fragment_ready())return at?at:-ESP_ERR_HTTP_EAGAIN;
   b[at++]=declared_bytes==11?body_json[body_used]:' ';body_used++;body_fragments++;
  }
  return at;
 }
 assert(n>=11);memcpy(b,body_json,11);reads++;return 11;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c){(void)c;return scenario==11?reads>0:scenario==7?body_used==(unsigned)declared_bytes:reads>0;}
bool esp_http_client_is_persistent_connection(esp_http_client_handle_t c){assert(c);return persistent_response;}
int esp_http_client_get_errno(esp_http_client_handle_t c){(void)c;return 0;}
int esp_http_client_get_and_clear_last_tls_error(esp_http_client_handle_t c,int *a,int *b){(void)c;*a=*b=0;return 0;}
static void test_opportunistic(void){
 busy=false;busy_at=saved_at=urgent_at=0;foreground_waiters=0;cb_record_active=false;cb_pending=0;radio_paused=false;scenario=3;reads=0;
 int status,before_opens=opens;unsigned before_yields=yields;hold_network_lane=true;
 const char *idle[]={"/events?after=0&wait=0","/v1/device/settings","/v1/books/device/test/catalog","/v1/device-bundles/test/manifest"};
 for(unsigned i=0;i<sizeof(idle)/sizeof(*idle);i++)assert(!cb_cloud_request(HTTP_METHOD_GET,idle[i],NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&!lane_wait&&opens==before_opens&&yields==before_yields);
 cJSON *body=cJSON_CreateObject();assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&status==CB_CLOUD_LANE_BUSY&&!lane_wait&&opens==before_opens&&yields==before_yields);
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&status==-1&&lane_wait==6000&&yields==before_yields+1);
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/recordings",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&lane_wait==6000);
 hold_network_lane=false;reads=0;before_yields=yields;cJSON *r=cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status);assert(r&&status==200&&!lane_wait&&yields==before_yields&&!strcmp(last_request,"preheat"));cJSON_Delete(r);
 before_opens=opens;cJSON_AddBoolToObject(body,"openIfSingle",true);assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&opens==before_opens);cJSON_DeleteItemFromObjectCaseSensitive(body,"openIfSingle");assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/selections",body,90000,&status)&&opens==before_opens);
 unsigned before_reports=state_reports;strcpy(failure,"prior_failure");scenario=8;connect_ready_at=clock_ms+20000;uint64_t before=clock_ms;
 assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-before>=8000&&clock_ms-before<=8010&&state_reports==before_reports&&!strcmp(failure,"prior_failure"));
 scenario=6;header_goal=10000;header_fragments=0;fragment_period=100;next_fragment=clock_ms+100;before=clock_ms;
 assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-before>=8000&&clock_ms-before<=8010&&state_reports==before_reports&&!strcmp(failure,"prior_failure"));
 scenario=12;connect_ready_at=clock_ms+3000;header_goal=10000;header_fragments=0;fragment_period=100;next_fragment=connect_ready_at+100;before=clock_ms;
 assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-before>=8000&&clock_ms-before<=8010&&state_reports==before_reports&&!strcmp(failure,"prior_failure"));
 scenario=8;connect_ready_at=clock_ms+20000;urgent_at=clock_ms+40;before=clock_ms;
 assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-before<=50&&state_reports==before_reports&&!strcmp(failure,"prior_failure"));urgent_at=0;foreground_waiters=0;
 scenario=8;connect_ready_at=clock_ms+20000;urgent_at=clock_ms+40;before=clock_ms;
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/events?after=0&wait=0",NULL,32768,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-before<=50&&state_reports==before_reports&&!strcmp(failure,"prior_failure"));urgent_at=0;foreground_waiters=0;
 before_opens=opens;cb_pending=1;assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status)&&status==CB_CLOUD_LANE_BUSY&&opens==before_opens);cJSON_Delete(body);
 const char *spark_status="/v1/recordings/test-id/screen-result";
 scenario=3;reads=0;saved_at=clock_ms;
 r=cb_cloud_request(HTTP_METHOD_GET,spark_status,NULL,8192,&status);
 assert(r&&status==200&&!lane_wait);cJSON_Delete(r);
 before_opens=opens;
 cb_rec_pressed=true;
 assert(!cb_cloud_request(HTTP_METHOD_GET,spark_status,NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY);
 cb_rec_pressed=false;cb_audio_unsaved=true;
 assert(!cb_cloud_request(HTTP_METHOD_GET,spark_status,NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY);
 cb_audio_unsaved=false;standby_pending=true;
 assert(!cb_cloud_request(HTTP_METHOD_GET,spark_status,NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&opens==before_opens);
#ifdef CB_BOARD_V3_NON_TOUCH
 const char *spark_excerpt="/v1/recordings/test-id/screen-result?sparkExcerptVersion=1";
 assert(!cb_cloud_standby_spark_result("/events?after=0",16384,&status,clock_ms+100)&&status<0);
 assert(!cb_cloud_standby_spark_result(spark_excerpt,16385,&status,clock_ms+100)&&status<0);
 assert(!cb_cloud_standby_spark_result(spark_excerpt,16384,&status,clock_ms)&&status==CB_CLOUD_LANE_BUSY);
 cb_rec_pressed=true;
 assert(!cb_cloud_standby_spark_result(spark_excerpt,16384,&status,clock_ms+500)&&status==CB_CLOUD_LANE_BUSY);
 cb_rec_pressed=false;reads=0;scenario=3;
 r=cb_cloud_standby_spark_result(spark_excerpt,16384,&status,clock_ms+1000);
 assert(r&&status==200);cJSON_Delete(r);
#endif
 standby_pending=false;cb_pending=0;saved_at=0;
 puts("PASS visible Spark result checks during queued upload backoff still yield to REC, unsaved audio and standby");
 puts("PASS idle QoS: preheat/events/maintenance never wait or evict parked TLS; foreground/audio retain 6s; preheat total 8s, urgent work yields, busy/deadline preserve network state, dispatch guard holds");
}
static DWORD WINAPI slow_status_owner(void *unused){
 (void)unused;status_owner_thread=GetCurrentThreadId();
 cJSON *body=cJSON_CreateObject();cJSON_AddBoolToObject(body,"synthetic",true);
 cJSON *r=cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",body,100,&status_thread_result);
 assert((r!=NULL)==(owner_ready_after!=0));cJSON_Delete(r);cJSON_Delete(body);return 0;
}
static DWORD WINAPI waiting_audio_owner(void *unused){
 (void)unused;cJSON *r=cb_cloud_request(waiter_method,waiter_path,NULL,100,&audio_thread_result);
 assert(r&&audio_thread_result==200);cJSON_Delete(r);return 0;
}
static void replay_status_owner(unsigned stage,const char *path,esp_http_client_method_t method,unsigned completes_ms,unsigned yield_ms,bool warm){
 busy=false;busy_at=saved_at=urgent_at=refresh_at=0;navigation_until=0;foreground_waiters=0;
 cb_record_active=false;cb_pending=1;radio_paused=false;scenario=3;reads=0;clock_ms=1000000;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(path==warm_history)cb_pending=0;
#endif
 cb_cloud_tls_discard_http();
 if(warm){
  int code;cJSON *prior=cb_cloud_request(HTTP_METHOD_POST,"/v1/recordings",NULL,100,&code);
  assert(prior&&code==200&&http_complete&&client);cJSON_Delete(prior);
 }
 scenario=13;reads=0;
 owner_stage=stage;owner_ready_after=completes_ms;waiter_path=path;waiter_method=method;
 unsigned reports_before=state_reports;int cleanups_before=cleanups;strcpy(failure,"prior_failure");
 status_released_at=0;status_at_headers=CreateEventW(NULL,TRUE,FALSE,NULL);
 audio_at_lock=CreateEventW(NULL,TRUE,FALSE,NULL);status_released=CreateEventW(NULL,TRUE,FALSE,NULL);
 assert(status_at_headers&&audio_at_lock&&status_released);
 HANDLE status=CreateThread(NULL,0,slow_status_owner,NULL,0,NULL);assert(status);
 assert(WaitForSingleObject(status_at_headers,5000)==WAIT_OBJECT_0);
 HANDLE audio=CreateThread(NULL,0,waiting_audio_owner,NULL,0,NULL);assert(audio);
 assert(WaitForSingleObject(status,5000)==WAIT_OBJECT_0&&WaitForSingleObject(audio,5000)==WAIT_OBJECT_0);
 printf("REPLAY pending audio waited %llu ms for slow status owner\n",(unsigned long long)(status_released_at-1000000));
 fflush(stdout);
 assert(!atomic_load(&audio_waiters));
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(!atomic_load(&history_waiters));
#endif
 if(completes_ms){assert(status_released_at-1000000==completes_ms&&status_thread_result==200&&cleanups==cleanups_before&&state_reports==reports_before+2&&http_complete&&client);}
 else if(yield_ms){assert(status_released_at-1000000>=yield_ms&&status_released_at-1000000<=yield_ms+10&&status_thread_result==CB_CLOUD_LANE_BUSY&&cleanups==cleanups_before+1&&state_reports==reports_before+1);}
 else assert(status_released_at-1000000==30000&&status_thread_result==-1&&state_reports==reports_before+2);
 assert(audio_thread_result==200);
 CloseHandle(status);CloseHandle(audio);CloseHandle(status_at_headers);CloseHandle(audio_at_lock);CloseHandle(status_released);
 scenario=3;cb_pending=0;
}
static void test_pending_audio_owner_yield(void){
 replay_status_owner(2,"/v1/recordings",HTTP_METHOD_POST,0,750,false);
 replay_status_owner(0,"/v1/recordings/a/chunks/0",HTTP_METHOD_PUT,0,750,true);
 replay_status_owner(1,"/v1/recordings/a/finish",HTTP_METHOD_POST,0,750,true);
 replay_status_owner(3,"/v1/recordings",HTTP_METHOD_POST,0,750,false);
 replay_status_owner(2,"/v1/recordings",HTTP_METHOD_POST,500,750,true);
 replay_status_owner(2,"/v1/connectors/operations",HTTP_METHOD_POST,0,0,false);
#ifdef CB_BOARD_V3_NON_TOUCH
 replay_status_owner(2,"/v1/recordings",HTTP_METHOD_POST,2000,4500,true);
 replay_status_owner(2,"/v1/recordings",HTTP_METHOD_POST,0,4500,true);
 replay_status_owner(3,"/v1/recordings",HTTP_METHOD_POST,0,4500,true);
 puts("PASS V3 warm status: completed warm POST preserves TLS at 2 s, yields at 4.5 s; cold, connect and partial write still yield at 750 ms");
#endif
 /* Pending/backoff has no lock waiter: status still has its ordinary budget,
    including the first cold capability handshake and later lease heartbeats. */
 scenario=8;cb_pending=2;busy=false;busy_at=0;reads=0;connect_ready_at=clock_ms+10428;
 uint64_t began=clock_ms;int status;cJSON *r=cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status);
 assert(r&&status==200&&clock_ms-began>=10428&&!audio_waiters);cJSON_Delete(r);
 for(unsigned backoff=2000;backoff<=32000;backoff*=2){
  clock_ms+=backoff;scenario=3;reads=0;r=cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status);
  assert(r&&status==200&&!audio_waiters);cJSON_Delete(r);
 }
 hold_network_lane=true;assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/recordings",NULL,100,&status)&&status==CB_CLOUD_LANE_BUSY&&!audio_waiters);hold_network_lane=false;
 unsigned prior_opens=opens;clock_ready=false;
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status)&&opens==(int)prior_opens&&!audio_waiters);clock_ready=true;cb_pending=0;
 puts("PASS a real queued audio request makes its slow status owner yield within 750 ms; owner releases TLS and original upload succeeds");
 puts("PASS metadata/chunk/finish counter cleanup; connect/write/header/body handoff; short warm status; unrelated control; 2-32 s outbox backoff; unchanged cold capability and trusted-clock gates");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void test_bound_history_lane(void){
 history_session=7;
 replay_status_owner(0,warm_history,HTTP_METHOD_GET,0,750,false);
 replay_status_owner(2,warm_history,HTTP_METHOD_GET,0,750,true);
 replay_status_owner(3,warm_history,HTTP_METHOD_GET,0,750,true);
 replay_status_owner(2,warm_history,HTTP_METHOD_GET,500,750,true);
 /* Identical realtime-content route without a bound Sparks history keeps its
    ordinary wait class, and a completed short status still preserves TLS. */
 replay_status_owner(2,"/v1/recordings/test-id/screen-result?cardPreviewVersion=1&cardLayoutVersion=2&cardPage=0",HTTP_METHOD_GET,0,0,true);
 int status,prior=opens;
 cb_pending=1;assert(!cb_cloud_request(HTTP_METHOD_GET,warm_history,NULL,100,&status)&&status==CB_CLOUD_LANE_BUSY&&opens==prior);cb_pending=0;
 history_session=0;assert(!cb_cloud_request(HTTP_METHOD_GET,warm_history,NULL,100,&status)&&opens==prior);
 history_session=7;hold_network_lane=true;
 assert(!cb_cloud_request(HTTP_METHOD_GET,warm_history,NULL,100,&status)&&!history_waiters&&opens==prior);hold_network_lane=false;
 press_rec_on_lock=true;assert(!cb_cloud_request(HTTP_METHOD_GET,warm_history,NULL,100,&status)&&opens==prior);cb_rec_pressed=false;
 scenario=7;declared_bytes=11;fragment_period=1500;body_used=0;next_fragment=clock_ms+fragment_period;
 uint64_t began=clock_ms;cJSON *r=cb_cloud_request(HTTP_METHOD_GET,warm_history,NULL,100,&status);
 assert(r&&status==200&&clock_ms-began==16500&&body_used==11);cJSON_Delete(r);
 body_used=0;declared_bytes=100;fragment_period=2500;next_fragment=clock_ms+fragment_period;began=clock_ms;
 assert(!cb_cloud_request(HTTP_METHOD_GET,warm_history,NULL,100,&status)&&clock_ms-began==30000&&body_used>0);
 body_used=0;fragment_period=100;next_fragment=clock_ms+fragment_period;leave_history_at=clock_ms+121;began=clock_ms;
 assert(!cb_cloud_request(HTTP_METHOD_GET,warm_history,NULL,100,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-began==200);leave_history_at=0;
 declared_bytes=11;body_used=0;fragment_period=1500;next_fragment=clock_ms+fragment_period;began=clock_ms;
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/recordings/test-id/screen-result?cardPreviewVersion=1",NULL,100,&status)&&clock_ms-began==12000);
 scenario=3;reads=0;history_session=0;
 puts("PASS active bound history makes a slow status POST yield in 750 ms, short status completes, slow 16.5s document finishes, 30s hard cap, REC and supersession cancel");
}
static void test_received_spark_lane(void){
 const char path[]="/v1/recordings/test-id/screen-result?cardPreviewVersion=1&cardLayoutVersion=2&mindShellChoiceVersion=1&taskQuestionVersion=1&cardPage=-1&afterCardRevision=";
 receipt_ui=(cb_record_ui_t){.phase=CB_UI_RECEIVED,.card=true,.follow=true,.focused=true};
 strcpy(receipt_ui.id,"test-id");verified_id="test-id";fixture_routine_heartbeat=true;
 replay_status_owner(2,path,HTTP_METHOD_GET,0,750,true);
 replay_status_owner(2,path,HTTP_METHOD_GET,500,750,true);
 verified_id="another";replay_status_owner(2,path,HTTP_METHOD_GET,0,0,true);
 verified_id="test-id";receipt_ui.native_card=true;replay_status_owner(2,path,HTTP_METHOD_GET,0,0,true);
 receipt_ui.native_card=false;fixture_routine_heartbeat=false;replay_status_owner(2,path,HTTP_METHOD_GET,0,0,true);
 receipt_ui.phase=CB_UI_SAVED;assert(!cb_record_ui_receipt_card(&receipt_ui,verified_id));
 receipt_ui.phase=CB_UI_RECEIVED;receipt_ui.focused=false;assert(!cb_record_ui_receipt_card(&receipt_ui,verified_id));
 memset(&receipt_ui,0,sizeof(receipt_ui));verified_id="";
 puts("PASS verified foreground Spark gets the stalled heartbeat lane after 750ms; short heartbeat, other receipt, cached card and interactive status retain normal behavior");
}
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
static DWORD WINAPI slow_background_owner(void *unused){
 (void)unused;status_owner_thread=GetCurrentThreadId();
 cJSON *body=waiter_method==HTTP_METHOD_PUT?cJSON_CreateObject():NULL;
 if(body)cJSON_AddStringToObject(body,"data","YWJj");
 cJSON *r=cb_cloud_request(waiter_method,waiter_path,body,8192,&audio_thread_result);
 assert((r!=NULL)==(audio_thread_result==200));
 cJSON_Delete(r);cJSON_Delete(body);return 0;
}
static DWORD WINAPI waiting_status_owner(void *unused){
 (void)unused;
 cJSON *body=cJSON_CreateObject();cJSON_AddBoolToObject(body,"synthetic",true);
 cJSON *r=cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",body,100,&status_thread_result);
 assert((r!=NULL)==(status_thread_result==200));
 cJSON_Delete(r);cJSON_Delete(body);return 0;
}
static void replay_status_waiter(const char *path,esp_http_client_method_t method,
                                 unsigned owner_ms,unsigned release_ms,int expected_owner,int expected_status,
                                 bool recent,bool required_cache){
 scenario=3;clock_ms=1000000;busy=false;busy_at=saved_at=urgent_at=refresh_at=navigation_until=0;
 foreground_waiters=status_waiters=audio_waiters=0;cb_record_active=cb_rec_pressed=cb_audio_unsaved=false;
 cb_always_on=false;cb_pending=0;standby_pending=radio_paused=false;reads=0;
 cb_cloud_tls_discard_http();cb_cloud_events_init(NULL);
 if(required_cache)cb_cloud_events_refresh_hint();
 status_priority_after=recent?1000000+STATUS_PRIORITY_INTERVAL_MS:0;
 unsigned reports_before=state_reports;int cleanups_before=cleanups;strcpy(failure,"prior_failure");
 waiter_path=path;waiter_method=method;owner_stage=2;owner_ready_after=owner_ms;
 scenario=14;status_released_at=0;
 status_at_headers=CreateEventW(NULL,TRUE,FALSE,NULL);
 audio_at_lock=CreateEventW(NULL,TRUE,FALSE,NULL);status_released=CreateEventW(NULL,TRUE,FALSE,NULL);
 assert(status_at_headers&&audio_at_lock&&status_released);
 HANDLE owner=CreateThread(NULL,0,slow_background_owner,NULL,0,NULL);assert(owner);
 assert(WaitForSingleObject(status_at_headers,5000)==WAIT_OBJECT_0);
 HANDLE waiter=CreateThread(NULL,0,waiting_status_owner,NULL,0,NULL);assert(waiter);
 assert(WaitForSingleObject(owner,5000)==WAIT_OBJECT_0&&WaitForSingleObject(waiter,5000)==WAIT_OBJECT_0);
 uint64_t elapsed=status_released_at-1000000;
 assert(elapsed>=release_ms&&elapsed<=release_ms+(expected_owner==CB_CLOUD_LANE_BUSY?10u:0u));
 assert(audio_thread_result==expected_owner&&status_thread_result==expected_status);
 assert(lane_wait==(recent?0:STATUS_PRIORITY_WAIT_MS));
 assert(state_reports==reports_before+(expected_owner==200)+(expected_status==200));
 assert(cleanups==cleanups_before+(expected_owner==CB_CLOUD_LANE_BUSY));
 assert(!atomic_load(&status_waiters)&&!atomic_load(&foreground_waiters));
 if(expected_status==200)assert(status_priority_after==(uint32_t)clock_ms+STATUS_PRIORITY_INTERVAL_MS);
 else{
  assert(status_priority_after==1000000+STATUS_PRIORITY_INTERVAL_MS);
  hold_network_lane=true;int status;
  assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status)&&status==-1&&!lane_wait);
  hold_network_lane=false;
 }
 CloseHandle(owner);CloseHandle(waiter);CloseHandle(status_at_headers);CloseHandle(audio_at_lock);CloseHandle(status_released);
 scenario=3;cb_cloud_events_init(NULL);
}
static void test_bounded_status_priority(void){
 const char *book="/v1/books/device/test/catalog";
 replay_status_waiter(book,HTTP_METHOD_GET,900,900,200,-1,true,false);
 replay_status_waiter(book,HTTP_METHOD_GET,500,500,200,200,false,false);
 replay_status_waiter(book,HTTP_METHOD_GET,2000,750,CB_CLOUD_LANE_BUSY,200,false,false);
 replay_status_waiter("/v1/page-frames/test",HTTP_METHOD_GET,3600,750,CB_CLOUD_LANE_BUSY,200,false,false);
 replay_status_waiter("/v1/device-bundles/test/manifest",HTTP_METHOD_GET,2000,2000,200,CB_CLOUD_LANE_BUSY,false,true);
 replay_status_waiter("/v1/recordings/test/chunks/0",HTTP_METHOD_PUT,2000,2000,200,CB_CLOUD_LANE_BUSY,false,false);
 hold_network_lane=true;int status;
 cb_rec_pressed=true;status_priority_after=0;
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status)&&status==-1&&!lane_wait&&!status_priority_after);
 cb_rec_pressed=false;standby_pending=true;
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status)&&status==-1&&!lane_wait&&!status_priority_after);
 standby_pending=false;cb_always_on=true;
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status)&&status==-1&&lane_wait==1200&&!status_priority_after);
 cb_always_on=false;hold_network_lane=false;
 press_rec_on_lock=true;int before_opens=opens;
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,100,&status)&&status==CB_CLOUD_LANE_BUSY&&
        lane_wait==STATUS_PRIORITY_WAIT_MS&&cb_rec_pressed&&opens==before_opens);
 cb_rec_pressed=false;
 puts("PASS delayed V3 heartbeat waits at most 1.2 s, ordinary book drains up to 750 ms, fresh status does not preempt, urgent cache and raw uploads keep their lane");
}
#endif
static void test_required_cache(void){
 busy=false;busy_at=saved_at=urgent_at=refresh_at=0;navigation_until=0;foreground_waiters=0;cb_record_active=false;cb_pending=0;radio_paused=false;scenario=3;reads=0;cb_cloud_events_init(NULL);
 unsigned hint=cb_cloud_events_refresh_hint(),before_yields=yields;int status,before_opens=opens;hold_network_lane=true;
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/device-bundles/test/manifest",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&lane_wait==6000&&yields==before_yields+1&&opens==before_opens&&cb_cloud_events_refresh_pending()==hint);
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/page-frames/test",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&lane_wait==6000&&cb_cloud_events_refresh_pending()==hint);
 before_yields=yields;const char *idle[]={"/v1/device/settings","/v1/books/device/test/catalog","/events?after=0&wait=0"};
 for(unsigned i=0;i<sizeof(idle)/sizeof(*idle);i++)assert(!cb_cloud_request(HTTP_METHOD_GET,idle[i],NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&!lane_wait&&yields==before_yields);
 cJSON *body=cJSON_CreateObject();assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&opens==before_opens);
 hold_network_lane=false;reads=0;cJSON *r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device-bundles/test/manifest",NULL,8192,&status);assert(r&&status==200&&lane_wait==6000&&cb_cloud_events_refresh_pending()==hint&&!cb_cloud_events_cursor());cJSON_Delete(r);
 /* An authenticated second hint arriving during frame I/O cannot be consumed
    by the earlier cache transaction's exact generation. */
 scenario=8;connect_ready_at=clock_ms+200;refresh_at=clock_ms+40;reads=0;r=cb_cloud_request(HTTP_METHOD_GET,"/v1/page-frames/test",NULL,8192,&status);assert(r&&status==200);cJSON_Delete(r);
 unsigned newer=cb_cloud_events_refresh_pending();assert(newer&&newer!=hint);cb_cloud_events_refresh_complete(hint);assert(cb_cloud_events_refresh_pending()==newer);cb_cloud_events_refresh_complete(newer);assert(!cb_cloud_events_refresh_pending());
 /* An unexpired nav alone retains foreground cache admission, bounded by the
    existing target TTL rather than starting a fresh six-second wait. */
 hold_network_lane=true;navigation_until=clock_ms+1500;assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/page-frames/test",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&lane_wait==1500);
 hold_network_lane=false;connect_ready_at=clock_ms+20000;uint64_t began=clock_ms;unsigned reports=state_reports;strcpy(failure,"prior_failure");assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/page-frames/test",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-began<=1500&&state_reports==reports&&!strcmp(failure,"prior_failure"));navigation_until=0;
 /* A refresh received after preheat started makes its owner yield too. */
 connect_ready_at=clock_ms+20000;refresh_at=clock_ms+40;began=clock_ms;assert(!cb_cloud_prepare_request(HTTP_METHOD_POST,"/handoff/preview",body,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&clock_ms-began<=50);cb_cloud_events_refresh_complete(cb_cloud_events_refresh_pending());
 hold_network_lane=true;before_yields=yields;assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/device-bundles/test/manifest",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&!lane_wait&&yields==before_yields);hold_network_lane=false;cJSON_Delete(body);
 puts("PASS required cache QoS: real refresh generations survive contention/metadata/frame I/O, manifest+frame foreground lane, idle stays zero, nav TTL cap, preheat yields to a new hint, no event cursor/display proof fabricated");
}
static void test_handoff_priority(void){
 busy=false;busy_at=saved_at=urgent_at=refresh_at=0;foreground_waiters=0;cb_record_active=false;cb_pending=0;radio_paused=false;hold_network_lane=false;
 int status,before_opens=opens;handoff_panel_active=true;
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/device/settings",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY&&opens==before_opens);
 handoff_panel_active=false;cb_cloud_events_init(NULL);cb_cloud_events_refresh_hint();
 scenario=8;connect_ready_at=clock_ms+20000;urgent_at=clock_ms+40;uint64_t before=clock_ms;
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/device-bundles/test/manifest",NULL,8192,&status));
 assert(status==CB_CLOUD_LANE_BUSY&&clock_ms-before>=750&&clock_ms-before<=810);
 urgent_at=0;foreground_waiters=0;scenario=3;navigation_until=0;
 puts("PASS Action priority: panel pauses new background requests; urgent in-flight cache gives foreground its lane within 750ms");
}
static void test_phone_radio_pause(void){
 for(unsigned stage=0;stage<5;stage++){
  busy=false;busy_at=saved_at=urgent_at=refresh_at=navigation_until=0;
  foreground_waiters=audio_waiters=0;cb_record_active=false;cb_pending=0;
  radio_paused=pause_on_lock=hold_network_lane=handoff_panel_active=false;
  realtime_request=false;reads=headers=read_waits=body_used=header_fragments=body_fragments=0;
  scenario=stage==0?8:stage==1?10:stage==3?7:6;
  connect_ready_at=clock_ms+20000;header_goal=10000;declared_bytes=4096;
  fragment_period=100;next_fragment=clock_ms+100;radio_pause_at=clock_ms+40;
  unsigned reports=state_reports;int closed=cleanups;uint64_t began=clock_ms;
  strcpy(failure,"before_phone");cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"data","YWJj");
  int status;cJSON *result=cb_cloud_request(stage==4?HTTP_METHOD_PUT:HTTP_METHOD_POST,
   stage==4?"/v1/recordings/original/chunks/0":"/v1/device/status",body,8192,&status);
  cJSON_Delete(body);assert(!result&&radio_paused&&clock_ms-began<=50);
#ifdef CB_BOARD_V3_NON_TOUCH
  assert(status==(stage==4?CB_CLOUD_CHUNK_REPLY_DEFERRED:CB_CLOUD_LANE_BUSY));
#else
  assert(status==(stage==4?CB_CLOUD_UPLOAD_REPLY_UNKNOWN:CB_CLOUD_LANE_BUSY));
#endif
  assert(cleanups==closed+1&&!client&&state_reports==reports&&!strcmp(failure,"before_phone"));
  radio_pause_at=0;radio_paused=false;
 }
 puts("PASS phone radio pause: current foreground connect/write/headers/body owners yield; written audio stays unknown, no remote failure or cross-task close");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void test_binary_raw_put(void){
 const char begin[]="/v1/recordings";
 const uint8_t bytes[]={0,1,0,0xff};
 cJSON *body=cJSON_CreateObject();int status;
 scenario=3;reads=0;busy=false;
 cJSON *reply=cb_cloud_request(HTTP_METHOD_POST,begin,body,100,&status);
 assert(reply&&status==200&&request_offer&&!request_digest&&!strcmp(request_type,"application/json"));
 cJSON_Delete(reply);
 cb_chunk_wait_t wait={.raw=bytes,.raw_bytes=sizeof(bytes),.raw_sha256=sample_digest};
 binary_body=bytes;binary_length=sizeof(bytes);binary_written=0;
 reply=cb_cloud_chunk_request("/v1/recordings/original/bytes/57160",NULL,100,&status,&wait);
 assert(reply&&status==200&&binary_written==sizeof(bytes));
 cJSON_Delete(reply);binary_body=NULL;
 wait=(cb_chunk_wait_t){0};
 reply=cb_cloud_chunk_request("/v1/recordings/original/chunks/20",body,100,&status,&wait);
 assert(reply&&status==200&&!request_offer&&!request_digest&&!strcmp(request_type,"application/json"));
 cJSON_Delete(reply);cJSON_Delete(body);cb_cloud_tls_discard_http();
 puts("PASS binary chunk framing and length; reused handles clear opt-in and digest before legacy requests");
}
static void test_proven_late_chunk_budget(void){
 const char *path="/v1/recordings/original/chunks/26";
 cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"data","YWJj");int status;
 busy=false;busy_at=0;spark_prepare_at=0;spark_prepare_until=0;urgent_at=0;foreground_waiters=0;
 cb_record_active=cb_record_provisional=false;scenario=17;
 cb_chunk_wait_t wait={0};
 uint64_t began=clock_ms;
 fixture_headers_at=fixture_status_at=began+15150;
 assert(!cb_cloud_chunk_request(path,body,100,&status,&wait));
 assert(clock_ms-began==12000&&status==CB_CLOUD_UPLOAD_REPLY_UNKNOWN&&wait.headers_expired&&!wait.headers_late);
 wait.extended=true;began=clock_ms;reads=0;
 fixture_headers_at=fixture_status_at=began+15150;
 cJSON *reply=cb_cloud_chunk_request(path,body,100,&status,&wait);
 assert(reply&&status==200&&clock_ms-began==15150&&wait.headers_late&&!wait.headers_expired);cJSON_Delete(reply);
 began=clock_ms;fixture_headers_at=fixture_status_at=0;
 assert(!cb_cloud_chunk_request(path,body,100,&status,&wait));
 assert(clock_ms-began==20000&&wait.headers_expired&&!wait.headers_late);
 began=clock_ms;urgent_at=began+13750;
 assert(!cb_cloud_chunk_request(path,body,100,&status,&wait));
 assert(status==CB_CLOUD_CHUNK_REPLY_DEFERRED&&clock_ms-began==13750&&!wait.headers_expired);
 urgent_at=0;foreground_waiters=0;
 began=clock_ms;busy_at=began+13300;
 assert(!cb_cloud_chunk_request(path,body,100,&status,&wait));
 assert(status==CB_CLOUD_CHUNK_REPLY_DEFERRED&&clock_ms-began<=13310&&!wait.headers_expired);
 busy_at=0;busy=false;fixture_headers_at=fixture_status_at=0;cJSON_Delete(body);
 puts("PASS 12s ordinary PUT, 15.15s proven late ACK, 20s ceiling and foreground/live handoff");
}

static void test_sparks_prepare_yields_silent_raw_headers(void){
 const char *paths[]={"/v1/recordings","/v1/recordings/original/chunks/0","/v1/recordings/original/finish"};
 const esp_http_client_method_t methods[]={HTTP_METHOD_POST,HTTP_METHOD_PUT,HTTP_METHOD_POST};
 cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"data","YWJj");
 busy=false;busy_at=0;cb_record_active=cb_record_provisional=false;scenario=17;
 fixture_headers_at=fixture_status_at=0;
 for(unsigned i=0;i<3;i++){
  uint64_t began=clock_ms;spark_prepare_at=began+500;spark_prepare_until=began+5500;
  unsigned reports=state_reports,silent=no_reply_count,failed=tls_failures;
  int status,closed=cleanups;strcpy(failure,"before_prepare");
  assert(!cb_cloud_request(methods[i],paths[i],body,8192,&status));
  assert(clock_ms-began==2000&&status==(i==1?CB_CLOUD_CHUNK_REPLY_DEFERRED:CB_CLOUD_UPLOAD_REPLY_UNKNOWN));
  assert(cleanups==closed+1&&!client&&!strcmp(last_phase,"spark_prepare"));
  assert(state_reports==reports&&no_reply_count==silent&&tls_failures==failed&&!strcmp(failure,"before_prepare"));
 }
 for(unsigned i=0;i<3;i++){
  uint64_t began=clock_ms;spark_prepare_at=began+100;spark_prepare_until=began+5100;
  fixture_headers_at=began+(i?3000:2000);
  fixture_status_at=i==1?began+1500:fixture_headers_at;
  reads=0;int status;
  const char *path=i==2?"/v1/device/status":paths[1];
  cJSON *reply=cb_cloud_request(i==2?HTTP_METHOD_POST:HTTP_METHOD_PUT,path,body,8192,&status);
  assert(reply&&status==200&&clock_ms==fixture_headers_at&&!strcmp(last_phase,"complete"));
  cJSON_Delete(reply);
 }
 /* Entering Sparks while connecting or reading a real response body still
    gives those existing paths their ordinary budgets. */
 uint64_t began=clock_ms;spark_prepare_at=began+100;spark_prepare_until=began+5100;
 scenario=8;connect_ready_at=began+2500;reads=0;
 int status;cJSON *reply=cb_cloud_request(HTTP_METHOD_PUT,paths[1],body,8192,&status);
 assert(reply&&status==200&&clock_ms-began==2500);cJSON_Delete(reply);
 began=clock_ms;spark_prepare_at=began+100;spark_prepare_until=began+5100;
 scenario=7;declared_bytes=11;next_fragment=began+250;fragment_period=250;body_used=body_fragments=0;
 reply=cb_cloud_request(HTTP_METHOD_PUT,paths[1],body,8192,&status);
 assert(reply&&status==200&&clock_ms-began==2750&&body_used==11);cJSON_Delete(reply);
 spark_prepare_at=spark_prepare_until=fixture_headers_at=fixture_status_at=0;scenario=3;reads=0;
 cJSON_Delete(body);
 puts("PASS explicit Sparks prepare only interrupts raw headers still silent at 2 s; exact reply remains unknown");
}
static void test_live_preempts_raw(void){
 const char *paths[]={"/v1/recordings","/v1/recordings/original/chunks/0","/v1/recordings/original/finish"};
 cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"data","YWJj");
 busy=false;busy_at=0;scenario=3;reads=0;
 cb_record_active=true;cb_record_provisional=true;
 int status;cJSON *result=cb_cloud_request(HTTP_METHOD_POST,paths[0],body,8192,&status);
 assert(result&&status==200&&!dial_preempt);cJSON_Delete(result);
 int opened=opens,closed=cleanups;
 cb_record_provisional=false;
 assert(!cb_cloud_request(HTTP_METHOD_POST,paths[0],body,8192,&status)&&status==CB_CLOUD_LANE_BUSY);
 assert(opens==opened&&cleanups==closed&&!dial_preempt);
 cb_record_active=false;
 for(unsigned stage=0;stage<5;stage++){
  busy=false;reads=header_fragments=body_used=body_fragments=write_attempts=0;
  scenario=stage==0?8:stage==1?16:stage==4?7:6;
  connect_ready_at=clock_ms+20000;header_goal=10000;declared_bytes=4096;
  fragment_period=100;next_fragment=clock_ms+100;busy_at=clock_ms+15;
  unsigned reports=state_reports,silent=no_reply_count,failed=tls_failures;
  closed=cleanups;strcpy(failure,"before_live");
  const unsigned path=stage==4?2:stage==2?0:1;
  result=cb_cloud_request(path==1?HTTP_METHOD_PUT:HTTP_METHOD_POST,paths[path],body,8192,&status);
  assert(!result&&busy&&clock_ms-busy_at<=100);
  assert(status==(stage<2?CB_CLOUD_LANE_BUSY:path==1?CB_CLOUD_CHUNK_REPLY_DEFERRED:CB_CLOUD_UPLOAD_REPLY_UNKNOWN));
  assert(cleanups==closed+1&&!client&&!dial_preempt&&!strcmp(last_phase,"live_priority"));
  assert(state_reports==reports&&no_reply_count==silent&&tls_failures==failed&&!strcmp(failure,"before_live"));
 }
 busy=false;busy_at=0;scenario=3;reads=0;cJSON_Delete(body);
 puts("PASS confirmed live capture preempts raw begin, chunk and finish; a full write stays unknown without a peer failure");
}
#endif
int main(void){
 assert(cb_cloud_transport_init());int status;
 scenario=1;cJSON *r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);assert(!r&&status<0&&busy&&opens>1&&cleanups==1&&transport_closes==1&&clock_ms<=760);
 assert(cb_cloud_tls_acquire(6000));cb_cloud_tls_release();
 uint64_t header_before=clock_ms;busy=false;scenario=2;r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0&wait=1",NULL,100,&status);assert(!r&&status<0&&busy&&clock_ms-header_before<=760&&cleanups==2&&transport_closes==2);
 busy=false;scenario=3;r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);assert(status==200&&cJSON_IsTrue(cJSON_GetObjectItem(r,"ok")));cJSON_Delete(r);
 assert(cb_cloud_tls_acquire(6000));assert(cleanups==2&&transport_closes==2&&cb_cloud_tls_reusable());cb_cloud_tls_release();assert(cleanups==3&&transport_closes==3);
 int begin_closes=transport_closes;
 persistent_response=false;
 r=cb_cloud_request(HTTP_METHOD_POST,"/v1/recordings",NULL,100,&status);
 assert(status==200&&cJSON_IsTrue(cJSON_GetObjectItem(r,"ok")));cJSON_Delete(r);
 assert(!client&&!http_complete&&transport_closes==begin_closes+1);
 persistent_response=true;
 reads=0;scenario=4;r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,5000,&status);assert(status==200&&r&&headers==2&&read_waits==2);cJSON_Delete(r);
 /* Warm HTTP reuse must survive the 5s event cadence, but stays bounded. */
 assert(cb_cloud_tls_acquire(6000));cb_cloud_tls_release();
 for(unsigned age_case=0;age_case<3;age_case++){
  busy=false;scenario=3;reads=0;
  r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);assert(status==200&&r);cJSON_Delete(r);
  clock_ms+=age_case==0?5001:age_case==1?29999:30000;
  assert(cb_cloud_tls_acquire(6000));assert(cb_cloud_tls_reusable()==(age_case<2));cb_cloud_tls_release();
 }
 busy=false;reads=0;r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);assert(status==200&&r);cJSON_Delete(r);
 strcpy(cfg.base_url,"https://changed.example");assert(cb_cloud_tls_acquire(6000));assert(!cb_cloud_tls_reusable());cb_cloud_tls_release();
 busy=false;reads=0;r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);assert(status==200&&r);cJSON_Delete(r);
 tls_reusable=false;assert(cb_cloud_tls_acquire(6000));assert(!cb_cloud_tls_reusable());cb_cloud_tls_release();tls_reusable=true;
 busy=false;scenario=5;reads=0;uint64_t before=clock_ms;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,100,&status);
 assert(!r&&status<0&&busy&&clock_ms-live_at<=760&&clock_ms-before<=760);
 assert(cb_cloud_tls_acquire(6000));assert(!cb_cloud_tls_reusable());cb_cloud_tls_release();
 /* Headers arriving every 90ms previously held one IDF API call for all
    fragments. Nonblocking reads return control between arrivals. */
 busy=false;scenario=6;reads=0;fragment_period=90;header_fragments=0;header_goal=40;
 before=clock_ms;next_fragment=before+90;busy_at=before+115;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,100,&status);
 assert(!r&&status<0&&busy&&header_fragments>1&&header_fragments<40&&clock_ms-live_at<=750);
 assert(cb_cloud_tls_acquire(6000));assert(!cb_cloud_tls_reusable());cb_cloud_tls_release();
 /* A normal fragmented header resumes the same parser until complete. */
 busy=false;busy_at=0;reads=0;header_fragments=0;header_goal=3;next_fragment=clock_ms+90;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,100,&status);
 assert(r&&status==200&&header_fragments==3);cJSON_Delete(r);
 /* Continuous trickle without REC remains bounded by the original deadline. */
 reads=0;header_fragments=0;header_goal=1000;before=clock_ms;next_fragment=before+90;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,100,&status);
 assert(!r&&status<0&&clock_ms-before==12000&&header_fragments>0);
 /* Body partial reads also return accumulated bytes at each gap, allowing
    REC to stop draining without waiting for the full 1024-byte request. */
 scenario=7;declared_bytes=5000;body_used=body_fragments=0;busy=false;
 before=clock_ms;next_fragment=before+90;busy_at=before+115;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,5000,&status);
 assert(!r&&status<0&&busy&&body_used>2&&body_used<5000&&clock_ms-live_at<=750);
 assert(cb_cloud_tls_acquire(6000));assert(!cb_cloud_tls_reusable());cb_cloud_tls_release();
 busy=false;busy_at=0;body_used=body_fragments=0;before=clock_ms;next_fragment=before+90;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,5000,&status);
 assert(!r&&status<0&&clock_ms-before==12000&&body_used>0&&body_used<5000);
 /* Both gapped and already-ready fragments preserve complete JSON/body. */
 declared_bytes=11;body_used=body_fragments=0;next_fragment=clock_ms+90;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,100,&status);
 assert(status==200&&r&&body_used==11&&body_fragments==11&&cJSON_IsTrue(cJSON_GetObjectItem(r,"ok")));cJSON_Delete(r);
 body_used=body_fragments=0;fragment_period=0;next_fragment=clock_ms;before=clock_ms;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,100,&status);
 assert(status==200&&r&&body_fragments==11&&clock_ms==before);cJSON_Delete(r);
 /* A small response finishing inside the REC drain budget retains reuse. */
 body_used=body_fragments=0;fragment_period=10;next_fragment=clock_ms+10;busy_at=clock_ms+15;busy=false;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,100,&status);
 assert(status==200&&r&&busy&&clock_ms-live_at<=150);cJSON_Delete(r);
 assert(cb_cloud_tls_acquire(6000));assert(cb_cloud_tls_reusable());cb_cloud_tls_release();
 /* A ~700ms metadata response arriving after REC retains the TLS socket. */
 busy=false;scenario=6;reads=0;header_fragments=0;header_goal=1;
 fragment_period=700;next_fragment=clock_ms+700;busy_at=clock_ms+50;
 r=cb_cloud_request(HTTP_METHOD_GET,"/events?after=0",NULL,32768,&status);
 assert(r&&status==200&&busy&&clock_ms-live_at<=750);cJSON_Delete(r);
 assert(cb_cloud_tls_acquire(6000));assert(cb_cloud_tls_reusable());cb_cloud_tls_release();
 /* A handshake already under way at REC can finish and retain its socket. */
 busy=false;scenario=8;reads=0;busy_at=clock_ms+15;connect_ready_at=clock_ms+450;before=clock_ms;
 r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,32768,&status);
 assert(r&&status==200&&busy&&clock_ms-before==450);cJSON_Delete(r);
 assert(cb_cloud_tls_acquire(6000));assert(cb_cloud_tls_reusable());cb_cloud_tls_release();
 /* The configured cap of a compressed frame is not its actual body size. */
 busy=false;scenario=6;reads=0;header_fragments=0;header_goal=1;
 fragment_period=500;next_fragment=clock_ms+500;busy_at=clock_ms+50;
 r=cb_cloud_request(HTTP_METHOD_GET,"/v1/page-frames/synthetic",NULL,196608,&status);
 assert(r&&status==200&&busy);cJSON_Delete(r);
 assert(cb_cloud_tls_acquire(6000));assert(cb_cloud_tls_reusable());cb_cloud_tls_release();
 /* Known large bodies still release the owner within 150ms of REC. */
 busy=false;scenario=7;declared_bytes=50000;body_used=body_fragments=0;
 fragment_period=10;next_fragment=clock_ms+10;busy_at=clock_ms+15;
 r=cb_cloud_request(HTTP_METHOD_GET,"/v1/page-frames/synthetic",NULL,196608,&status);
 assert(!r&&status<0&&clock_ms-live_at<=150);
 assert(cb_cloud_tls_acquire(6000));assert(!cb_cloud_tls_reusable());cb_cloud_tls_release();
 /* A release and local commit can finish while a legacy frame is fetching.
    Stop the old download even if the live-voice worker is already idle. */
 busy=false;busy_at=0;scenario=7;declared_bytes=50000;body_used=0;fragment_period=10;
 next_fragment=clock_ms+10;saved_at=clock_ms+35;
 r=cb_cloud_request(HTTP_METHOD_GET,"/v1/page-frames/synthetic",NULL,196608,&status);
 assert(!r&&status<0&&body_used==3&&clock_ms-saved_at<=10);
 scenario=3;reads=0;
 r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,32768,&status);
 assert(r&&status==200);cJSON_Delete(r);saved_at=0;
 puts("PASS new durable audio interrupts background cloud frame; authenticated status remains available");
 /* Production caller asks for its native envelope even on a tiny Spark. */
 const char *screen="/v1/recordings/test-id/screen-result?cardPreviewVersion=1&cardPage=-1";
 busy=false;busy_at=0;scenario=3;reads=0;
 r=cb_cloud_request(HTTP_METHOD_GET,screen,NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status);
 assert(r&&status==200&&cJSON_IsTrue(cJSON_GetObjectItem(r,"ok")));cJSON_Delete(r);
 int opened=opens;
 assert(!cb_cloud_request(HTTP_METHOD_GET,screen,NULL,CB_NATIVE_CARD_RESPONSE_MAX+1,&status)&&status<0);
 assert(!cb_cloud_request(HTTP_METHOD_POST,screen,NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status)&&status<0);
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/recordings/x?test=/screen-result",NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status)&&status<0);
 assert(!cb_cloud_request(HTTP_METHOD_GET,"/v1/recordings/x/screen-result-other",NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status)&&status<0&&opens==opened);
 scenario=7;declared_bytes=CB_NATIVE_CARD_RESPONSE_MAX+1;body_used=0;
 assert(!cb_cloud_request(HTTP_METHOD_GET,screen,NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status)&&status<0&&body_used==0);
 puts("PASS cloud Spark screen-result: production native-card bound reaches HTTP, tiny reply parsed, unrelated routes and oversized replies rejected");
 /* No Content-Length: cover growth, an exact bound with a late final
    chunk, and an excess byte. The same parser handles actual Cloudflare cards. */
 scenario=11;declared_bytes=3362;body_used=0;reads=0;
 r=cb_cloud_request(HTTP_METHOD_GET,screen,NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status);
 assert(r&&status==200&&cJSON_IsTrue(cJSON_GetObjectItem(r,"ok")));cJSON_Delete(r);
 body_used=0;reads=0;r=cb_cloud_request(HTTP_METHOD_GET,screen,NULL,3362,&status);
 assert(r&&status==200);cJSON_Delete(r);
 body_used=0;reads=0;assert(!cb_cloud_request(HTTP_METHOD_GET,screen,NULL,3361,&status)&&status<0);
 puts("PASS chunked Spark: bounded growing buffer, delayed final chunk and oversized payload rejection");
 hold_network_lane=true;
 assert(!cb_cloud_request(HTTP_METHOD_POST,"/v1/recordings",NULL,8192,&status)&&status==CB_CLOUD_LANE_BUSY);
 hold_network_lane=false;
 /* The server may have stored fully transmitted bytes even if the reply
    never arrived. Distinguish this from a write timeout or local lock wait. */
 busy=false;busy_at=0;scenario=6;reads=0;header_goal=10000;header_fragments=0;
 fragment_period=100;next_fragment=clock_ms+100;
 unsigned previous_silent=no_reply_count;suppress_http_status=true;
#ifdef CB_BOARD_V3_NON_TOUCH
 r=cb_cloud_request(HTTP_METHOD_POST,"/v1/device/status",NULL,4096,&status);
 assert(!r&&status<0&&no_reply_count==previous_silent+1);
 previous_silent=no_reply_count;
 r=cb_cloud_request(HTTP_METHOD_GET,screen,NULL,CB_NATIVE_CARD_RESPONSE_MAX,&status);
 assert(!r&&status<0&&no_reply_count==previous_silent+1);
 previous_silent=no_reply_count;
#endif
 cJSON *chunk_body=cJSON_CreateObject();cJSON_AddStringToObject(chunk_body,"data","YWJj");
 assert(!cb_cloud_request(HTTP_METHOD_PUT,"/v1/recordings/n/chunks/2",chunk_body,100,&status)&&status==CB_CLOUD_UPLOAD_REPLY_UNKNOWN);
 assert(no_reply_count==previous_silent+1);suppress_http_status=false;
 cJSON_Delete(chunk_body);
 /* HTTP write and realtime session read timeouts remain unchanged. */
 busy=false;busy_at=0;scenario=3;reads=0;cJSON *body=cJSON_CreateObject();
 r=cb_cloud_request(HTTP_METHOD_POST,"/recordings",body,100,&status);assert(r&&status==200);cJSON_Delete(r);
 realtime_request=true;reads=0;
 r=cb_cloud_request(HTTP_METHOD_POST,"/realtime/sessions",body,100,&status);assert(r&&status==200);cJSON_Delete(r);cJSON_Delete(body);realtime_request=false;
 scenario=9;reads=0;busy=false;busy_at=0;
 char data[(CB_CHUNK_BYTES+2u)/3u*4u+1u];memset(data,'x',sizeof(data)-1);data[sizeof(data)-1]=0;
 body=cJSON_CreateObject();cJSON_AddStringToObject(body,"data",data);
 char *expected=cJSON_PrintUnformatted(body);write_expected=expected;
 r=cb_cloud_request(HTTP_METHOD_PUT,"/v1/recordings/local/chunks/0",body,100,&status);
 assert(r&&status==200&&write_attempts>=6&&request_offset==strlen(expected));cJSON_Delete(r);
 scenario=10;before=clock_ms;reads=0;
#ifdef CB_BOARD_V3_NON_TOUCH
 unsigned failed_tls=tls_failures;previous_silent=no_reply_count;
 r=cb_cloud_request(HTTP_METHOD_PUT,"/v1/recordings/local/chunks/0",body,100,&status);
 assert(!r&&status==-1&&!client&&tls_failures==failed_tls+1&&no_reply_count==previous_silent+1);
 assert(clock_ms-before>=AUDIO_FIRST_WRITE_MS&&clock_ms-before<AUDIO_FIRST_WRITE_MS+AUDIO_WRITE_POLL_MS+10);
 assert(last_audio_write.reused_client&&last_audio_write.waits&&last_audio_write.sent==0&&
        last_audio_write.total==strlen(expected)&&!strcmp(last_audio_write.outcome,"poll_timeout"));
 /* Repeat on a cold client, accepting 13 bytes before a persistent TLS WANT.
    It is still an incomplete request, but retains the full progress budget. */
 scenario=15;write_attempts=0;before=clock_ms;
 r=cb_cloud_request(HTTP_METHOD_PUT,"/v1/recordings/local/chunks/0",body,100,&status);
 assert(!r&&status==-1&&!client&&tls_failures==failed_tls+2&&no_reply_count==previous_silent+2);
 assert(clock_ms-before==12000&&!last_audio_write.reused_client&&last_audio_write.sent==13&&
        !strcmp(last_audio_write.outcome,"tls_want_write"));
 scenario=3;reads=0;
 r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);
 assert(r&&status==200);cJSON_Delete(r);
 cJSON *diagnostics=cJSON_CreateObject();cb_cloud_transport_status(diagnostics);
 const cJSON *write=cJSON_GetObjectItemCaseSensitive(diagnostics,"cloudAudioWrite");
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(write,"outcome")),"tls_want_write")&&
        cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(write,"sentBytes"))==13);
 cJSON_Delete(diagnostics);
 /* The caller can replay the very same chunk with a fresh request body. */
 scenario=9;reads=0;write_attempts=0;request_offset=0;
 r=cb_cloud_request(HTTP_METHOD_PUT,"/v1/recordings/local/chunks/0",body,100,&status);
 assert(r&&status==200&&request_offset==strlen(expected)&&last_audio_write.sent==strlen(expected)&&
        !strcmp(last_audio_write.outcome,"complete"));
 cJSON_Delete(r);
 puts("PASS V3 audio PUT: 1 KiB TLS writes, same WANT arguments, bounded stalls, peer reset and exact chunk replay");
#else
 r=cb_cloud_request(HTTP_METHOD_PUT,"/v1/recordings/local/chunks/0",body,100,&status);
 assert(!r&&status==-1&&clock_ms-before>=12000&&clock_ms-before<12050);
#endif
 free(expected);cJSON_Delete(body);
 client=(void *)3;int before_cleanup=cleanups;hold_network_lane=true;assert(!cb_cloud_transport_quiesce(25)&&cleanups==before_cleanup&&!tls_resets);hold_network_lane=false;assert(cb_cloud_transport_quiesce(25)&&cleanups==before_cleanup+1&&tls_resets==1&&!client);assert(!cb_cloud_tls_reusable());
 puts("PASS radio lease: busy transport does not close another owner; idle HTTP/TLS cache is reclaimed under its mutex");
 radio_paused=true;int before_opens=opens;r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);assert(!r&&status==-1&&opens==before_opens&&!client);radio_paused=false;
 pause_on_lock=true;r=cb_cloud_request(HTTP_METHOD_GET,"/v1/device/status",NULL,100,&status);assert(!r&&status==-1&&radio_paused&&opens==before_opens&&!client);radio_paused=false;
 test_opportunistic();test_required_cache();test_handoff_priority();test_pending_audio_owner_yield();test_phone_radio_pause();
#ifdef CB_BOARD_V3_NON_TOUCH
 test_binary_raw_put();
 test_proven_late_chunk_budget();
 test_live_preempts_raw();
 test_sparks_prepare_yields_silent_raw_headers();
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
 test_bounded_status_priority();
 test_bound_history_lane();
 test_received_spark_lane();
#endif
 puts("PASS queued audio writes resume the same bytes after poll timeout, partial write and TLS backpressure; stalled upload bounded");
 puts("PASS HTTP adapter: nonblocking SDK-style fragmented reads, EAGAIN/REC/deadline recovery, bounded 750ms metadata/150ms large-response handoff, complete JSON, unchanged writes/realtime, 30s same-origin warm reuse");
}

void *xSemaphoreCreateMutex(void){return (void *)1;}

static bool held[2];
int xSemaphoreTake(SemaphoreHandle_t h,unsigned t){if(h==transport_lock)lane_wait=t;if(hold_network_lane&&h==transport_lock)return 0;unsigned i=(unsigned)(uintptr_t)h;
 if((scenario==13||scenario==14)&&h==transport_lock&&GetCurrentThreadId()!=status_owner_thread){
  uint64_t began=clock_ms;SetEvent(audio_at_lock);
  if(scenario==14&&!t)return 0;
  assert(WaitForSingleObject(status_released,5000)==WAIT_OBJECT_0);
  if(scenario==14&&status_released_at-began>t)return 0;
 }
 assert(i<2&&!held[i]);held[i]=true;
 if(pause_on_lock&&h==transport_lock){pause_on_lock=false;radio_paused=true;}
 if(press_rec_on_lock&&h==transport_lock){press_rec_on_lock=false;cb_rec_pressed=true;}
 return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){unsigned i=(unsigned)(uintptr_t)h;assert(i<2&&held[i]);held[i]=false;
 if((scenario==13||scenario==14)&&h==transport_lock&&GetCurrentThreadId()==status_owner_thread){status_released_at=clock_ms;SetEvent(status_released);}}
