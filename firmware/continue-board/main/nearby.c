/* Explicit, bounded ESP-NOW negotiation and authenticated WPA2/TCP reading transfer. */
#include "nearby.h"
#include "nearby_protocol.h"
#include "nearby_media.h"
#include "nearby_radio.h"
#include "app.h"
#include "books.h"
#include "power_idle.h"
#include "power_control.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_random.h"
#include "mbedtls/ecdh.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>

enum {DISCOVERY_BYTES=151,CONTROL_BYTES=236,NEARBY_PORT=18429,NEARBY_CHANNEL=6};
typedef struct {uint8_t mac[6],nonce[16],pub[65];char name[33];} peer_t;
typedef struct {uint8_t mac[6];uint16_t bytes;uint8_t data[CONTROL_BYTES];} received_t;
static SemaphoreHandle_t state_lock;static QueueHandle_t inbox;static cb_nearby_changed_t changed;
static cb_nearby_snapshot_t view;static peer_t peers[4];static atomic_bool cancellation;
static cb_media_t target_media;static char source_file[160];static unsigned source_chapter;static bool source_whole;
static uint64_t deadline;static uint8_t local_nonce[16],local_pub[65],manifest_hash[32],shared_key[32],auth_key[32];
static uint8_t title_hash[32],title_bitmap[CB_NEARBY_TITLE_BYTES];static uint16_t title_parts;
static char wifi_psk[65];static bool now_started;static uint8_t peer_mac[6];
static int listener=-1,connection=-1;static cb_nearby_book_t book;static bool derived;
static mbedtls_ecp_group group;static mbedtls_mpi private_key;static mbedtls_ecp_point public_key;
static void notify(void){if(changed)changed();}
static void phase(cb_nearby_phase_t value,const char *error){xSemaphoreTake(state_lock,portMAX_DELAY);view.phase=value;if(error)snprintf(view.error,sizeof(view.error),"%s",error);view.view_generation++;xSemaphoreGive(state_lock);notify();}
static bool stopped(void){
 bool stop=atomic_load(&cancellation)||cb_record_active||cb_reconfiguring||cb_power_shutting_down()||cb_now()>=deadline;
 if(!stop)cb_pm_activity(); /* Explicit bounded work must not be suspended by the idle radio policy. */
 return stop;
}
static int rng(void *ctx,unsigned char *p,size_t n){(void)ctx;esp_fill_random(p,n);return 0;}
static void received(const esp_now_recv_info_t *info,const uint8_t *data,int n){
 if(!inbox||!info||!info->src_addr||n<4||n>CONTROL_BYTES||stopped())return;
 received_t value={.bytes=(uint16_t)n};memcpy(value.mac,info->src_addr,6);memcpy(value.data,data,(size_t)n);xQueueSend(inbox,&value,0);
}
static bool peer_add(const uint8_t mac[6]){if(esp_now_is_peer_exist(mac))return true;esp_now_peer_info_t p={.channel=NEARBY_CHANNEL,.ifidx=WIFI_IF_STA};memcpy(p.peer_addr,mac,6);return esp_now_add_peer(&p)==ESP_OK;}
static bool radio_start(void){
 if(!cb_nearby_radio_begin()||esp_now_init()!=ESP_OK)return false;
 now_started=true;
 if(esp_now_register_recv_cb(received)!=ESP_OK)return false;
 const uint8_t broadcast[6]={255,255,255,255,255,255};return peer_add(broadcast);
}
static void close_socket(int *fd){if(*fd>=0){shutdown(*fd,SHUT_RDWR);close(*fd);*fd=-1;}}
static bool radio_finish(void){
 close_socket(&connection);close_socket(&listener);
 if(now_started){esp_now_unregister_recv_cb();esp_now_deinit();now_started=false;}
 memset(wifi_psk,0,sizeof(wifi_psk));memset(shared_key,0,sizeof(shared_key));memset(auth_key,0,sizeof(auth_key));
 return cb_nearby_radio_end(!cb_power_shutting_down());
}
static bool init_keys(void){size_t n=0;mbedtls_ecp_group_init(&group);mbedtls_mpi_init(&private_key);mbedtls_ecp_point_init(&public_key);esp_fill_random(local_nonce,sizeof(local_nonce));
 return mbedtls_ecp_group_load(&group,MBEDTLS_ECP_DP_SECP256R1)==0&&mbedtls_ecp_gen_keypair(&group,&private_key,&public_key,rng,NULL)==0&&mbedtls_ecp_point_write_binary(&group,&public_key,MBEDTLS_ECP_PF_UNCOMPRESSED,&n,local_pub,sizeof(local_pub))==0&&n==sizeof(local_pub);
}
static bool derive_peer(const peer_t *peer){
 mbedtls_ecp_point other;mbedtls_mpi shared;mbedtls_ecp_point_init(&other);mbedtls_mpi_init(&shared);
 bool ok=mbedtls_ecp_point_read_binary(&group,&other,peer->pub,65)==0&&mbedtls_ecp_check_pubkey(&group,&other)==0&&mbedtls_ecdh_compute_shared(&group,&shared,&other,&private_key,rng,NULL)==0&&mbedtls_mpi_write_binary(&shared,shared_key,32)==0;
 mbedtls_ecp_point_free(&other);mbedtls_mpi_free(&shared);return ok;
}
static void discovery_send(bool sending){uint8_t out[DISCOVERY_BYTES]={0},profile[32];cb_nearby_sha(CB_PROFILE,strlen(CB_PROFILE),profile);memcpy(out,"NBD1",4);out[4]=sending;memcpy(out+5,local_nonce,16);memcpy(out+21,local_pub,65);memcpy(out+86,profile,32);snprintf((char *)out+118,33,"Continue-%.8s",cb_hardware_id);const uint8_t broadcast[6]={255,255,255,255,255,255};esp_now_send(broadcast,out,sizeof(out));}
static void discover_peer(const received_t *packet,bool sending){
 const uint8_t *p=packet->data;uint8_t profile[32];if(packet->bytes!=DISCOVERY_BYTES||memcmp(p,"NBD1",4)||p[4]>1||p[4]==sending||!memchr(p+118,0,33)||p[21]!=4||cb_nearby_equal(local_nonce,p+5,16))return;
 cb_nearby_sha(CB_PROFILE,strlen(CB_PROFILE),profile);if(!cb_nearby_equal(profile,p+86,32))return;
 xSemaphoreTake(state_lock,portMAX_DELAY);if(view.selected!=UINT_MAX){xSemaphoreGive(state_lock);return;}unsigned i=0;while(i<view.candidates&&memcmp(peers[i].mac,packet->mac,6))i++;
 bool update=i<4&&(i==view.candidates||memcmp(peers[i].nonce,p+5,16));if(update){if(i==view.candidates)view.candidates++;memcpy(peers[i].mac,packet->mac,6);memcpy(peers[i].nonce,p+5,16);memcpy(peers[i].pub,p+21,65);memcpy(peers[i].name,p+118,33);memcpy(view.names[i],peers[i].name,33);view.view_generation++;}xSemaphoreGive(state_lock);if(update)notify();
}
static bool derive_session(const peer_t *peer,bool sending){
 char code[7];if(!cb_nearby_derive(shared_key,sending?local_nonce:peer->nonce,sending?peer->nonce:local_nonce,manifest_hash,title_hash,auth_key,code,wifi_psk))return false;
 xSemaphoreTake(state_lock,portMAX_DELAY);strcpy(view.code,code);cb_nearby_hex(manifest_hash,32,view.manifest_id);view.phase=CB_NEARBY_CONFIRMING;view.view_generation++;xSemaphoreGive(state_lock);derived=true;notify();return true;
}
static void control_send(const peer_t *peer,bool sending){
 uint8_t out[CONTROL_BYTES]={0};memcpy(out,"NBH2",4);out[4]=sending;memcpy(out+5,local_nonce,16);memcpy(out+21,peer->nonce,16);memcpy(out+37,manifest_hash,32);
 xSemaphoreTake(state_lock,portMAX_DELAY);out[69]=view.local_confirmed;
 for(unsigned i=0;i<4;i++)out[70+i]=(uint8_t)(view.total_bytes>>(24-8*i));
 memcpy(out+74,view.title,97);out[171]=view.whole;xSemaphoreGive(state_lock);
 memcpy(out+172,title_hash,32);
 if(cb_nearby_hmac(shared_key,out,204,out+204))esp_now_send(peer->mac,out,sizeof(out));
}
static bool negotiate(bool sending){
 uint64_t next=0,next_title=0;unsigned title_index=0;bool selected=false,peer_key_ready=false;peer_t peer={0};
 while(!stopped()){
  if(cb_now()>=next){discovery_send(sending);if(selected&&(sending||derived))control_send(&peer,sending);next=cb_now()+250;}
  if(sending&&selected&&derived&&cb_now()>=next_title){uint8_t metadata[CB_NEARBY_TITLE_PACKET_MAX];size_t bytes=0;
   if(cb_nearby_title_encode(metadata,&bytes,true,local_nonce,peer.nonce,title_hash,title_bitmap,title_index,auth_key))esp_now_send(peer.mac,metadata,bytes);
   title_index=(title_index+1)%CB_NEARBY_TITLE_PARTS;next_title=cb_now()+50;
  }
  xSemaphoreTake(state_lock,portMAX_DELAY);unsigned index=view.selected;if(!selected&&index<view.candidates){peer=peers[index];selected=true;}xSemaphoreGive(state_lock);
  if(selected&&!peer_key_ready){
   if(!derive_peer(&peer)||!peer_add(peer.mac))return false;
   peer_key_ready=true;memcpy(peer_mac,peer.mac,6);if(sending&&!derive_session(&peer,true))return false;
  }
  received_t packet;if(xQueueReceive(inbox,&packet,pdMS_TO_TICKS(50))!=pdTRUE)continue;
  if(!memcmp(packet.data,"NBD1",4)){discover_peer(&packet,sending);continue;}
  if(!sending&&selected&&derived&&!memcmp(packet.mac,peer.mac,6)&&!memcmp(packet.data,"NBT2",4)){
   xSemaphoreTake(state_lock,portMAX_DELAY);bool ready=view.title_ready;
   bool accepted=!ready&&cb_nearby_title_accept(title_bitmap,&title_parts,packet.data,packet.bytes,true,peer.nonce,local_nonce,title_hash,auth_key);
   bool complete=accepted&&cb_nearby_title_complete(title_bitmap,title_parts,title_hash);
   if(complete){view.title_ready=true;view.view_generation++;}xSemaphoreGive(state_lock);if(complete)notify();continue;
  }
  if(!selected||packet.bytes!=CONTROL_BYTES||memcmp(packet.mac,peer.mac,6)||memcmp(packet.data,"NBH2",4)||packet.data[4]>1||packet.data[4]==sending||memcmp(packet.data+5,peer.nonce,16)||memcmp(packet.data+21,local_nonce,16)||packet.data[69]>1||packet.data[171]>1||!memchr(packet.data+74,0,97))continue;
  uint8_t mac[32];if(!cb_nearby_hmac(shared_key,packet.data,204,mac)||!cb_nearby_equal(mac,packet.data+204,32))continue;
  if(!sending&&!derived){
   uint32_t total=((uint32_t)packet.data[70]<<24)|((uint32_t)packet.data[71]<<16)|((uint32_t)packet.data[72]<<8)|packet.data[73];
   if(!total||total>CB_NEARBY_PAGE_MAX*1024u)continue;
   memcpy(manifest_hash,packet.data+37,32);memcpy(title_hash,packet.data+172,32);xSemaphoreTake(state_lock,portMAX_DELAY);
   view.total_bytes=total;view.whole=packet.data[171]!=0;memcpy(view.title,packet.data+74,97);xSemaphoreGive(state_lock);
   if(!derive_session(&peer,false))return false;
  }
  if(memcmp(manifest_hash,packet.data+37,32)||memcmp(title_hash,packet.data+172,32))continue;
  xSemaphoreTake(state_lock,portMAX_DELAY);bool update=!view.peer_confirmed&&packet.data[69];view.peer_confirmed=view.peer_confirmed||packet.data[69]!=0;bool complete=view.title_ready&&view.peer_confirmed&&view.local_confirmed;if(update)view.view_generation++;xSemaphoreGive(state_lock);if(update)notify();
  if(complete){for(unsigned i=0;i<6&&!stopped();i++){control_send(&peer,sending);vTaskDelay(pdMS_TO_TICKS(80));}return !stopped();}
 }
 return false;
}
static bool wait_io(int fd,bool write){while(!stopped()){fd_set fds;FD_ZERO(&fds);FD_SET(fd,&fds);struct timeval timeout={.tv_sec=0,.tv_usec=100000};int n=select(fd+1,write?NULL:&fds,write?&fds:NULL,NULL,&timeout);if(n>0)return true;if(n<0&&errno!=EINTR)return false;}return false;}
static bool io(int fd,void *data,size_t n,bool writing){uint8_t *p=data;while(n&&!stopped()){if(!wait_io(fd,writing))return false;int got=writing?send(fd,p,n,0):recv(fd,p,n,0);if(got<=0){if(got<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))continue;return false;}p+=got;n-=(size_t)got;}return !n;}
static bool send_packet(int fd,cb_nearby_packet_t *p,const void *body){uint8_t h[CB_NEARBY_HEADER];return cb_nearby_sha(body,p->bytes,p->digest)&&cb_nearby_header_encode(h,p,auth_key)&&io(fd,h,sizeof(h),true)&&(!p->bytes||io(fd,(void *)body,p->bytes,true));}
static bool receive_packet(int fd,cb_nearby_packet_t *p,uint8_t *body){uint8_t h[CB_NEARBY_HEADER],digest[32];return io(fd,h,sizeof(h),false)&&cb_nearby_header_decode(p,h,auth_key)&&(!p->bytes||io(fd,body,p->bytes,false))&&cb_nearby_sha(body,p->bytes,digest)&&cb_nearby_equal(digest,p->digest,32);}
static bool bulk_radio(bool sending){
 if(now_started){esp_now_unregister_recv_cb();esp_now_deinit();now_started=false;}
 char suffix[13],ssid[33];cb_nearby_hex(sending?local_nonce:peers[view.selected].nonce,6,suffix);snprintf(ssid,sizeof(ssid),"Continue-Share-%s",suffix);
 return cb_nearby_radio_bulk(sending,ssid,wifi_psk);
}
static void transfer_progress(uint32_t received_bytes,uint32_t total){xSemaphoreTake(state_lock,portMAX_DELAY);view.received_bytes=received_bytes;view.total_bytes=total;xSemaphoreGive(state_lock);notify();}
static bool serve(void){
 listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(listener<0)return false;int yes=1;setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));fcntl(listener,F_SETFL,O_NONBLOCK);
 struct sockaddr_in local={.sin_family=AF_INET,.sin_port=htons(NEARBY_PORT),.sin_addr.s_addr=INADDR_ANY};if(bind(listener,(struct sockaddr *)&local,sizeof(local))||listen(listener,1))return false;
 uint8_t *data=malloc(CB_NEARBY_CHUNK),*sent=calloc(book.pages,1);if(!data||!sent){free(data);free(sent);return false;}bool ok=false;uint32_t delivered=0;
 while(!stopped()&&!ok){if(!wait_io(listener,false))break;connection=accept(listener,NULL,NULL);if(connection<0)continue;fcntl(connection,F_SETFL,O_NONBLOCK);uint32_t last_sequence=0;
  while(!stopped()){
   cb_nearby_packet_t req={0};if(!receive_packet(connection,&req,data)||req.bytes||req.sequence!=last_sequence+1)break;last_sequence=req.sequence;
   if(req.op==3&&req.total==book.total&&req.item==book.pages&&req.offset==book.bytes){cb_nearby_packet_t ack={.op=4,.sequence=req.sequence};ok=send_packet(connection,&ack,NULL);if(ok)transfer_progress(book.total,book.total);break;}
   cb_nearby_packet_t response={.op=req.op,.sequence=req.sequence,.item=req.item,.offset=req.offset};
   if(req.op==1&&req.item==UINT32_MAX){response.total=(uint32_t)book.bytes;if(req.offset>=book.bytes||req.offset%CB_NEARBY_CHUNK)break;response.bytes=(uint16_t)((book.bytes-req.offset)>CB_NEARBY_CHUNK?CB_NEARBY_CHUNK:book.bytes-req.offset);memcpy(data,book.json+req.offset,response.bytes);}
   else if(req.op==2){char hash[65];uint32_t bytes;if(!cb_nearby_page_spec(&book,req.item,hash,&bytes)||req.offset>=bytes||req.offset%CB_NEARBY_CHUNK)break;response.total=bytes;response.bytes=(uint16_t)((bytes-req.offset)>CB_NEARBY_CHUNK?CB_NEARBY_CHUNK:bytes-req.offset);if(!cb_nearby_page_read(&book,req.item,req.offset,data,response.bytes))break;}
   else break;
   if(!send_packet(connection,&response,data))break;
   if(req.op==2){uint8_t bit=(uint8_t)(1u<<(req.offset/CB_NEARBY_CHUNK));if(!(sent[req.item]&bit)){sent[req.item]|=bit;delivered+=response.bytes;}}
   transfer_progress(delivered,book.total);
  }close_socket(&connection);
 }free(data);free(sent);return ok;
}
static bool connect_peer(void){
 struct sockaddr_in address={.sin_family=AF_INET,.sin_port=htons(NEARBY_PORT)};inet_pton(AF_INET,"192.168.4.1",&address.sin_addr);
 while(!stopped()){
  esp_netif_t *sta=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");esp_netif_ip_info_t info={0};if(!sta||esp_netif_get_ip_info(sta,&info)!=ESP_OK||(ntohl(info.ip.addr)&0xffffff00u)!=0xc0a80400u){vTaskDelay(pdMS_TO_TICKS(100));continue;}
  connection=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(connection<0)return false;fcntl(connection,F_SETFL,O_NONBLOCK);int r=connect(connection,(struct sockaddr *)&address,sizeof(address));
  if(r==0)return true;
  if(errno==EINPROGRESS&&wait_io(connection,true)){int error=0;socklen_t bytes=sizeof(error);if(!getsockopt(connection,SOL_SOCKET,SO_ERROR,&error,&bytes)&&!error)return true;}
  close_socket(&connection);vTaskDelay(pdMS_TO_TICKS(100));
 }return false;
}
static bool pull(uint8_t op,uint32_t index,uint32_t offset,uint32_t *sequence,uint8_t *data,cb_nearby_packet_t *response){
 cb_nearby_packet_t request={.op=op,.item=index,.offset=offset,.sequence=++*sequence};
 return send_packet(connection,&request,NULL)&&receive_packet(connection,response,data)&&response->op==op&&response->sequence==request.sequence&&response->item==index&&response->offset==offset;
}
static bool receive_book(const char **error){
 *error="transfer_failed";uint8_t *data=malloc(CB_NEARBY_CHUNK);char *manifest=NULL;uint32_t sequence=0,total=0,offset=0;bool ok=data&&connect_peer();
 while(ok&&!stopped()){
  cb_nearby_packet_t reply={0};ok=pull(1,UINT32_MAX,offset,&sequence,data,&reply)&&reply.total>offset&&reply.total<=CB_NEARBY_MANIFEST_MAX&&reply.bytes>0&&reply.bytes<=reply.total-offset;
  if(!ok)break;
  if(!manifest){total=reply.total;manifest=malloc((size_t)total+1);ok=manifest!=NULL;}if(!ok||reply.total!=total||reply.bytes!=((total-offset>CB_NEARBY_CHUNK)?CB_NEARBY_CHUNK:total-offset)){ok=false;break;}
  memcpy(manifest+offset,data,reply.bytes);offset+=reply.bytes;if(offset==total)break;
 }
 if(ok&&manifest&&offset==total){manifest[total]=0;ok=cb_nearby_import(&book,target_media,manifest,total,manifest_hash,error);}else ok=false;free(manifest);
 if(ok){uint8_t checked_title[32];ok=cb_nearby_book_title_bitmap(&book,NULL,checked_title)&&cb_nearby_equal(checked_title,title_hash,32);char title[97];cb_nearby_book_title(&book,title);xSemaphoreTake(state_lock,portMAX_DELAY);ok=ok&&book.total==view.total_bytes&&!strcmp(title,view.title);xSemaphoreGive(state_lock);if(!ok)*error="offer_mismatch";}
 uint32_t received_bytes=0;
 for(unsigned i=0;ok&&i<book.pages&&!stopped();i++){
  char hash[65];uint32_t bytes;ok=cb_nearby_page_spec(&book,i,hash,&bytes)&&cb_nearby_page_resume(&book,i,&offset,error);if(!ok)break;received_bytes+=offset;transfer_progress(received_bytes,book.total);
  while(ok&&offset<bytes&&!stopped()){
   cb_nearby_packet_t reply={0};ok=pull(2,i,offset,&sequence,data,&reply)&&reply.total==bytes&&reply.bytes>0&&cb_nearby_page_append(&book,i,offset,data,reply.bytes,reply.digest,error);
   if(ok){offset+=reply.bytes;received_bytes+=reply.bytes;transfer_progress(received_bytes,book.total);}
  }
 }
 ok=ok&&!stopped()&&cb_nearby_book_commit(&book,error);
 if(ok){
  /* Local completion is durable even if the final sender acknowledgment is lost. */
  if(xSemaphoreTake(cb_fs_lock,pdMS_TO_TICKS(100))==pdTRUE){cb_books_init_locked();xSemaphoreGive(cb_fs_lock);}
  cb_nearby_packet_t request={.op=3,.sequence=++sequence,.total=book.total,.item=book.pages,.offset=(uint32_t)book.bytes},reply={0};
  (void)(send_packet(connection,&request,NULL)&&receive_packet(connection,&reply,data)&&reply.op==4&&reply.sequence==sequence&&reply.bytes==0);
 }
 free(data);return ok;
}
static void worker(void *unused){
 (void)unused;const char *error="initialization_failed";bool sending;cb_pm_work_begin();xSemaphoreTake(state_lock,portMAX_DELAY);sending=view.sending;xSemaphoreGive(state_lock);
 bool keys=false,ok=true;if(sending){ok=cb_nearby_export(&book,target_media,source_file,source_chapter,source_whole,&error);if(ok)ok=cb_nearby_book_title_bitmap(&book,title_bitmap,title_hash);if(ok){memcpy(manifest_hash,book.digest,32);xSemaphoreTake(state_lock,portMAX_DELAY);view.total_bytes=book.total;cb_nearby_book_title(&book,view.title);view.whole=source_whole;view.title_ready=true;xSemaphoreGive(state_lock);}}
 if(ok){keys=init_keys();ok=keys&&radio_start();}
 if(ok){phase(CB_NEARBY_DISCOVERING,NULL);ok=negotiate(sending);error="confirmation_timeout";}
 if(ok){phase(CB_NEARBY_CONNECTING,NULL);ok=bulk_radio(sending);error="peer_connection_failed";}
 if(ok){phase(CB_NEARBY_TRANSFERRING,NULL);error="transfer_failed";ok=sending?serve():receive_book(&error);}
 bool cancelled=atomic_load(&cancellation)||cb_record_active||cb_reconfiguring||cb_power_shutting_down();bool timeout=cb_now()>=deadline;
 if(!radio_finish()){ok=false;error="network_restore_failed";}mbedtls_ecp_point_free(&public_key);mbedtls_mpi_free(&private_key);mbedtls_ecp_group_free(&group);cb_nearby_book_free(&book);
 xSemaphoreTake(state_lock,portMAX_DELAY);view.active=false;view.phase=ok?CB_NEARBY_COMPLETE:cancelled?CB_NEARBY_CANCELLED:CB_NEARBY_FAILED;
 snprintf(view.error,sizeof(view.error),"%s",ok?"":cancelled?"paused_for_recording_or_cancel":timeout?"session_timeout":error);view.view_generation++;xSemaphoreGive(state_lock);
 notify();cb_pm_work_end();vTaskDelete(NULL);
}
bool cb_nearby_init(cb_nearby_changed_t callback,bool physical_ui_ready){
 if(!state_lock)state_lock=xSemaphoreCreateMutex();
 if(!inbox)inbox=xQueueCreate(12,sizeof(received_t));
 changed=callback;
 if(!state_lock||!inbox)return false;
 xSemaphoreTake(state_lock,portMAX_DELAY);view.available=physical_ui_ready&&callback;view.selected=UINT_MAX;xSemaphoreGive(state_lock);return view.available;
}
bool cb_nearby_available(void){cb_nearby_snapshot_t s;cb_nearby_snapshot(&s);return s.available;}
bool cb_nearby_active(void){cb_nearby_snapshot_t s;cb_nearby_snapshot(&s);return s.active;}
static bool begin(cb_media_t media,bool sending,const char *file,unsigned chapter,bool whole){
 if(!cb_nearby_available()||cb_record_active||cb_audio_unsaved||cb_reconfiguring||cb_power_shutting_down()||media>CB_MEDIA_TF)return false;
 xSemaphoreTake(state_lock,portMAX_DELAY);if(view.active){xSemaphoreGive(state_lock);return false;}uint32_t generation=view.view_generation+1;memset(&view,0,sizeof(view));view.available=true;view.active=true;view.sending=sending;view.phase=CB_NEARBY_PREPARING;view.selected=UINT_MAX;view.view_generation=generation;xSemaphoreGive(state_lock);
 cb_pm_activity();atomic_store(&cancellation,false);target_media=media;source_chapter=chapter;source_whole=whole;snprintf(source_file,sizeof(source_file),"%s",file?file:"");memset(peers,0,sizeof(peers));memset(shared_key,0,sizeof(shared_key));memset(manifest_hash,0,sizeof(manifest_hash));memset(title_hash,0,sizeof(title_hash));memset(title_bitmap,0,sizeof(title_bitmap));title_parts=0;derived=false;now_started=false;deadline=cb_now()+CB_NEARBY_WINDOW_MS;xQueueReset(inbox);notify();
 if(xTaskCreate(worker,"cb_nearby",12288,NULL,2,NULL)!=pdPASS){xSemaphoreTake(state_lock,portMAX_DELAY);view.active=false;xSemaphoreGive(state_lock);phase(CB_NEARBY_FAILED,"worker_allocation_failed");return false;}return true;
}
bool cb_nearby_begin_send(cb_media_t media,const char *file,unsigned chapter,bool whole){if(!file||strlen(file)>=sizeof(source_file))return false;return begin(media,true,file,chapter,whole);}
bool cb_nearby_begin_receive(cb_media_t media){return begin(media,false,NULL,0,false);}
bool cb_nearby_select(unsigned candidate,uint32_t shown){if(!state_lock)return false;xSemaphoreTake(state_lock,portMAX_DELAY);bool ok=view.phase==CB_NEARBY_DISCOVERING&&view.selected==UINT_MAX&&candidate<view.candidates&&view.view_generation==shown;if(ok){view.selected=candidate;view.view_generation++;}xSemaphoreGive(state_lock);if(ok)notify();return ok;}
bool cb_nearby_confirm(uint32_t shown){if(!state_lock)return false;xSemaphoreTake(state_lock,portMAX_DELAY);bool ok=view.phase==CB_NEARBY_CONFIRMING&&view.title_ready&&view.code[0]&&view.view_generation==shown;if(ok){view.local_confirmed=true;view.view_generation++;}xSemaphoreGive(state_lock);if(ok)notify();return ok;}
void cb_nearby_cancel_request(void){atomic_store(&cancellation,true);}
void cb_nearby_snapshot(cb_nearby_snapshot_t *out){memset(out,0,sizeof(*out));if(state_lock){xSemaphoreTake(state_lock,portMAX_DELAY);*out=view;xSemaphoreGive(state_lock);}}
bool cb_nearby_copy_title(uint32_t generation,uint8_t out[1856]){if(!state_lock||!out)return false;xSemaphoreTake(state_lock,portMAX_DELAY);bool ok=view.title_ready&&view.view_generation==generation;if(ok)memcpy(out,title_bitmap,1856);xSemaphoreGive(state_lock);return ok;}
void cb_nearby_status(cJSON *out){cb_nearby_snapshot_t s;cb_nearby_snapshot(&s);cJSON *j=cJSON_AddObjectToObject(out,"nearbyReading");const char *states[]={"idle","preparing","discovering","confirming","connecting","transferring","complete","cancelled","failed"};cJSON_AddBoolToObject(j,"available",s.available);cJSON_AddBoolToObject(j,"active",s.active);cJSON_AddBoolToObject(j,"titleReady",s.title_ready);cJSON_AddStringToObject(j,"state",states[s.phase]);cJSON_AddStringToObject(j,"error",s.error);cJSON_AddNumberToObject(j,"receivedBytes",s.received_bytes);cJSON_AddNumberToObject(j,"totalBytes",s.total_bytes);}
