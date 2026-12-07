#include "card_audio.h"
#include "media.h"
#include "shared_spi.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stddef.h>
enum {CARD_MAGIC=0x31415243};
typedef struct {uint32_t magic;cb_record_t record;cb_record_extra_t extra;uint8_t checksum[32];} metadata_t;
typedef struct {uint32_t magic;cb_record_t record;cb_record_extra_t extra;uint8_t reading_hash[32],checksum[32];} metadata_v2_t;
enum {CARD_V2_MAGIC=0x32415243};
typedef struct {bool occupied,healthy,temporary;uint32_t reserved_bytes;metadata_t meta;uint8_t reading_hash[32];} card_slot_t;
typedef enum {POOL_UNAVAILABLE,POOL_READY,POOL_ALLOC_FAILED,POOL_SCAN_FAILED,POOL_INDEX_LIMIT,POOL_COUNT_FAILED,POOL_COMMIT_FAILED} pool_state_t;
/* Index data never participates in cache-disabled ISR/flash code. Keep scarce
 * internal RAM available for FreeRTOS stacks, DMA and Wi-Fi; absent cards need
 * no index at all. Persisted missing-card hints remain independent of allocation. */
typedef struct {
 cb_media_t media;
 const char *hint_namespace;
 int base, limit;
 unsigned remembered, pending, cursor, retained;
 pool_state_t state;
 card_slot_t *slots;
} audio_pool_t;
static audio_pool_t tf={.media=CB_MEDIA_TF,.hint_namespace="cb_card",.base=CB_SLOTS,.limit=CB_CARD_SLOTS};
static audio_pool_t flash={.media=CB_MEDIA_INTERNAL,.hint_namespace="cb_flash_audio",.base=CB_FLASH_FILE_BASE,.limit=CB_FLASH_FILE_SLOTS};
static audio_pool_t *pool_for(int slot){return slot>=CB_FLASH_FILE_BASE?&flash:&tf;}
static bool available(const audio_pool_t *pool){return pool->state==POOL_READY&&cb_media_ready(pool->media);}
static void name(char out[192],const char *id,const char *suffix){snprintf(out,192,"recordings/%s.%s",id,suffix);}
static bool hint(audio_pool_t *pool,unsigned count){
 nvs_handle_t h;if(nvs_open(pool->hint_namespace,NVS_READWRITE,&h)!=ESP_OK)return false;
 bool ok=nvs_set_u32(h,"pending",count)==ESP_OK&&nvs_commit(h)==ESP_OK;uint32_t got=UINT32_MAX;
 ok=ok&&nvs_get_u32(h,"pending",&got)==ESP_OK&&got==count;nvs_close(h);if(ok)pool->remembered=count;return ok;
}
static bool hash_file(audio_pool_t *pool,const char *path,size_t bytes,char out[65]){
 enum {BLOCK_BYTES=4096};uint8_t *buffer=heap_caps_malloc(BLOCK_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!buffer)return false;
 uint8_t hash[32];mbedtls_sha256_context ctx;mbedtls_sha256_init(&ctx);bool ok=mbedtls_sha256_starts(&ctx,0)==0;
 for(size_t offset=0;offset<bytes&&ok;offset+=BLOCK_BYTES){size_t n=bytes-offset;if(n>BLOCK_BYTES)n=BLOCK_BYTES;ok=cb_media_read_locked(pool->media,path,offset,buffer,n)&&mbedtls_sha256_update(&ctx,buffer,n)==0;}
 ok=ok&&mbedtls_sha256_finish(&ctx,hash)==0;mbedtls_sha256_free(&ctx);free(buffer);
 if(ok){for(unsigned i=0;i<32;i++)snprintf(out+2*i,3,"%02x",hash[i]);}return ok;
}
static bool valid(const metadata_t *meta){
 uint8_t hash[32];return meta->magic==CARD_MAGIC&&memchr(meta->record.id,0,CB_ID)&&cb_id_valid(meta->record.id)&&
  memchr(meta->record.hash,0,65)&&cb_hash_valid(meta->record.hash)&&memchr(meta->record.owner,0,65)&&
  meta->record.bytes>0&&meta->record.bytes<=CB_PCM_BYTES&&!(meta->record.bytes&1)&&cb_context_valid(&meta->record.context)&&
  memchr(meta->extra.session_id,0,CB_ID)&&memchr(meta->extra.book_id,0,CB_ID)&&memchr(meta->extra.book_version,0,65)&&
  mbedtls_sha256((const uint8_t *)meta,offsetof(metadata_t,checksum),hash,0)==0&&!memcmp(hash,meta->checksum,32);
}
static bool has_reading(const uint8_t hash[32]){static const uint8_t zero[32]={0};return memcmp(hash,zero,32)!=0;}
static bool read_meta(audio_pool_t *pool,const char *path,metadata_t *meta,uint8_t reading_hash[32]){
 memset(reading_hash,0,32);int64_t size=cb_media_size_locked(pool->media,path);
 if(size==sizeof(*meta))return cb_media_read_locked(pool->media,path,0,meta,sizeof(*meta))&&valid(meta);
 if(size!=sizeof(metadata_v2_t))return false;
 metadata_v2_t v2;uint8_t hash[32];
 if(!cb_media_read_locked(pool->media,path,0,&v2,sizeof(v2))||v2.magic!=CARD_V2_MAGIC||mbedtls_sha256((uint8_t *)&v2,offsetof(metadata_v2_t,checksum),hash,0)||memcmp(hash,v2.checksum,32)||!has_reading(v2.reading_hash))return false;
 memset(meta,0,sizeof(*meta));meta->magic=CARD_MAGIC;meta->record=v2.record;meta->extra=v2.extra;
 if(mbedtls_sha256((uint8_t *)meta,offsetof(metadata_t,checksum),meta->checksum,0)||!valid(meta))return false;
 memcpy(reading_hash,v2.reading_hash,32);return true;
}
static bool write_meta(audio_pool_t *pool,const char *path,const metadata_t *meta,const uint8_t reading_hash[32]){
 if(!has_reading(reading_hash))return cb_media_atomic_locked(pool->media,path,meta,sizeof(*meta));
 metadata_v2_t v2={.magic=CARD_V2_MAGIC,.record=meta->record,.extra=meta->extra};memcpy(v2.reading_hash,reading_hash,32);
 return mbedtls_sha256((uint8_t *)&v2,offsetof(metadata_v2_t,checksum),v2.checksum,0)==0&&cb_media_atomic_locked(pool->media,path,&v2,sizeof(v2));
}
static bool read_context(audio_pool_t *pool,const metadata_t *meta,const uint8_t reading_hash[32],cb_frozen_reading_t *out){
 if(out)memset(out,0,sizeof(*out));
 if(!has_reading(reading_hash))return true;
 char path[192];name(path,meta->record.id,"reading");cb_reading_blob_t *b=heap_caps_malloc(sizeof(*b),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 bool ok=b&&cb_media_size_locked(pool->media,path)==sizeof(*b)&&cb_media_read_locked(pool->media,path,0,b,sizeof(*b))&&cb_reading_blob_valid(b,&meta->record,reading_hash)&&!strcmp(b->reading.book_id,meta->extra.book_id)&&!strcmp(b->reading.book_version,meta->extra.book_version)&&b->reading.page==meta->extra.book_page;
 if(ok&&out)*out=b->reading;
 free(b);return ok;
}
/* Only a checked retirement marker authorizes cleanup after a reboot. Leave
 * legacy orphan PCM and files with ambiguous ownership available for recovery. */
static void clean_retired(audio_pool_t *pool,const char *id){
 char path[192];
 name(path,id,"meta");if(cb_media_size_locked(pool->media,path)>=0)return;
 name(path,id,"pending");if(cb_media_size_locked(pool->media,path)>=0)return;
 const char *const files[]={"pcm","pcm.tmp","reading","reading.tmp","meta.tmp","pending.tmp"};
 for(unsigned i=0;i<sizeof(files)/sizeof(*files);i++){
  name(path,id,files[i]);if(!cb_media_remove_locked(pool->media,path))return;
 }
 name(path,id,"done");(void)cb_media_remove_locked(pool->media,path);
}
struct scan_state {audio_pool_t *pool; unsigned found;};
static bool scan(const char *file,void *context){
 struct scan_state *scan=context;audio_pool_t *pool=scan->pool;unsigned *count=&scan->found;size_t len=strlen(file);bool pending=len>8&&!strcmp(file+len-8,".pending");
 bool retired=len>5&&!strcmp(file+len-5,".done");
 if(!retired&&!pending&&(len<6||strcmp(file+len-5,".meta")))return true;
 char path[192];snprintf(path,sizeof(path),"recordings/%s",file);metadata_t meta={0};uint8_t reading_hash[32]={0};
 bool ok=read_meta(pool,path,&meta,reading_hash);
 if(retired){
  if(ok&&strlen(meta.record.id)==len-5&&!memcmp(meta.record.id,file,len-5))clean_retired(pool,meta.record.id);
  return true;
 }
 ok=ok&&read_context(pool,&meta,reading_hash,NULL);
 if(ok){size_t idlen=len-(pending?8:5);ok=strlen(meta.record.id)==idlen&&!memcmp(meta.record.id,file,idlen);}
 for(unsigned i=0;ok&&i<*count;i++)if(!strcmp(pool->slots[i].meta.record.id,meta.record.id))return true;
 if(*count>=(unsigned)pool->limit){pool->state=POOL_INDEX_LIMIT;return false;}
 bool use_temporary=false;
 if(ok){
  /* A durable intent and a checked PCM file are sufficient for recovery.
   * Keep the original files and quarantine conflicting metadata or PCM. */
  char sibling[192],pcm[192],hash[65];name(sibling,meta.record.id,pending?"meta":"pending");
  if(cb_media_size_locked(pool->media,sibling)>=0){
   metadata_t other;uint8_t other_hash[32];
   ok=read_meta(pool,sibling,&other,other_hash)&&!memcmp(&meta,&other,sizeof(meta))&&!memcmp(reading_hash,other_hash,32);
  }
  if(ok){
   name(pcm,meta.record.id,"pcm");
   int64_t bytes=cb_media_size_locked(pool->media,pcm);
   use_temporary=bytes<0&&pending;
   if(use_temporary){name(pcm,meta.record.id,"pcm.tmp");bytes=cb_media_size_locked(pool->media,pcm);}
   ok=bytes==meta.record.bytes&&hash_file(pool,pcm,meta.record.bytes,hash)&&!strcmp(hash,meta.record.hash);
  }
 }
 unsigned index=(*count)++;
 if(!ok)pool->retained++;
 pool->slots[index]=(card_slot_t){.occupied=true,.healthy=ok,.temporary=use_temporary,.meta=meta};
 memcpy(pool->slots[index].reading_hash,reading_hash,32);return true;
}
static void mount_pool(audio_pool_t *pool,bool boot){
 free(pool->slots);pool->slots=NULL;pool->retained=0;nvs_handle_t h;uint32_t count=0;
 if(boot){
  if(nvs_open(pool->hint_namespace,NVS_READONLY,&h)==ESP_OK){(void)nvs_get_u32(h,"pending",&count);nvs_close(h);}
  pool->remembered=count;
 }
 pool->state=POOL_UNAVAILABLE;
 if(!cb_media_ready(pool->media))return;
 pool->slots=heap_caps_calloc(pool->limit,sizeof(*pool->slots),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!pool->slots){pool->state=POOL_ALLOC_FAILED;cb_error("Recording file index unavailable; existing audio preserved");return;}
 pool->state=POOL_READY;
 struct scan_state state={.pool=pool};
 if(!cb_media_list_locked(pool->media,"recordings",scan,&state))pool->state=POOL_SCAN_FAILED;
 else if(!cb_media_ready(pool->media))pool->state=POOL_UNAVAILABLE;
 else if(pool->state==POOL_READY&&pool->remembered!=state.found&&!hint(pool,state.found))pool->state=POOL_COUNT_FAILED;
}

static unsigned reserved_slots(const audio_pool_t *pool){
 unsigned reserved=0;
 if(pool->slots)for(int i=0;i<pool->limit;i++)reserved+=pool->slots[i].reserved_bytes!=0;
 return reserved;
}
enum { INTERNAL_MEDIA_RESERVE=262144, FILE_COMMIT_OVERHEAD=16384 };
static uint64_t internal_pcm_room(void){
 const uint64_t room=cb_media_free_locked(CB_MEDIA_INTERNAL);
 const size_t reserve=INTERNAL_MEDIA_RESERVE+sizeof(cb_reading_blob_t)+FILE_COMMIT_OVERHEAD;
 return room>reserve?room-reserve:0;
}
static int free_slots(audio_pool_t *pool){
 if(!available(pool))return 0;
 unsigned free=0,reserved=reserved_slots(pool);
 for(int i=0;i<pool->limit;i++)if(!pool->slots[i].reserved_bytes&&!pool->slots[i].occupied)free++;
 uint64_t bytes=cb_media_free_locked(pool->media);
 if(pool==&flash)bytes=bytes>INTERNAL_MEDIA_RESERVE?bytes-INTERNAL_MEDIA_RESERVE:0;
 uint64_t capacity=bytes/(CB_PCM_BYTES+sizeof(cb_reading_blob_t)+FILE_COMMIT_OVERHEAD);
 capacity=capacity>reserved?capacity-reserved:0;
 return (int)(capacity<free?capacity:free);
}
static int reserve_slot(audio_pool_t *pool,uint32_t bytes){
 for(unsigned i=0;i<(unsigned)pool->limit;i++)
  if(!pool->slots[i].occupied&&!pool->slots[i].reserved_bytes){pool->slots[i].reserved_bytes=bytes;return (int)i+pool->base;}
 return -1;
}
static int reserve(audio_pool_t *pool){
 return free_slots(pool)>0?reserve_slot(pool,CB_PCM_BYTES):-1;
}
#ifdef CB_BOARD_V3_NON_TOUCH
int cb_card_reserve_short_internal_locked(size_t minimum_bytes,size_t *max_bytes){
 if(!available(&flash)||reserved_slots(&flash))return -1;
 uint64_t capacity=internal_pcm_room();
 if(capacity>CB_PCM_BYTES/2u)capacity=CB_PCM_BYTES/2u;
 capacity-=capacity%32u;
 if(!capacity||capacity<minimum_bytes)return -1;
 const int slot=reserve_slot(&flash,(uint32_t)capacity);
 if(slot>=0)*max_bytes=(size_t)capacity;
 return slot;
}
#endif
void cb_card_cancel_locked(int slot){audio_pool_t *pool=pool_for(slot);slot-=pool->base;if(pool->slots&&slot>=0&&slot<pool->limit)pool->slots[slot].reserved_bytes=0;}
bool cb_card_commit_locked(int slot,const cb_record_t *record,const cb_record_extra_t *extra,const uint8_t *pcm){return cb_card_commit_reading_locked(slot,record,extra,NULL,pcm);}
bool cb_card_commit_reading_locked(int slot,const cb_record_t *record,const cb_record_extra_t *extra,const cb_frozen_reading_t *reading,const uint8_t *pcm){
 audio_pool_t *pool=pool_for(slot);slot-=pool->base;
 if(!pool->slots||slot<0||slot>=pool->limit||!pool->slots[slot].reserved_bytes||
    record->bytes>pool->slots[slot].reserved_bytes||pool->slots[slot].occupied||!cb_media_ready(pool->media))return false;
 if(pool==&flash&&record->bytes>internal_pcm_room())return false;
 metadata_t meta={.magic=CARD_MAGIC,.record=*record,.extra=*extra};char path[192],temporary[192],hash[65];uint8_t reading_hash[32]={0};
 if(reading&&(!cb_reading_valid(reading)||strcmp(reading->book_id,extra->book_id)||strcmp(reading->book_version,extra->book_version)||reading->page!=extra->book_page))return false;
 if(mbedtls_sha256((uint8_t *)&meta,offsetof(metadata_t,checksum),meta.checksum,0)||!valid(&meta))return false;
 if(reading){
  cb_reading_blob_t *b=heap_caps_malloc(sizeof(*b),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);char context_path[192];name(context_path,record->id,"reading");
  bool saved=b&&cb_reading_blob_make(b,record,reading);
  if(saved){memcpy(reading_hash,b->checksum,32);saved=cb_media_atomic_locked(pool->media,context_path,b,sizeof(*b))&&read_context(pool,&meta,reading_hash,NULL);}
  free(b);if(!saved)return false;
 }
 name(path,record->id,"pcm");name(temporary,record->id,"pcm.tmp");
 /* Persist a conservative missing-card hint before committing any new audio. */
 unsigned previous=pool->remembered;if(!hint(pool,previous+1)){pool->state=POOL_COUNT_FAILED;return false;}
 char intent[192];name(intent,record->id,"pending");
 bool ok=write_meta(pool,intent,&meta,reading_hash)&&cb_media_write_locked(pool->media,temporary,0,pcm,record->bytes,true)&&hash_file(pool,temporary,record->bytes,hash)&&!strcmp(hash,record->hash)&&cb_media_rename_locked(pool->media,temporary,path);
 name(path,record->id,"meta");
 /* The reserved index entry is invisible until the entire readback matches.
    Reuse it instead of nesting another metadata copy above filesystem calls. */
 card_slot_t *entry=&pool->slots[slot];
 ok=ok&&write_meta(pool,path,&meta,reading_hash)&&read_meta(pool,path,&entry->meta,entry->reading_hash)&&
    !memcmp(&meta,&entry->meta,sizeof(meta))&&!memcmp(reading_hash,entry->reading_hash,32);
 if(ok){(void)cb_media_remove_locked(pool->media,intent);entry->occupied=entry->healthy=true;}
 else {pool->state=POOL_COMMIT_FAILED;cb_error("Recording file commit incomplete; original retained for recovery");}
 pool->pending++;cb_pending++;
 pool->slots[slot].reserved_bytes=0;return ok;
}
static bool peek(audio_pool_t *pool,int *slot,cb_record_t *record){
 if(!available(pool))return false;

 for(unsigned n=0;n<(unsigned)pool->limit;n++){unsigned i=(pool->cursor+n)%pool->limit;if(pool->slots[i].occupied&&pool->slots[i].healthy){*slot=(int)i+pool->base;*record=pool->slots[i].meta.record;pool->cursor=(i+1)%pool->limit;return true;}}return false;
}
bool cb_card_extra_locked(int slot,cb_record_extra_t *extra){audio_pool_t *pool=pool_for(slot);slot-=pool->base;if(!pool->slots||slot<0||slot>=pool->limit||!pool->slots[slot].healthy)return false;*extra=pool->slots[slot].meta.extra;return true;}
bool cb_card_reading_locked(int slot,cb_frozen_reading_t *out){audio_pool_t *pool=pool_for(slot);slot-=pool->base;if(!pool->slots||slot<0||slot>=pool->limit||!pool->slots[slot].healthy)return false;return read_context(pool,&pool->slots[slot].meta,pool->slots[slot].reading_hash,out);}
bool cb_card_read_locked(int slot,size_t offset,uint8_t *out,size_t count){
 audio_pool_t *pool=pool_for(slot);slot-=pool->base;if(!pool->slots||slot<0||slot>=pool->limit||!pool->slots[slot].healthy||!cb_media_ready(pool->media))return false;
 char path[192];name(path,pool->slots[slot].meta.record.id,pool->slots[slot].temporary?"pcm.tmp":"pcm");
 return cb_media_read_locked(pool->media,path,offset,out,count);
}
bool cb_card_ack_locked(int slot,const cb_record_t *record){
 audio_pool_t *pool=pool_for(slot);slot-=pool->base;if(!pool->slots||slot<0||slot>=pool->limit||!pool->slots[slot].healthy||strcmp(pool->slots[slot].meta.record.id,record->id)||!cb_media_ready(pool->media))return false;
 /* Move the existing, checksummed metadata to a retirement marker before
  * removing the PCM. The marker also covers recovered intent-only recordings. */
 char metadata[192],intent[192],retired[192];
 name(metadata,record->id,"meta");name(intent,record->id,"pending");name(retired,record->id,"done");
 const char *source=intent;
 if(cb_media_size_locked(pool->media,metadata)>=0){
  if(!cb_media_remove_locked(pool->media,intent))return false;
  source=metadata;
 }
 if(!cb_media_rename_locked(pool->media,source,retired))return false;
 pool->slots[slot].healthy=pool->slots[slot].occupied=false;pool->pending--;cb_pending--;
 if(!hint(pool,pool->remembered?pool->remembered-1:0))pool->state=POOL_COUNT_FAILED;
 clean_retired(pool,record->id);
 return true;
}
static bool owners_match(audio_pool_t *pool,const char *owner){
 if(pool->remembered&&!available(pool))return false;
 if(!pool->slots)return pool->remembered==0;
 for(unsigned i=0;i<(unsigned)pool->limit;i++)if(pool->slots[i].occupied&&(!pool->slots[i].healthy||(pool->slots[i].meta.record.owner[0]&&strcmp(pool->slots[i].meta.record.owner,owner))))return false;
 return true;
}
static bool discard(audio_pool_t *pool){
 if(pool->remembered&&!available(pool))return false;
 if(!pool->slots)return pool->remembered==0;
 for(unsigned i=0;i<(unsigned)pool->limit;i++)if(pool->slots[i].occupied){if(!pool->slots[i].healthy||!cb_card_ack_locked((int)i+pool->base,&pool->slots[i].meta.record))return false;}
 return pool->remembered==0;
}
static void grant_path(char path[192],const cb_record_t *record,const char *destination){snprintf(path,192,"recordings/%s.%.16s.grant",record->id,destination);}
static bool handover(audio_pool_t *pool,const char *destination){
 if(pool->remembered&&!available(pool))return false;
 if(!pool->slots)return pool->remembered==0;
 for(unsigned i=0;i<(unsigned)pool->limit;i++)if(pool->slots[i].occupied){
  if(!pool->slots[i].healthy)return false;
  char path[192];grant_path(path,&pool->slots[i].meta.record,destination);
  struct {char destination[65];metadata_t metadata;} grant={0},got;
  memcpy(grant.destination,destination,65);grant.metadata=pool->slots[i].meta;
  if(cb_media_size_locked(pool->media,path)==sizeof(grant)&&cb_media_read_locked(pool->media,path,0,&got,sizeof(got))&&!memcmp(&got,&grant,sizeof(got)))continue;
  if(!cb_media_atomic_locked(pool->media,path,&grant,sizeof(grant))||!cb_media_read_locked(pool->media,path,0,&got,sizeof(got))||memcmp(&got,&grant,sizeof(got)))return false;
 }return true;
}
static bool authorized(audio_pool_t *pool,const cb_record_t *record,const char *destination){
 if(!cb_media_ready(pool->media))return false;
 char path[192];grant_path(path,record,destination);
 struct {char destination[65];metadata_t metadata;} grant;
 return cb_media_size_locked(pool->media,path)==sizeof(grant)&&cb_media_read_locked(pool->media,path,0,&grant,sizeof(grant))&&
  !memcmp(grant.destination,destination,65)&&valid(&grant.metadata)&&!memcmp(&grant.metadata.record,record,sizeof(*record));
}

void cb_card_audio_mount_locked(void){
 mount_pool(&tf,true);mount_pool(&flash,true);
 tf.pending=tf.remembered;flash.pending=flash.remembered;
 cb_pending+=tf.pending+flash.pending;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_card_audio_tf_needs_rebuild_locked(void){
 return cb_media_ready(CB_MEDIA_TF)&&tf.state!=POOL_READY&&tf.state!=POOL_INDEX_LIMIT;
}
void cb_card_audio_tf_rebuild_locked(void){
 unsigned previous=tf.pending;
 mount_pool(&tf,false);
 /* Other pools contribute to the same aggregate and are untouched. */
 tf.pending=tf.remembered;
 cb_pending+=tf.pending-previous;
}
static int pool_status(audio_pool_t *pool,cJSON *pools,const char *name){
 static const char *const reasons[]={"media_unavailable","ready","index_allocation_failed","index_scan_failed","index_limit","pending_count_failed","commit_failed"};
 cJSON *out=cJSON_AddObjectToObject(pools,name);
 unsigned reserved=reserved_slots(pool);
 int free=free_slots(pool);
 const char *state=reasons[pool->state];
 if(pool->state==POOL_READY){
  if(!available(pool))state="media_unavailable";
  else if(!free){
   unsigned claimed=reserved;
   for(int i=0;i<pool->limit;i++)claimed+=pool->slots[i].occupied;
   state=claimed>=(unsigned)pool->limit?"slots_exhausted":"space_limited";
  }else if(pool->retained)state="records_need_recovery";
 }
 cJSON_AddStringToObject(out,"state",state);
 cJSON_AddNumberToObject(out,"freeSlots",free);
 cJSON_AddNumberToObject(out,"pending",pool->pending);
 cJSON_AddNumberToObject(out,"reserved",reserved);
 return free;
}
int cb_card_audio_status_locked(cJSON *pools){
 int free=pool_status(&tf,pools,"tf");
 return free+pool_status(&flash,pools,"internalFiles");
}
#endif
unsigned cb_card_pending_locked(void){return tf.remembered+flash.remembered;}
int cb_card_free_slots_locked(void){return free_slots(&tf)+free_slots(&flash);}
unsigned cb_card_reserved_locked(void){
 return reserved_slots(&tf)+reserved_slots(&flash);
}
int cb_card_reserve_locked(void){
 int slot=reserve(&tf);
 return slot>=0?slot:reserve(&flash);
}
bool cb_card_peek_slot_locked(int slot,cb_record_t *record){
 audio_pool_t *pool=pool_for(slot);
 int i=slot-pool->base;
 if(!available(pool)||i<0||i>=pool->limit)return false;
 if(!pool->slots[i].occupied||!pool->slots[i].healthy)return false;
 *record=pool->slots[i].meta.record;
 return true;
}
bool cb_card_peek_locked(int *slot,cb_record_t *record){
 static bool flash_first;
 flash_first=!flash_first;
 return flash_first?(peek(&flash,slot,record)||peek(&tf,slot,record)):(peek(&tf,slot,record)||peek(&flash,slot,record));
}
bool cb_card_owners_locked(const char *owner){return owners_match(&tf,owner)&&owners_match(&flash,owner);}
bool cb_card_discard_locked(void){return discard(&tf)&&discard(&flash);}
bool cb_card_handover_locked(const char *destination){return handover(&tf,destination)&&handover(&flash,destination);}
bool cb_card_authorized_locked(const cb_record_t *record,const char *destination){
 return authorized(&tf,record,destination)||authorized(&flash,record,destination);
}
