#include "app.h"
#include "media.h"
#include "mbedtls/sha256.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../main/card_audio.c"
static bool fail_index,fail_hint;static unsigned index_allocations;
void *heap_caps_calloc(size_t n,size_t size,unsigned caps){assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));index_allocations++;return fail_index?NULL:calloc(n,size);}

typedef struct {cb_media_t media;char name[192];uint8_t *data;size_t bytes;} file_t;
static file_t files[400];static unsigned stored_hint;static bool inserted=true,internal;static unsigned flash_hint;static int cut=-1;static uint64_t room=100000000;
static file_t *media_file(cb_media_t media,const char *name){for(unsigned i=0;i<400;i++)if(files[i].media==media&&!strcmp(name,files[i].name))return &files[i];return NULL;}
static file_t *file(const char *name){return media_file(CB_MEDIA_TF,name);}
bool cb_media_ready(cb_media_t m){return m==CB_MEDIA_TF?inserted:internal;}
static bool change(void){if(cut<0)return true;if(cut==0)return false;cut--;return true;}
bool cb_spi_card_ready(void){return inserted;}
uint64_t cb_media_free_locked(cb_media_t medium){if(medium==CB_MEDIA_TF)return inserted?room:0;
 uint64_t used=0;for(unsigned i=0;i<400;i++)if(files[i].media==medium)used+=files[i].bytes;
 return internal&&used<room?room-used:0;}
int64_t cb_media_size_locked(cb_media_t m,const char *p){(void)m;file_t *f=media_file(m,p);return cb_media_ready(m)&&f?(int64_t)f->bytes:-1;}
bool cb_media_read_locked(cb_media_t m,const char *p,size_t offset,void *out,size_t n){(void)m;file_t *f=media_file(m,p);if(!cb_media_ready(m)||!f||offset+n>f->bytes)return false;memcpy(out,f->data+offset,n);return true;}
bool cb_media_write_locked(cb_media_t m,const char *p,size_t offset,const void *data,size_t n,bool truncate){(void)m;assert(offset==0&&truncate);if(!cb_media_ready(m)||!change())return false;file_t *f=media_file(m,p);if(!f)for(unsigned i=0;i<400;i++)if(!files[i].name[0]){f=&files[i];f->media=m;strcpy(f->name,p);break;}assert(f);free(f->data);f->data=malloc(n);memcpy(f->data,data,n);f->bytes=n;return true;}
bool cb_media_rename_locked(cb_media_t m,const char *a,const char *b){(void)m;if(!cb_media_ready(m)||!change())return false;file_t *f=media_file(m,a);if(!f||media_file(m,b))return false;strcpy(f->name,b);return true;}
bool cb_media_remove_locked(cb_media_t m,const char *p){(void)m;if(!cb_media_ready(m)||!change())return false;file_t *f=media_file(m,p);if(f){free(f->data);memset(f,0,sizeof(*f));}return true;}
bool cb_media_atomic_locked(cb_media_t m,const char *p,const void *data,size_t n){char tmp[192];snprintf(tmp,sizeof(tmp),"%s.tmp",p);return cb_media_write_locked(m,tmp,0,data,n,true)&&cb_media_rename_locked(m,tmp,p);}
bool cb_media_list_locked(cb_media_t m,const char *path,cb_media_visit_t visit,void *context){(void)m;assert(!strcmp(path,"recordings"));if(!cb_media_ready(m))return false;char names[400][192];unsigned n=0;for(unsigned i=0;i<400;i++)if(files[i].name[0]&&files[i].media==m)strcpy(names[n++],files[i].name+11);for(unsigned i=0;i<n;i++)if(!visit(names[i],context))break;return true;}
int nvs_open(const char *n,int mode,nvs_handle_t *h){(void)mode;assert(!strcmp(n,"cb_card")||!strcmp(n,"cb_flash_audio"));*h=!strcmp(n,"cb_card")?1:2;return 0;}
int nvs_set_u32(nvs_handle_t h,const char *k,uint32_t v){(void)h;(void)k;if(fail_hint)return -1;if(h==1)stored_hint=v;else flash_hint=v;return 0;}
int nvs_get_u32(nvs_handle_t h,const char *k,uint32_t *v){(void)h;(void)k;*v=h==1?stored_hint:flash_hint;return 0;}
int nvs_commit(nvs_handle_t h){(void)h;return 0;}
void nvs_close(nvs_handle_t h){(void)h;}
static void reset(void){for(unsigned i=0;i<400;i++){free(files[i].data);memset(&files[i],0,sizeof(files[i]));}stored_hint=flash_hint=0;internal=false;inserted=true;cut=-1;room=100000000;cb_pending=0;cb_card_audio_mount_locked();}
static void expect_pool(const char *state,int free,unsigned count){
 cJSON *pools=cJSON_CreateObject();cb_card_audio_status_locked(pools);
 cJSON *out=cJSON_GetObjectItemCaseSensitive(pools,"tf");
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(out,"state")),state));
 assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(out,"freeSlots"))==free);
 assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(out,"pending"))==count);
 cJSON_Delete(pools);
}
static void short_internal(const cb_record_t *original,const cb_record_extra_t *extra,const uint8_t *pcm){
 reset();inserted=false;internal=true;room=1600000;cb_card_audio_mount_locked();
 cb_pending=3; /* Occupied raw slots remain untouched by this file-pool test. */
 const char existing[]="existing book";
 assert(cb_media_write_locked(CB_MEDIA_INTERNAL,"books/confirmed",0,existing,sizeof(existing),true));
 size_t max=0,other=0;
 assert(cb_card_reserve_locked()<0);
 assert(cb_card_reserve_short_internal_locked(CB_RATE*2u,&max)==CB_FLASH_FILE_BASE&&max==CB_PCM_BYTES/2u);
 assert(cb_card_reserve_short_internal_locked(CB_RATE*2u,&other)<0);
 cb_record_t oversize=*original;oversize.bytes=(uint32_t)max+32u;
 assert(!cb_card_commit_locked(CB_FLASH_FILE_BASE,&oversize,extra,pcm)&&cb_pending==3);
 assert(cb_card_commit_locked(CB_FLASH_FILE_BASE,original,extra,pcm)&&cb_pending==4);
 assert(cb_card_reserve_short_internal_locked(CB_RATE*2u,&other)==CB_FLASH_FILE_BASE+1&&other==max);
 cb_card_cancel_locked(CB_FLASH_FILE_BASE+1);
 room=0;
 assert(cb_card_reserve_short_internal_locked(CB_RATE*2u,&other)<0);
 room=1600000;
 cb_record_t got;
 unsigned char byte=0;
 assert(cb_card_peek_slot_locked(CB_FLASH_FILE_BASE,&got)&&!strcmp(got.id,original->id));
 assert(cb_card_read_locked(CB_FLASH_FILE_BASE,0,&byte,1)&&byte==pcm[0]);
 assert(!memcmp(media_file(CB_MEDIA_INTERNAL,"books/confirmed")->data,existing,sizeof(existing)));
 reset();
}
static void remount(const cb_record_t *r,const cb_record_extra_t *extra,const uint8_t *pcm){
 reset();room=1000000000;inserted=false;cb_pending=3;cb_card_audio_tf_rebuild_locked();
 expect_pool("media_unavailable",0,0);
 inserted=true;assert(cb_card_audio_tf_needs_rebuild_locked());
 cb_card_audio_tf_rebuild_locked();assert(cb_pending==3);expect_pool("ready",128,0);
 int slot=cb_card_reserve_locked();
 cut=3;assert(!cb_card_commit_locked(slot,r,extra,pcm));cut=-1;
 assert(cb_pending==4&&file("recordings/record.pending")&&file("recordings/record.pcm.tmp"));
 expect_pool("commit_failed",0,1);
 cb_card_audio_tf_rebuild_locked();assert(cb_pending==4);
 expect_pool("ready",127,1);
 assert(!file("recordings/record.pcm")&&!file("recordings/record.meta"));
 uint8_t readback[2048];cb_record_t got;
 assert(cb_card_peek_locked(&slot,&got)&&cb_card_read_locked(slot,0,readback,sizeof(readback))&&!memcmp(readback,pcm,sizeof(readback)));

 /* A mismatching established PCM is never overwritten, even during startup. */
 uint8_t corrupt[1]={0};
 assert(cb_media_write_locked(CB_MEDIA_TF,"recordings/record.pcm",0,corrupt,sizeof(corrupt),true));
 cb_pending=3;cb_card_audio_mount_locked();assert(cb_pending==4&&!cb_card_peek_locked(&slot,&got));
 assert(file("recordings/record.pcm")->bytes==1&&file("recordings/record.pcm.tmp"));
 expect_pool("records_need_recovery",127,1);

 reset();room=1000000000;slot=cb_card_reserve_locked();assert(cb_card_commit_locked(slot,r,extra,pcm));
 fail_hint=true;assert(cb_card_ack_locked(slot,r)&&cb_pending==0&&tf.remembered==1);fail_hint=false;
 expect_pool("pending_count_failed",0,0);cb_card_audio_tf_rebuild_locked();
 assert(cb_pending==0&&tf.remembered==0);expect_pool("ready",128,0);
 puts("PASS TF remount: opens admission, preserves verified/corrupt originals, credits pending once after NVS retry");
}
static void reading_storage(void){
 uint8_t pcm[2048];memset(pcm,0x33,sizeof(pcm));uint8_t hash[32];cb_record_t r={.id="reading_record",.bytes=sizeof(pcm),.duration_ms=64,.context={.kind="inspiration"}};memset(r.owner,'a',64);mbedtls_sha256(pcm,sizeof(pcm),hash,0);for(unsigned i=0;i<32;i++)snprintf(r.hash+2*i,3,"%02x",hash[i]);
 cb_record_extra_t extra={.session_id="reading_turn",.book_id="book",.book_page=2};memset(extra.book_version,'b',64);
 cb_frozen_reading_t *reading=calloc(1,sizeof(*reading)),*got=calloc(1,sizeof(*got));assert(reading&&got);strcpy(reading->book_id,"book");strcpy(reading->book_version,extra.book_version);memset(reading->frame_hash,'c',64);memset(reading->source_revision,'d',64);strcpy(reading->chapter_id,"chapter");reading->page=2;reading->start_offset=10;reading->end_offset=13;strcpy(reading->excerpt,"A\xf0\x9f\x8c\x8a\xe4\xb8\xad");assert(cb_reading_valid(reading));
 reset();int slot=cb_card_reserve_locked();assert(cb_card_commit_reading_locked(slot,&r,&extra,reading,pcm));assert(file("recordings/reading_record.meta")->bytes==sizeof(metadata_v2_t));assert(!valid((metadata_t *)file("recordings/reading_record.meta")->data));
 cb_pending=0;cb_card_audio_mount_locked();cb_record_t record;assert(cb_card_peek_locked(&slot,&record)&&cb_card_reading_locked(slot,got)&&!memcmp(reading,got,sizeof(*got)));
 file("recordings/reading_record.reading")->data[100]^=1;assert(!cb_card_reading_locked(slot,got));cb_pending=0;cb_card_audio_mount_locked();assert(cb_pending==1&&!cb_card_peek_locked(&slot,&record)&&file("recordings/reading_record.pcm"));
 for(int failure=0;failure<13;failure++){
  reset();slot=cb_card_reserve_locked();cut=failure;bool saved=cb_card_commit_reading_locked(slot,&r,&extra,reading,pcm);cut=-1;cb_pending=0;cb_card_audio_mount_locked();bool recovered=cb_card_peek_locked(&slot,&record);
  if(saved)assert(recovered);
  if(recovered)assert(cb_card_reading_locked(slot,got)&&!memcmp(reading,got,sizeof(*got)));
 }
 reset();slot=cb_card_reserve_locked();assert(cb_card_commit_reading_locked(slot,&r,&extra,reading,pcm));assert(cb_card_ack_locked(slot,&r)&&!file("recordings/reading_record.reading"));free(reading);free(got);reset();
 puts("PASS TF frozen reading: Unicode anchors and raw survive restart, V1 rejects V2, context corruption retains PCM and blocks upload, all commit cuts recover whole context, ACK retires sidecar");
}
int main(void){
 /* No TF: no 120 KiB reservation. Allocation failure keeps the persisted count,
    cannot expose a null index or authorize a receiver change over missing audio. */
 inserted=false;cb_card_audio_mount_locked();assert(!tf.slots&&index_allocations==0);
 assert(cb_card_owners_locked("owner")&&cb_card_discard_locked()&&cb_card_handover_locked("owner"));
 stored_hint=2;cb_pending=0;inserted=true;fail_index=true;cb_card_audio_mount_locked();
 assert(!tf.slots&&!available(&tf)&&tf.remembered==2&&cb_pending==2&&cb_card_reserve_locked()<0);
 cb_record_t empty={0};cb_record_extra_t x={0};int n=3;uint8_t b=0;
 cb_card_cancel_locked(3);assert(!cb_card_commit_locked(3,&empty,&x,&b));
 assert(!cb_card_peek_locked(&n,&empty)&&!cb_card_extra_locked(3,&x)&&!cb_card_read_locked(3,0,&b,1)&&!cb_card_ack_locked(3,&empty));
 assert(!cb_card_owners_locked("owner")&&!cb_card_discard_locked()&&!cb_card_handover_locked("owner"));
 fail_index=false;
 puts("PASS TF index: absent card allocates nothing; PSRAM failure preserves pending ownership and safely rejects access");
 uint8_t pcm[2048];memset(pcm,0x5b,sizeof(pcm));cb_record_t r={.bytes=sizeof(pcm)};strcpy(r.id,"record");strcpy(r.context.kind,"inspiration");memset(r.owner,'a',64);uint8_t sum[32];mbedtls_sha256(pcm,sizeof(pcm),sum,0);for(unsigned i=0;i<32;i++)snprintf(r.hash+2*i,3,"%02x",sum[i]);cb_record_extra_t extra={.segment_index=1};strcpy(extra.session_id,"session");
 remount(&r,&extra,pcm);
 reset();int slot=cb_card_reserve_locked();assert(slot==3&&cb_card_commit_locked(slot,&r,&extra,pcm));assert(cb_pending==1);
 cb_pending=0;cb_card_audio_mount_locked();cb_record_t got;assert(cb_card_peek_locked(&slot,&got)&&!strcmp(got.id,r.id));
 inserted=false;assert(!cb_card_peek_locked(&slot,&got)&&!cb_card_owners_locked(r.owner));inserted=true;
 assert(cb_card_ack_locked(slot,&r)&&cb_pending==0);cb_pending=0;cb_card_audio_mount_locked();assert(!cb_card_peek_locked(&slot,&got));
 puts("PASS TF audio: restart, ownership retention on removal, durable ACK and no duplicate queue entry");
 for(int failure=0;failure<11;failure++){
  reset();slot=cb_card_reserve_locked();assert(cb_card_commit_locked(slot,&r,&extra,pcm));
  assert(cb_media_write_locked(CB_MEDIA_TF,"recordings/unknown.pcm",0,pcm,sizeof(pcm),true));
  cut=failure;bool retired=cb_card_ack_locked(slot,&r);
  cut=-1;cb_pending=0;cb_card_audio_mount_locked();
  assert(file("recordings/unknown.pcm"));
  if(retired){
   assert(!cb_pending&&!cb_card_peek_locked(&slot,&got));
   assert(!file("recordings/record.pcm")&&!file("recordings/record.done"));
  }else{
   assert(cb_pending==1&&cb_card_peek_locked(&slot,&got)&&file("recordings/record.pcm"));
   assert(cb_card_ack_locked(slot,&r));
  }
 }
 /* Commit advanced far enough to keep a verified PCM temp + pending metadata. */
 reset();slot=cb_card_reserve_locked();cut=3;assert(!cb_card_commit_locked(slot,&r,&extra,pcm));
 cut=-1;cb_pending=0;cb_card_audio_mount_locked();
 assert(!file("recordings/record.meta")&&file("recordings/record.pcm.tmp"));
 assert(cb_card_peek_locked(&slot,&got)&&cb_card_ack_locked(slot,&r));
 assert(!cb_pending&&!file("recordings/record.pcm.tmp")&&!file("recordings/record.done"));
 puts("PASS ACK power cuts: reboot completes verified cleanup and preserves unknown PCM");
 for(int failure=0;failure<8;failure++){
  reset();slot=cb_card_reserve_locked();cut=failure;bool ok=cb_card_commit_locked(slot,&r,&extra,pcm);cut=-1;cb_pending=0;cb_card_audio_mount_locked();
  bool recover=cb_card_peek_locked(&slot,&got);
  if(ok){assert(recover);}
  if(recover){assert(!strcmp(got.hash,r.hash)&&got.bytes==sizeof(pcm));uint8_t readback[2048];assert(cb_card_read_locked(slot,0,readback,sizeof(readback))&&!memcmp(readback,pcm,sizeof(pcm)));}
 }
 reset();room=1024;assert(cb_card_reserve_locked()<0);
 reset();slot=cb_card_reserve_locked();assert(cb_card_commit_locked(slot,&r,&extra,pcm));file("recordings/record.pcm")->data[0]^=1;cb_pending=0;cb_card_audio_mount_locked();assert(cb_pending==1&&!cb_card_peek_locked(&slot,&got)&&!cb_card_owners_locked(r.owner));
 puts("PASS TF audio: power cuts at commit boundaries, full card, corrupted PCM isolated and retained");
 short_internal(&r,&extra,pcm);
 puts("PASS shortened LittleFS reservation: raw slots untouched, exact cap, durable readback, next admission and book preserved");
 reset();reading_storage();
 reset();inserted=false;internal=true;room=0x3e0000;cb_card_audio_mount_locked();
 uint8_t *speech=malloc(160000);assert(speech);memset(speech,0x24,160000);
 r.bytes=160000;r.duration_ms=5000;mbedtls_sha256(speech,r.bytes,sum,0);
 for(unsigned i=0;i<32;i++)snprintf(r.hash+2*i,3,"%02x",sum[i]);
 unsigned takes=0;
 while((slot=cb_card_reserve_locked())>=0){
  assert(slot>=CB_FLASH_FILE_BASE&&takes<CB_FLASH_FILE_SLOTS);
  snprintf(r.id,sizeof(r.id),"short-%u",takes++);
  assert(cb_card_commit_locked(slot,&r,&extra,speech));
 }
 assert(takes>3&&cb_pending==takes&&cb_media_free_locked(CB_MEDIA_INTERNAL)>262144);
 cb_pending=0;inserted=true;cb_card_audio_mount_locked();
 assert(cb_pending==takes&&cb_card_owners_locked(r.owner));
 assert(cb_card_handover_locked(r.owner));
 for(unsigned i=0;i<takes;i++){
  assert(cb_card_peek_locked(&slot,&got)&&slot>=CB_FLASH_FILE_BASE&&got.bytes==r.bytes);
  assert(cb_card_authorized_locked(&got,r.owner));
  uint8_t byte=0;assert(cb_card_read_locked(slot,r.bytes-1,&byte,1)&&byte==0x24);
  assert(cb_card_ack_locked(slot,&got));
 }
 assert(!cb_pending);free(speech);
 printf("PASS offline flash: %u five-second takes before raw fallback, remount with TF, handover, readback and ACK\n",takes);
 return 0;
}
