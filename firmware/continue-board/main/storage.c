#include "ui_locale.h"
#include "app.h"
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
#include "device_settings.h"
#include "local_spark_view.h"
#include "local_sparks_storage.h"
#endif
#include "reading_context.h"
#include "books.h"
#include "power_idle.h"
#include "card_audio.h"
#include "shared_spi.h"
#include "receiver_handover.h"
#include "power_control.h"
#include "connection_feedback.h"
#include "record_ui.h"
#include "cache_writer.h"
#include "bitmap_rle.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#define REC_MAGIC 0x43425231u
#define CACHE_MAGIC 0x43424331u
#define STORE_MAGIC 0x43425331u
enum { SECTOR=4096,SLOT_BYTES=0x200000,SLOT_BASE=0x10000,CACHE_BASE=0x610000,ACK_OFFSET=2048 };
typedef struct {uint32_t magic,version;cb_record_t record;uint8_t checksum[32];} disk_record_t;
typedef struct {cb_bundle_t bundle;uint64_t generation;uint8_t hashes[CB_MAX_PAGES][32];uint8_t checksum[32];} disk_bundle_t;
typedef struct {uint32_t magic,version,slot_bytes,slots,cache_base;uint8_t checksum[32];} disk_format_t;
_Static_assert(sizeof(cb_page_t)==656&&offsetof(cb_page_t,context)==256&&offsetof(cb_page_t,organization_version)==252,"Page ABI padding changed");
_Static_assert(offsetof(cb_page_t,appearance)==243 && offsetof(cb_page_t,page)==244,"Page appearance must reuse padding only");
_Static_assert(sizeof(cb_context_t)==400&&sizeof(cb_record_t)==664&&sizeof(disk_bundle_t)==22280,"Persistent layout ABI changed; increment format version");
_Static_assert(sizeof(disk_record_t)<ACK_OFFSET,"Record header overlaps receipt marker");
_Static_assert(sizeof(disk_bundle_t)+CB_MAX_PAGES*CB_FRAME_BYTES<SLOT_BYTES,"Cache exceeds independent generation slot");
static const esp_partition_t *partition,*cache_partition;
static unsigned cache_banks=2;
static bool occupied[CB_SLOTS],reserved[CB_SLOTS],healthy[CB_SLOTS];
static cb_record_t records[CB_SLOTS];
static int cache_slot=-1;
static uint64_t cache_generation;
static _Atomic(const char *) install_stage="idle";
static atomic_int install_page;
static atomic_bool install_active;
bool cb_bundle_installing(void){return atomic_load(&install_active);}
void cb_bundle_status(cJSON *out){cJSON_AddBoolToObject(out,"bundleInstallActive",atomic_load(&install_active));cJSON_AddStringToObject(out,"bundleInstallStage",atomic_load(&install_stage));cJSON_AddNumberToObject(out,"bundleInstallPage",atomic_load(&install_page));}
/* Task-only metadata; keep scarce internal DMA RAM for display, Wi-Fi and BLE.
   Allocate after verified storage startup; a failed allocation disables cache use. */
static disk_bundle_t *cache_meta_storage;
#define cache_meta (*cache_meta_storage)
static bool cache_meta_ready(void){
    if(!cache_meta_storage)cache_meta_storage=heap_caps_calloc(1,sizeof(*cache_meta_storage),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    return cache_meta_storage!=NULL;
}
typedef struct {uint32_t magic;cb_record_extra_t extra;uint8_t checksum[32];} disk_extra_t;
enum {EXTRA_OFFSET=1024,EXTRA_MAGIC=0x31455843,EXTRA_V2_MAGIC=0x32455843,READING_OFFSET=SLOT_BYTES-CB_READING_TAIL_BYTES};
typedef struct {uint32_t magic;cb_record_extra_t extra;uint8_t reading_hash[32],checksum[32];} disk_extra_v2_t;
_Static_assert(EXTRA_OFFSET+sizeof(disk_extra_v2_t)<ACK_OFFSET,"V2 extra overlaps ACK");
_Static_assert(SECTOR+CB_PCM_BYTES<=READING_OFFSET,"Reading context overlaps PCM");
_Static_assert(EXTRA_OFFSET+sizeof(disk_extra_t)<ACK_OFFSET,"Session metadata overlaps ACK");
static size_t record_offset(int slot){return SLOT_BASE+(size_t)slot*SLOT_BYTES;}
static size_t cache_offset(int slot){return CACHE_BASE+(size_t)slot*SLOT_BYTES;}
static const esp_partition_t *region(size_t *offset){
    if(cache_partition&&*offset>=CACHE_BASE){*offset-=CACHE_BASE;return cache_partition;}
    return partition;
}
static bool read_at(size_t offset,void *out,size_t bytes){
    const esp_partition_t *p=region(&offset);return p&&offset+bytes<=p->size&&esp_partition_read(p,offset,out,bytes)==ESP_OK;
}
static bool write_at(size_t offset,const void *data,size_t bytes){
    const esp_partition_t *p=region(&offset);return p&&offset+bytes<=p->size&&esp_partition_write(p,offset,data,bytes)==ESP_OK;
}
static bool cache_read(void *unused,size_t offset,void *data,size_t bytes){(void)unused;return read_at(offset,data,bytes);}
static bool cache_erase(void *unused,size_t offset,size_t bytes){(void)unused;const esp_partition_t *p=region(&offset);return p&&offset+bytes<=p->size&&esp_partition_erase_range(p,offset,bytes)==ESP_OK;}
static bool cache_write(void *unused,size_t offset,const void *data,size_t bytes){(void)unused;return write_at(offset,data,bytes);}
static bool cache_step(void *unused){(void)unused;vTaskDelay(1);return !cb_power_shutting_down()&&!cb_record_active;}
static const cb_cache_io_t cache_io={.read=cache_read,.erase=cache_erase,.write=cache_write,.step=cache_step};
static bool blank(const void *data,size_t n){const uint8_t *p=data;for(size_t i=0;i<n;i++)if(p[i]!=0xff)return false;return true;}
static void hash_text(const uint8_t hash[32],char out[65]){for(unsigned i=0;i<32;i++){static const char hex[]="0123456789abcdef";out[2*i]=hex[hash[i]>>4];out[2*i+1]=hex[hash[i]&15];}out[64]=0;}
static bool hash_region(size_t offset,size_t bytes,uint8_t hash[32]){
    uint8_t buffer[1024];mbedtls_sha256_context ctx;mbedtls_sha256_init(&ctx);
    bool ok=mbedtls_sha256_starts(&ctx,0)==0;size_t consumed=0;
    while(bytes&&ok){size_t n=bytes>sizeof(buffer)?sizeof(buffer):bytes;ok=read_at(offset,buffer,n)&&mbedtls_sha256_update(&ctx,buffer,n)==0;bytes-=n;offset+=n;consumed+=n;if(bytes&&!(consumed%16384))vTaskDelay(1);}
    ok=ok&&mbedtls_sha256_finish(&ctx,hash)==0;mbedtls_sha256_free(&ctx);return ok;
}
static bool record_valid(const cb_record_t *r){
    return memchr(r->id,0,sizeof(r->id))&&memchr(r->hash,0,sizeof(r->hash))&&memchr(r->owner,0,sizeof(r->owner))&&
        memchr(r->created_at,0,sizeof(r->created_at))&&cb_id_valid(r->id)&&cb_hash_valid(r->hash)&&
        r->bytes>0&&r->bytes<=CB_PCM_BYTES&&!(r->bytes&1)&&r->duration_ms==r->bytes/32&&cb_context_valid(&r->context);
}
static bool verify_record(const disk_record_t *r,int slot){
    uint8_t hash[32];char text[65];
    if(r->magic!=REC_MAGIC||r->version!=1||!record_valid(&r->record)||
       mbedtls_sha256((const uint8_t *)r,offsetof(disk_record_t,checksum),hash,0)||memcmp(hash,r->checksum,32))return false;
    if(!hash_region(record_offset(slot)+SECTOR,r->record.bytes,hash))return false;
    hash_text(hash,text);return !strcmp(text,r->record.hash);
}
static bool commit_header(size_t offset,const void *header,size_t bytes){
    /* The final four-byte magic is the commit point. Interrupted body writes
       cannot turn an incomplete recording/cache into a committed generation. */
    const uint8_t *data=header;
    return write_at(offset+4,data+4,bytes-4)&&write_at(offset,data,4);
}
bool cb_storage_mount(bool initialize){
    if(cb_storage_ready)return true;
    partition=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"outbox");
    if(!partition||partition->address!=0x210000||partition->readonly){cb_error("Internal outbox partition mismatch");return false;}
    if(partition->size==CACHE_BASE){
        cache_partition=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"pagecache");
        if(!cache_partition||cache_partition->address!=0x820000||cache_partition->size!=0x1f0000||cache_partition->readonly){
            cache_partition=NULL;cb_error("Page cache partition mismatch");return false;
        }
        cache_banks=1;
    }else if(partition->size!=0xdf0000){cb_error("Internal outbox partition mismatch");return false;}
    disk_format_t format;uint8_t hash[32];
    if(!read_at(0,&format,sizeof(format)))return false;
    bool formatted=format.magic==STORE_MAGIC&&format.version==1&&format.slot_bytes==SLOT_BYTES&&format.slots==CB_SLOTS&&format.cache_base==CACHE_BASE&&
        mbedtls_sha256((uint8_t *)&format,offsetof(disk_format_t,checksum),hash,0)==0&&!memcmp(hash,format.checksum,32);
    if(!formatted&&initialize){
        uint8_t data[1024];
        for(size_t offset=0;offset<partition->size;offset+=sizeof(data)){
            if(!read_at(offset,data,sizeof(data))||!blank(data,sizeof(data))){cb_error("Initialization refused: outbox partition is not entirely blank");return false;}
        }
        format=(disk_format_t){.magic=STORE_MAGIC,.version=1,.slot_bytes=SLOT_BYTES,.slots=CB_SLOTS,.cache_base=CACHE_BASE};
        formatted=mbedtls_sha256((uint8_t *)&format,offsetof(disk_format_t,checksum),format.checksum,0)==0&&commit_header(0,&format,sizeof(format));
        disk_format_t verified;
        formatted=formatted&&read_at(0,&verified,sizeof(verified))&&!memcmp(&format,&verified,sizeof(format));
    }
    if(!formatted){cb_error("Outbox uninitialized; explicit blank-confirmed command required");return false;}
    unsigned count=0;
    for(int i=0;i<CB_SLOTS;i++){
        disk_record_t disk;uint32_t ack=0xffffffff;
        if(!read_at(record_offset(i),&disk,sizeof(disk))||!read_at(record_offset(i)+ACK_OFFSET,&ack,sizeof(ack))){cb_error("Outbox read failure");return false;}
        if(blank(&disk,sizeof(disk))||ack==0)continue;
        occupied[i]=true;count++;
        if(verify_record(&disk,i)){healthy[i]=true;records[i]=disk.record;}
        else cb_error("Incomplete/corrupt slot retained; not reported saved or uploaded");
    }
    cb_pending=count;cb_storage_ready=true;return true;
}
static int cb_storage_free_slots_locked(void){
    int free=0;
    for(int i=0;i<CB_SLOTS;i++)if(!occupied[i]&&!reserved[i])free++;
    return free+cb_card_free_slots_locked();
}
unsigned cb_storage_capacity_locked(void){
    unsigned total=cb_pending+cb_storage_free_slots_locked()+cb_card_reserved_locked();
    for(int i=0;i<CB_SLOTS;i++)if(reserved[i]&&!occupied[i])total++;
    return total;
}
int cb_storage_free_slots(void){
    if(!cb_storage_ready||xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return -1;
    int free=cb_storage_free_slots_locked();
    xSemaphoreGive(cb_fs_lock);return free;
}
#ifdef CB_BOARD_V3_NON_TOUCH
int cb_storage_pools_status_locked(cJSON *storage){
    cJSON *pools=cJSON_AddObjectToObject(storage,"recordingPools");
    int file_free=cb_card_audio_status_locked(pools);
    unsigned pending=0,reserved_count=0,free=0,unhealthy=0;
    for(int i=0;i<CB_SLOTS;i++){
        pending+=occupied[i];
        reserved_count+=reserved[i];
        free+=!occupied[i]&&!reserved[i];
        unhealthy+=occupied[i]&&!healthy[i];
    }
    cJSON *raw=cJSON_AddObjectToObject(pools,"internalRaw");
    const char *state=!cb_storage_ready?"media_unavailable":!free?"slots_exhausted":unhealthy?"records_need_recovery":"ready";
    cJSON_AddStringToObject(raw,"state",state);
    cJSON_AddNumberToObject(raw,"freeSlots",cb_storage_ready?free:0);
    cJSON_AddNumberToObject(raw,"pending",pending);
    cJSON_AddNumberToObject(raw,"reserved",reserved_count);
    return cb_storage_ready?(int)free+file_free:-1;
}
#endif
int cb_storage_reserve(void){
    /* Keep the fast raw write for an ordinary online take. Offline takes and
       a growing backlog share flash by actual length in the file pool. */
    if(cb_wifi_ready&&!cb_pending&&!cb_spi_card_ready()){
        int raw=cb_storage_reserve_internal();if(raw>=0)return raw;
    }
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);int slot=cb_card_reserve_locked();xSemaphoreGive(cb_fs_lock);
    return slot>=0?slot:cb_storage_reserve_internal();
}
#ifdef CB_BOARD_V3_NON_TOUCH
int cb_storage_reserve_short_internal(size_t minimum_bytes,size_t *max_bytes){
    if(!cb_storage_ready)return -1;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    int slot=cb_card_reserve_short_internal_locked(minimum_bytes,max_bytes);
    xSemaphoreGive(cb_fs_lock);
    return slot;
}
#endif
int cb_storage_reserve_internal(void){
    if(!cb_storage_ready)return -1;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);int slot=-1;
    for(int i=0;i<CB_SLOTS;i++)if(!occupied[i]&&!reserved[i]){reserved[i]=true;slot=i;break;}
    xSemaphoreGive(cb_fs_lock);return slot;
}
void cb_storage_cancel(int slot){
    if(slot>=CB_SLOTS){xSemaphoreTake(cb_fs_lock,portMAX_DELAY);cb_card_cancel_locked(slot);xSemaphoreGive(cb_fs_lock);return;}
    if(slot<0||slot>=CB_SLOTS)return;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);reserved[slot]=false;xSemaphoreGive(cb_fs_lock);
}
bool cb_storage_commit(int slot,const cb_record_t *r,const uint8_t *pcm){return cb_storage_commit_extra(slot,r,NULL,pcm);}
/* Do not reserve the raw-sector working frame on the file backend call path.
   Both persistence paths run on the same bounded audio-writer stack. */
static __attribute__((noinline)) bool commit_raw(int slot,const cb_record_t *r,const cb_record_extra_t *extra,const cb_frozen_reading_t *reading,const uint8_t *pcm){
    if(slot<0||slot>=CB_SLOTS||!r||!record_valid(r))return false;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    size_t base=record_offset(slot);
    size_t erase_bytes=((SECTOR+(size_t)r->bytes+SECTOR-1)/SECTOR)*SECTOR;
    /* Only a free reserved slot may be reclaimed. Old acknowledged audio after
       this recording's end remains unreachable: all reads and hashes use the
       newly committed byte count. Slot offsets and the persistent ABI stay put. */
    if(!reserved[slot]||occupied[slot]||erase_bytes>SLOT_BYTES){xSemaphoreGive(cb_fs_lock);return false;}
    bool ok=esp_partition_erase_range(partition,base,erase_bytes)==ESP_OK;
    uint8_t buffer[1024];
    for(size_t i=0;i<r->bytes&&ok;i+=sizeof(buffer)){
        size_t n=r->bytes-i;if(n>sizeof(buffer))n=sizeof(buffer);
        /* Flash cache may be disabled by a write; copy from PSRAM first. */
        memcpy(buffer,pcm+i,n);ok=write_at(base+SECTOR+i,buffer,n);
    }
    uint8_t hash[32];char actual[65];
    if(ok){ok=hash_region(base+SECTOR,r->bytes,hash);if(ok){hash_text(hash,actual);ok=!strcmp(actual,r->hash);}}
    if(ok&&reading){
        cb_reading_blob_t *blob=heap_caps_malloc(sizeof(*blob),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        disk_extra_v2_t metadata={.magic=EXTRA_V2_MAGIC,.extra=*extra},verified_extra;
        ok=blob&&cb_reading_blob_make(blob,r,reading)&&esp_partition_erase_range(partition,base+READING_OFFSET,((sizeof(*blob)+SECTOR-1)/SECTOR)*SECTOR)==ESP_OK;
        if(ok){memcpy(metadata.reading_hash,blob->checksum,32);
            for(size_t i=0;i<sizeof(*blob)&&ok;i+=sizeof(buffer)){size_t n=sizeof(*blob)-i;if(n>sizeof(buffer))n=sizeof(buffer);memcpy(buffer,(uint8_t *)blob+i,n);ok=write_at(base+READING_OFFSET+i,buffer,n);}
            ok=ok&&read_at(base+READING_OFFSET,blob,sizeof(*blob))&&cb_reading_blob_valid(blob,r,metadata.reading_hash);
        }
        free(blob);
        ok=ok&&mbedtls_sha256((uint8_t *)&metadata,offsetof(disk_extra_v2_t,checksum),metadata.checksum,0)==0&&commit_header(base+EXTRA_OFFSET,&metadata,sizeof(metadata))&&read_at(base+EXTRA_OFFSET,&verified_extra,sizeof(verified_extra))&&!memcmp(&metadata,&verified_extra,sizeof(metadata));
    }else if(ok&&extra){
        disk_extra_t metadata={.magic=EXTRA_MAGIC,.extra=*extra},verified_extra;
        ok=mbedtls_sha256((uint8_t *)&metadata,offsetof(disk_extra_t,checksum),metadata.checksum,0)==0&&
            commit_header(base+EXTRA_OFFSET,&metadata,sizeof(metadata))&&read_at(base+EXTRA_OFFSET,&verified_extra,sizeof(verified_extra))&&!memcmp(&metadata,&verified_extra,sizeof(metadata));
    }
    disk_record_t disk={.magic=REC_MAGIC,.version=1,.record=*r};
    if(ok)ok=mbedtls_sha256((uint8_t *)&disk,offsetof(disk_record_t,checksum),disk.checksum,0)==0&&commit_header(base,&disk,sizeof(disk));
    disk_record_t verified;
    if(ok)ok=read_at(base,&verified,sizeof(verified))&&!memcmp(&disk,&verified,sizeof(disk));
    if(ok){records[slot]=*r;occupied[slot]=healthy[slot]=true;cb_pending++;}
    else{
        /* A failed final write may have committed. Keep the slot reserved from
           reuse, and recover it by hash on the next boot. */
        if(!read_at(base,&verified,sizeof(verified))||!blank(&verified,sizeof(verified))){occupied[slot]=true;healthy[slot]=false;cb_pending++;}
    }
    reserved[slot]=false;xSemaphoreGive(cb_fs_lock);return ok;
}
/* Caller owns cb_fs_lock for the entire configuration transaction. */
/* Caller owns cb_fs_lock and excludes REC/network reconfiguration. */
bool cb_storage_transfer_snapshot_locked(cb_transfer_grant_t *g){
    if(!cb_storage_ready)return false;
    g->count=0;
    for(int i=0;i<CB_SLOTS;i++)if(occupied[i]){
        if(!healthy[i])return false;
        cb_transfer_entry_t *e=&g->entries[g->count++];
        strcpy(e->id,records[i].id);strcpy(e->hash,records[i].hash);strcpy(e->owner,records[i].owner);e->bytes=records[i].bytes;
    }
    return g->count+cb_card_pending_locked()==cb_pending&&cb_pending>0;
}
bool cb_storage_discard_pending_locked(void){
    if(!cb_storage_ready||cb_power_shutting_down())return false;
    for(int i=0;i<CB_SLOTS;i++)if(occupied[i]){
        uint32_t ack=0,readback=0xffffffff;
        if(!write_at(record_offset(i)+ACK_OFFSET,&ack,sizeof(ack))||
           !read_at(record_offset(i)+ACK_OFFSET,&readback,sizeof(readback))||readback!=0)return false;
        occupied[i]=healthy[i]=false;cb_pending--;
    }
    return cb_card_discard_locked()&&cb_pending==0;
}
bool cb_storage_owners_match_locked(const char *owner){
    if(!cb_storage_ready)return false;
    for(int i=0;i<CB_SLOTS;i++)if(occupied[i]&&(!healthy[i]||(records[i].owner[0]&&strcmp(records[i].owner,owner))))return false;
    return cb_card_owners_locked(owner);
}
bool cb_storage_peek_slot_locked(int slot,cb_record_t *r){
    if(slot<0||slot>=CB_STORAGE_SLOTS)return false;
    if(slot>=CB_SLOTS)return cb_card_peek_slot_locked(slot,r);
    if(!occupied[slot]||!healthy[slot])return false;
    *r=records[slot];return true;
}
bool cb_storage_peek_slot(int slot,cb_record_t *r){
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    bool ok=cb_storage_peek_slot_locked(slot,r);
    xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_storage_peek(int *slot,cb_record_t *r){
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);bool ok=false;
    static unsigned cursor;static bool card_turn;card_turn=!card_turn;
    if(card_turn&&cb_card_peek_locked(slot,r)){xSemaphoreGive(cb_fs_lock);return true;}
    for(unsigned n=0;n<CB_SLOTS;n++){unsigned i=(cursor+n)%CB_SLOTS;if(occupied[i]&&healthy[i]){*slot=(int)i;*r=records[i];cursor=(i+1)%CB_SLOTS;ok=true;break;}}
    if(!ok)ok=cb_card_peek_locked(slot,r);
    xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_storage_read(int slot,size_t offset,uint8_t *out,size_t count){
    if(slot>=CB_SLOTS){xSemaphoreTake(cb_fs_lock,portMAX_DELAY);bool ok=cb_card_read_locked(slot,offset,out,count);xSemaphoreGive(cb_fs_lock);return ok;}
    if(slot<0||slot>=CB_SLOTS)return false;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    bool ok=healthy[slot]&&offset<=records[slot].bytes&&count<=records[slot].bytes-offset&&read_at(record_offset(slot)+SECTOR+offset,out,count);
    xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_storage_retire_locked(int slot,const cb_record_t *record){
    if(slot<0||slot>=CB_STORAGE_SLOTS||cb_power_shutting_down())return false;
    if(slot>=CB_SLOTS)return cb_card_ack_locked(slot,record);
    if(!healthy[slot]||strcmp(records[slot].id,record->id))return false;
    uint32_t ack=0,readback=0xffffffff;
    if(!write_at(record_offset(slot)+ACK_OFFSET,&ack,sizeof(ack))||
       !read_at(record_offset(slot)+ACK_OFFSET,&readback,sizeof(readback))||readback!=0)return false;
    occupied[slot]=healthy[slot]=false;
    cb_pending--;
    return true;
}
bool cb_storage_ack(int slot,const cb_record_t *r,const cJSON *reply){
    const cJSON *id=cJSON_GetObjectItemCaseSensitive(reply,"id"),*status=cJSON_GetObjectItemCaseSensitive(reply,"status"),
        *bytes=cJSON_GetObjectItemCaseSensitive(reply,"bytes"),*hash=cJSON_GetObjectItemCaseSensitive(reply,"hash"),*message=cJSON_GetObjectItemCaseSensitive(reply,"messageId");
    if(!cJSON_IsNumber(bytes)||bytes->valuedouble!=(double)r->bytes||!cb_receipt_matches(r->id,r->bytes,r->hash,cJSON_GetStringValue(id),cJSON_GetStringValue(status),(size_t)bytes->valuedouble,cJSON_GetStringValue(hash),cJSON_GetStringValue(message)))return false;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    /* Receipt belongs to the receiver that is completing this upload. Use
       the stored capture metadata, before any rebind context rewrite. */
    char receiver_owner[65];(void)cb_network_owner(receiver_owner);
#endif
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    cb_record_t committed;cb_record_extra_t extra;
    if(cb_power_shutting_down()||!cb_storage_peek_slot_locked(slot,&committed)||strcmp(r->id,committed.id)||
       !cb_storage_extra_locked(slot,&extra)){
        xSemaphoreGive(cb_fs_lock);return false;
    }
    /* The verified receiver receipt protects the original independently of
       the local browse cache. A full or damaged cache cannot jam audio. */
    if(!cb_local_spark_before_ack_locked(&committed,&extra,receiver_owner,reply))
        puts("CB_SPARK verified recording saved; local browse cache unavailable");
#endif
    bool ok=cb_storage_retire_locked(slot,r);
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    if(ok){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(cb_selected==CB_LOCAL_SPARK_LIST||
           (cb_selected==CB_LOCAL_SPARK&&!strcmp(cb_local_spark_selection,r->id)))
            (void)cb_display_spark_result_locked(cb_selected,false);
        xSemaphoreGive(cb_lock);
    }
#endif
    xSemaphoreGive(cb_fs_lock);return ok;
}
static bool string_field(const cJSON *o,const char *key,char *out,size_t cap,bool nullable){
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(o,key);
    if(nullable&&(!v||cJSON_IsNull(v))){*out=0;return true;}
    const char *s=cJSON_GetStringValue(v);if(!s||strlen(s)>=cap)return false;
    memcpy(out,s,strlen(s)+1);return true;
}
static bool parse_page(const cJSON *j,cb_page_t *p){
    char kind[20];const cJSON *detail=cJSON_GetObjectItemCaseSensitive(j,"detailPage");
    if(!string_field(j,"id",p->id,sizeof(p->id),false)||!cb_id_valid(p->id)||
       !string_field(j,"threadId",p->thread_id,sizeof(p->thread_id),true)||
       !string_field(j,"messageId",p->message_id,sizeof(p->message_id),true)||
       !string_field(j,"page",kind,sizeof(kind),false)||!cJSON_IsNumber(detail)||
       detail->valuedouble!=detail->valueint||detail->valueint < -1||detail->valueint>1024)return false;
    if((p->thread_id[0]&&!cb_id_valid(p->thread_id))||(p->message_id[0]&&!cb_id_valid(p->message_id)))return false;
    p->page=!strcmp(kind,"home")?CB_HOME:!strcmp(kind,"inspiration")?CB_INSPIRATION:!strcmp(kind,"thinking")?CB_THINKING:!strcmp(kind,"custom1")?CB_CUSTOM1:!strcmp(kind,"custom2")?CB_CUSTOM2:!strcmp(kind,"custom3")?CB_CUSTOM3:!strcmp(kind,"custom4")?CB_CUSTOM4:!strcmp(kind,"ai")?CB_AI:!strcmp(kind,"oc")?CB_OC:99;p->detail=detail->valueint;
    if(p->page>CB_OC||(p->detail>=0&&!p->thread_id[0]))return false;
    const cJSON *roaming=cJSON_GetObjectItemCaseSensitive(j,"roaming");
    if(roaming&&!cJSON_IsBool(roaming))return false;
    if(cJSON_IsTrue(roaming)!=(strncmp(p->id,"r-",2)==0))return false;
    if(cJSON_IsTrue(roaming)&&(p->page==CB_HOME||!p->thread_id[0]||p->detail!=-1))return false;
    const cJSON *organization=cJSON_GetObjectItemCaseSensitive(j,"organizationVersion");
    if(organization&&(!cJSON_IsNumber(organization)||organization->valuedouble<0||organization->valuedouble>UINT32_MAX||organization->valuedouble!=(uint32_t)organization->valuedouble))return false;
    p->organization_version=organization?(uint32_t)organization->valuedouble:0;
    const cJSON *appearance=cJSON_GetObjectItemCaseSensitive(j,"appearance");
    p->appearance=0;
    if(appearance&&!cJSON_IsNull(appearance)){
        const char *role=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(appearance,"role")),*layout=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(appearance,"layout"));
        const cJSON *percent=cJSON_GetObjectItemCaseSensitive(appearance,"showBatteryPercent");
        if(p->page!=CB_HOME||p->thread_id[0]||p->message_id[0]||p->detail!=-1||cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(appearance,"version"))!=1||!role||!layout||!cJSON_IsBool(percent)||(strcmp(role,"home")&&strcmp(role,"standby"))||(strcmp(layout,"clock")&&strcmp(layout,"image")))return false;
        p->appearance=(!strcmp(layout,"clock")?CB_THEME_CLOCK:CB_THEME_IMAGE)|(cJSON_IsTrue(percent)?CB_THEME_PERCENT:0)|(!strcmp(role,"standby")?CB_THEME_COVER:0);
    }
    const cJSON *task=cJSON_GetObjectItemCaseSensitive(j,"taskFocus");
    if(task&&!cJSON_IsNull(task)){
        const char *task_id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(task,"taskId"));
        const char *status=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(task,"status"));
        const cJSON *version=cJSON_GetObjectItemCaseSensitive(task,"version");
        if(!task_id||!cb_id_valid(task_id)||!status||!cJSON_IsNumber(version)||version->valuedouble<1||version->valuedouble>UINT32_MAX||version->valuedouble!=(uint32_t)version->valuedouble||p->page==CB_HOME||!p->thread_id[0]||p->appearance||(strcmp(status,"idle")&&strcmp(status,"running")&&strcmp(status,"break_running")&&strcmp(status,"break_paused")&&strcmp(status,"focus_complete")&&strcmp(status,"break_complete")&&strcmp(status,"paused")&&strcmp(status,"completed")))return false;
        p->appearance=CB_TASK|(!strcmp(status,"running")||!strcmp(status,"break_running")?CB_TASK_RUNNING:0)|(!strcmp(status,"completed")?CB_TASK_COMPLETED:0)|(!strcmp(status,"break_running")||!strcmp(status,"break_paused")?CB_TASK_BREAK:0);
    }
    if(!cb_context_parse(cJSON_GetObjectItemCaseSensitive(j,"context"),&p->context))return false;
    if((p->appearance&CB_TASK)&&strcmp(p->context.kind,"inspiration"))return false;
    return strcmp(p->context.kind,"reply")||!strcmp(p->context.thread_id,p->thread_id);
}
static bool parse_sections(const cJSON *manifest,cb_bundle_t *bundle){
    const cJSON *items=cJSON_GetObjectItemCaseSensitive(manifest,"sections");
    if(!items)return true;
    if(!cJSON_IsArray(items)||cJSON_GetArraySize(items)!=4)return false;
    unsigned seen=0,count=0,layout=CB_SECTIONS_CACHE;
    for(unsigned i=0;i<4;i++){
        const cJSON *item=cJSON_GetArrayItem(items,(int)i);
        const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"id"));
        const char *name=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"name"));
        const cJSON *enabled=cJSON_GetObjectItemCaseSensitive(item,"enabled");
        if(!id||!name||!*name||strlen(name)>48||!cJSON_IsBool(enabled))return false;
        unsigned kind=!strcmp(id,"inspiration")?CB_INSPIRATION:!strcmp(id,"thinking")?CB_THINKING:
            !strcmp(id,"ai")?CB_AI:!strcmp(id,"oc")?CB_OC:!strcmp(id,"custom1")?CB_CUSTOM1:CB_HOME;
        if(!kind||(seen&(1u<<kind)))return false;
        seen|=1u<<kind;
        if(cJSON_IsTrue(enabled)){
            bool has_list=false;
            for(unsigned n=0;n<bundle->count;n++)
                if(bundle->pages[n].page==kind&&bundle->pages[n].detail<0)has_list=true;
            if(!has_list)return false;
            layout|=kind<<(4*count++);
        }
    }
    const unsigned standard=(1u<<CB_INSPIRATION)|(1u<<CB_THINKING)|(1u<<CB_AI);
    if(!count||(seen!=(standard|(1u<<CB_OC))&&seen!=(standard|(1u<<CB_CUSTOM1))))return false;
    bundle->version=layout;return true;
}
static bool header_valid(const disk_bundle_t *h){
    if(!cb_ui_revision_matches(h->bundle.revision)||h->bundle.magic!=CACHE_MAGIC||(h->bundle.version!=1&&!cb_has_sections(&h->bundle))||!h->bundle.count||h->bundle.count>CB_MAX_PAGES||
       !memchr(h->bundle.revision,0,sizeof(h->bundle.revision))||!memchr(h->bundle.home_id,0,CB_ID))return false;
    for(unsigned i=0;i<h->bundle.count;i++){
        const cb_page_t *p=&h->bundle.pages[i];
        if(!memchr(p->id,0,CB_ID)||!cb_id_valid(p->id)||!memchr(p->thread_id,0,CB_ID)||!memchr(p->message_id,0,CB_ID)||
           p->page>CB_OC||p->detail < -1||p->detail>1024||!cb_context_valid(&p->context))return false;
    }
    int home=cb_page_find(&h->bundle,h->bundle.home_id);unsigned covers=0;
    for(unsigned i=0;i<h->bundle.count;i++){
        const cb_page_t *p=&h->bundle.pages[i];
        if(p->appearance&CB_TASK){
            if((p->appearance&~(CB_TASK|CB_TASK_RUNNING|CB_TASK_COMPLETED|CB_TASK_BREAK))||((p->appearance&CB_TASK_RUNNING)&&(p->appearance&CB_TASK_COMPLETED))||p->page==CB_HOME||!p->thread_id[0]||strcmp(p->context.kind,"inspiration"))return false;
        }else{
            if(p->appearance&CB_THEME_COVER)covers++;
            if(p->appearance&&(p->page!=CB_HOME||p->thread_id[0]||p->message_id[0]||p->detail!=-1||(p->appearance&3)==0||(p->appearance&3)==3||(p->appearance&0xf0)))return false;
        }
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!strcmp(h->bundle.home_id,CB_NATIVE_HOME_FRAME_ID))
        return covers==0&&cb_native_home_valid(&h->bundle);
#endif
    return home>=0&&!(h->bundle.pages[home].appearance&CB_THEME_COVER)&&covers<=1;
}
/* One complete base64 quartet per slice; only the final slice may contain
 * padding. Keep the existing exact-size CTF2 wire format and library validation.
 * Blocking for one tick (not taskYIELD) lets the idle task run under the network
 * worker's priority. REC/shutdown can cancel before any cache commit point. */
static bool decode_frame(const char *encoded,uint8_t *frame){
    const size_t wire_size=((CB_FRAME_WIRE_BYTES+2)/3)*4;
    if(!encoded||strlen(encoded)!=wire_size)return false;
    size_t decoded=0;
    for(size_t pos=0;pos<wire_size;){
        if(cb_power_shutting_down()||cb_record_active)return false;
        size_t n=wire_size-pos;if(n>4096)n=4096;
        size_t length=0,expected=pos+n<wire_size?(n/4)*3:CB_FRAME_WIRE_BYTES-decoded;
        if(mbedtls_base64_decode(frame+decoded,CB_FRAME_WIRE_BYTES-decoded,&length,
             (const unsigned char *)encoded+pos,n)!=0||length!=expected)return false;
        decoded+=length;pos+=n;vTaskDelay(1);
    }
    return !cb_power_shutting_down()&&!cb_record_active&&decoded==CB_FRAME_WIRE_BYTES&&!memcmp(frame,"CTF2",4);
}
typedef struct {uint8_t *data;size_t bytes;} staged_frame_t;
/* Count/value RLE keeps text frames small while retaining exact raw pixels for
   busy images. A failed allocation leaves the previous flash cache intact. */
static size_t frame_rle(const uint8_t *pixels,uint8_t *out){
    size_t bytes=0;
    for(size_t offset=0;offset<CB_FRAME_BYTES;){
        unsigned count=1;uint8_t value=pixels[offset];
        while(count<255&&offset+count<CB_FRAME_BYTES&&pixels[offset+count]==value)count++;
        if(out){out[bytes]=(uint8_t)count;out[bytes+1]=value;}
        bytes+=2;
        if(bytes>=CB_FRAME_BYTES)return CB_FRAME_BYTES;
        offset+=count;
    }
    return bytes;
}
static bool stage_frame(staged_frame_t *entry,const uint8_t *pixels){
    entry->bytes=frame_rle(pixels,NULL);
    entry->data=heap_caps_malloc(entry->bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!entry->data)return false;
    if(entry->bytes==CB_FRAME_BYTES)memcpy(entry->data,pixels,CB_FRAME_BYTES);
    else frame_rle(pixels,entry->data);
    return true;
}
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
static int reconcile_local_spark_locked(const cJSON *root,const cb_bundle_t *bundle,char selected[CB_ID]){
    char owner[65];cb_settings_record_owner(owner);
    selected[0]=0;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(cb_selected==CB_LOCAL_SPARK||cb_selected==CB_LOCAL_SPARK_LIST)strcpy(selected,cb_local_spark_selection);
    xSemaphoreGive(cb_lock);
    return cb_local_spark_reconcile_locked(owner,root,bundle,selected);
}
static void select_reconciled_spark_locked(int index,const char *selected,bool cache_changed){
    bool exact=index>=0&&!strcmp(selected,cb_local_spark_selection);
    if(cb_selected==CB_LOCAL_SPARK&&exact){
        cb_selected=index;cb_display_requested=index;
    }else if(cb_selected==CB_LOCAL_SPARK_LIST&&(exact||cache_changed)){
        /* Synchronization refreshes the local list at its existing cursor. */
        cb_display_requested=CB_LOCAL_SPARK_LIST;
    }
}
void cb_bundle_reconcile_local_sparks(const cJSON *root){
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
    /* A repeat manifest may arrive after an ACK or a reboot between the cache
       commit and bridge reconciliation. Require the same verified cache pixels. */
    const cJSON *pages=cJSON_GetObjectItemCaseSensitive(root,"pages");
    const char *revision=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root,"revision"));
    bool same=!cb_power_shutting_down()&&!cb_record_active&&!cb_audio_unsaved&&cache_slot>=0&&cache_meta_storage&&
        revision&&!strcmp(revision,cache_meta.bundle.revision)&&cJSON_IsArray(pages)&&
        cJSON_GetArraySize(pages)==(int)cache_meta.bundle.count;
    for(unsigned i=0;same&&i<cache_meta.bundle.count;i++){
        const cJSON *item=cJSON_GetArrayItem(pages,(int)i);
        const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"id"));
        const char *sha256=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"sha256"));
        char cached_sha256[65];hash_text(cache_meta.hashes[i],cached_sha256);
        same=id&&sha256&&!strcmp(id,cache_meta.bundle.pages[i].id)&&!strcmp(sha256,cached_sha256);
    }
    if(same){
        char selected[CB_ID];int index=reconcile_local_spark_locked(root,&cache_meta.bundle,selected);
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        select_reconciled_spark_locked(index,selected,false);
        xSemaphoreGive(cb_lock);
    }
    xSemaphoreGive(cb_fs_lock);
}
#endif
static bool bundle_install(const cJSON *root){
    install_stage="validate";install_page=0;
    const cJSON *manifest=cJSON_GetObjectItemCaseSensitive(root,"manifest"),*pages=cJSON_GetObjectItemCaseSensitive(root,"pages");
    const char *schema=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(manifest,"schema")),*profile=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root,"displayProfile"));
    const char *locale=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(manifest,"uiLocale"));
    if(strcmp(locale?locale:"zh-CN",CB_UI_LOCALE))return false;
    int count=cJSON_GetArraySize(pages);
    if(!schema||strcmp(schema,"continue-board-v1")||!profile||strcmp(profile,CB_PROFILE)||!cJSON_IsArray(pages)||count<1||count>CB_MAX_PAGES||!cb_storage_ready)return false;
    install_stage="allocate";
    if(!cache_meta_ready())return false;
    disk_bundle_t *next=calloc(1,sizeof(*next));uint8_t *frame=malloc(CB_FRAME_WIRE_BYTES);
    uint8_t *sector=heap_caps_malloc(CB_CACHE_SECTOR_BYTES,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(!next||!frame||!sector){free(next);free(frame);free(sector);return false;}
    install_stage="metadata";
    next->bundle.magic=CACHE_MAGIC;next->bundle.version=1;next->bundle.count=count;next->generation=cache_generation+1;
    bool ok=string_field(root,"revision",next->bundle.revision,sizeof(next->bundle.revision),false)&&next->bundle.revision[0]&&
        string_field(manifest,"homeFrameId",next->bundle.home_id,CB_ID,false);
    for(int i=0;i<count&&ok;i++){ok=parse_page(cJSON_GetArrayItem(pages,i),&next->bundle.pages[i]);for(int k=0;k<i&&ok;k++)if(!strcmp(next->bundle.pages[i].id,next->bundle.pages[k].id))ok=false;}
    ok=ok&&parse_sections(manifest,&next->bundle)&&header_valid(next);
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    if(cb_power_shutting_down()||cb_record_active||cb_display_busy)ok=false;
    int destination=cache_banks==2&&cache_slot==0?1:0;size_t base=cache_offset(destination);
    bool staging=cache_banks==1&&cache_slot>=0;
    staged_frame_t staged[CB_MAX_PAGES]={0};
    bool replacing=false;
    /* Invalidate the inactive generation first. Reuse identical sectors; a
       one-line transcript must not rewrite every unrelated page. The active
       generation is untouched and all frame hashes are still rechecked. */
    if(ok&&!staging){install_stage="invalidate";ok=cache_erase(NULL,base,SECTOR);}
    for(int i=0;i<count&&ok;i++){
        install_page=i+1;install_stage="fetch";
        if(cb_power_shutting_down()||cb_record_active){ok=false;break;}
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        /* The live generation is still intact during staging. Let a new
           local page request take the filesystem before writing anything. */
        if(staging&&cb_display_page_pending()){ok=false;break;}
#endif
        const char *encoded=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(pages,i),"frame"));
        const char *expected=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(pages,i),"sha256"));
        const size_t target_offset=base+sizeof(*next)+(size_t)i*CB_FRAME_BYTES;
        /* Keep verified pixels in place, including prefixes from an interrupted
           cold install. Matching pages need neither staging nor another write. */
        if(cb_hash_valid(expected)&&read_at(target_offset,frame+8,CB_FRAME_BYTES)){
            uint8_t *digest=next->hashes[i];
            if(mbedtls_sha256(frame+8,CB_FRAME_BYTES,digest,0)==0){
                char actual[65];hash_text(digest,actual);
                if(!strcmp(actual,expected))continue;
            }
        }
        bool reused=false;
        if(!encoded&&cb_hash_valid(expected)&&cache_slot>=0){
            for(unsigned k=0;k<cache_meta.bundle.count;k++){
                char hash[65];hash_text(cache_meta.hashes[k],hash);
                if(!strcmp(hash,expected)){memcpy(frame,"CTF2",4);memset(frame+4,0,4);reused=cb_frame_read((int)k,frame+8);break;}
            }
        }
        if(reused)ok=true;
        else if(encoded)ok=decode_frame(encoded,frame);
        else{
            xSemaphoreGive(cb_fs_lock);
            ok=cb_network_frame(expected,frame);
            xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
        }
        ok=ok&&!cb_power_shutting_down()&&!cb_record_active;
        if(ok){install_stage="frame_hash";ok=mbedtls_sha256(frame+8,CB_FRAME_BYTES,next->hashes[i],0)==0;}
        if(ok&&expected){char hash[65];hash_text(next->hashes[i],hash);ok=!strcmp(hash,expected);}
        if(ok&&staging){install_stage="stage_frame";ok=stage_frame(&staged[i],frame+8);}
        else if(ok){install_stage="frame_write";ok=cb_cache_update(&cache_io,target_offset,frame+8,CB_FRAME_BYTES,sector);}
    }
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
    if(ok&&staging&&cb_display_page_pending())ok=false;
#endif
    if(ok&&staging){
        replacing=true;install_stage="invalidate";ok=cache_erase(NULL,base,SECTOR);
        for(int i=0;i<count&&ok;i++){
            if(!staged[i].data)continue;
            install_page=i+1;install_stage="frame_write";
            const uint8_t *pixels=staged[i].data;
            if(staged[i].bytes!=CB_FRAME_BYTES){
                ok=cb_bitmap_rle(frame+8,CB_FRAME_BYTES,pixels,staged[i].bytes);
                pixels=frame+8;
            }
            if(ok)ok=cb_cache_update(&cache_io,base+sizeof(*next)+(size_t)i*CB_FRAME_BYTES,pixels,CB_FRAME_BYTES,sector);
        }
    }
    if(ok){install_stage="header_hash";ok=mbedtls_sha256((uint8_t *)next,offsetof(disk_bundle_t,checksum),next->checksum,0)==0;}
    /* Scratch is internal RAM even when header/frame is in PSRAM. Keep the
       erased magic until all body bytes and hashes have been committed. */
    if(ok){install_stage="header_write";ok=cb_cache_update(&cache_io,base+4,(uint8_t *)next+4,sizeof(*next)-4,sector);}
    /* Shared boundary sectors can be rewritten by a later page/header. Verify
       every final frame after all writes, before making the generation valid. */
    for(int i=0;i<count&&ok;i++){
        install_stage="frame_readback";install_page=i+1;
        uint8_t verified[32];
        ok=!cb_power_shutting_down()&&!cb_record_active&&
            hash_region(base+sizeof(*next)+(size_t)i*CB_FRAME_BYTES,CB_FRAME_BYTES,verified)&&!memcmp(verified,next->hashes[i],32);
    }
    if(ok&&!cb_power_shutting_down()&&!cb_record_active){install_stage="commit";uint32_t magic=CACHE_MAGIC;ok=write_at(base,&magic,sizeof(magic));}else ok=false;
    if(ok){install_stage="header_readback";uint8_t actual[32],stored[32];ok=hash_region(base,offsetof(disk_bundle_t,checksum),actual)&&
        read_at(base+offsetof(disk_bundle_t,checksum),stored,sizeof(stored))&&!memcmp(actual,next->checksum,32)&&!memcmp(stored,next->checksum,32);}
    if(ok){
        install_stage="complete";
        cache_meta=*next;cache_generation=next->generation;cache_slot=destination;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        char selected_spark[CB_ID];int resolved_spark=reconcile_local_spark_locked(root,&next->bundle,selected_spark);
#endif
        xSemaphoreTake(cb_lock,portMAX_DELAY);char selected[CB_ID]={0};cb_page_kind_t previous=cb_builtin_kind(cb_selected);
        if(cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count){strcpy(selected,cb_bundle.pages[cb_selected].id);previous=cb_bundle.pages[cb_selected].page;}
        /* Keep the top of the Sparks list at the top on refresh. A reader who
           selected a different card keeps that card's stable identity. */
        bool at_first_spark=false;
        for(unsigned i=0;i<cb_bundle.count;i++){
            if(cb_bundle.pages[i].page==CB_INSPIRATION&&cb_bundle.pages[i].detail<0){at_first_spark=(int)i==cb_selected;break;}
        }
        cb_bundle=next->bundle;
        if(!strcmp(cb_last_error,"Page bundle rejected or cache commit failed"))cb_last_error[0]=0;
        if(!strcmp(cb_notice,"SAVED ON DEVICE")||!strcmp(cb_notice,"RECEIVED BY COMPUTER")||!strcmp(cb_notice,"MANAGE DONE")||!strcmp(cb_notice,"CREATE QUEUED"))cb_notice[0]=0;
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
        if(cb_selected==CB_LOCAL_SPARK||cb_selected==CB_LOCAL_SPARK_LIST)
            select_reconciled_spark_locked(resolved_spark,selected_spark,true);
        else if(cb_selected==CB_BUILTIN_EXPLORE&&cb_workspace_explore(cb_workspace_layout(&cb_bundle)))
            cb_display_requested=cb_selected;
        else
#endif
        {
            int index=cb_record_ui_bind_results_locked(root,&cb_bundle);
            if(index<0&&!cb_host_workflow)index=cb_record_ui_bind_locked(&cb_bundle);
            if(index<0&&!at_first_spark)index=cb_page_find(&cb_bundle,selected);
            if(index<0)for(unsigned i=0;i<cb_bundle.count;i++)if(cb_bundle.pages[i].page==previous&&cb_bundle.pages[i].detail<0){index=(int)i;break;}
            if(index<0)index=cb_bundle_home(&cb_bundle);
            if(cb_selected!=CB_READING){cb_selected=index;cb_display_requested=index;}
        }
        xSemaphoreGive(cb_lock);
    }
    if(!ok&&replacing){
        cache_slot=-1;
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        cb_bundle.count=0;cb_bundle.revision[0]=0;
        if(cb_selected>=0)cb_display_requested=cb_selected=CB_BUILTIN_HOME;
        xSemaphoreGive(cb_lock);
    }
    xSemaphoreGive(cb_fs_lock);
    for(int i=0;i<count;i++)free(staged[i].data);
    free(sector);free(frame);free(next);return ok;
}
bool cb_bundle_load(void){
    if(!cb_storage_ready||!cache_meta_ready())return false;
    disk_bundle_t *candidate=heap_caps_malloc(sizeof(*candidate),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!candidate)return false;bool loaded=false;
    for(unsigned slot=0;slot<cache_banks;slot++){
        uint8_t hash[32];size_t base=cache_offset(slot);
        bool ok=read_at(base,candidate,sizeof(*candidate))&&header_valid(candidate)&&
            mbedtls_sha256((uint8_t *)candidate,offsetof(disk_bundle_t,checksum),hash,0)==0&&!memcmp(hash,candidate->checksum,32);
        for(unsigned i=0;ok&&i<candidate->bundle.count;i++)ok=hash_region(base+sizeof(*candidate)+(size_t)i*CB_FRAME_BYTES,CB_FRAME_BYTES,hash)&&!memcmp(hash,candidate->hashes[i],32);
        if(ok&&(!loaded||candidate->generation>cache_generation)){loaded=true;cache_generation=candidate->generation;cache_slot=slot;cache_meta=*candidate;cb_bundle=candidate->bundle;}
    }
    free(candidate);if(loaded){cb_selected=cb_bundle_home(&cb_bundle);cb_display_requested=cb_selected;}return loaded;
}
/* Display caller owns cb_fs_lock through metadata snapshot and frame copy. */
bool cb_cache_legacy_tabs_locked(void){
    if(cache_slot<0||cb_has_sections(&cb_bundle))return false;
    for(unsigned i=0;i<cb_bundle.count;i++)if(cb_bundle.pages[i].page==CB_OC&&cb_bundle.pages[i].detail<0)return false;
    return cb_bundle.count>0;
}
bool cb_frame_read(int index,uint8_t *frame){
    bool ok=cache_slot>=0&&cache_meta_storage&&index>=0&&(unsigned)index<cache_meta.bundle.count;uint8_t hash[32];
    if(ok)ok=read_at(cache_offset(cache_slot)+sizeof(cache_meta)+(size_t)index*CB_FRAME_BYTES,frame,CB_FRAME_BYTES)&&
        mbedtls_sha256(frame,CB_FRAME_BYTES,hash,0)==0&&!memcmp(hash,cache_meta.hashes[index],32);
    return ok;
}
static bool extra_locked(int slot,cb_record_extra_t *extra,uint8_t reading_hash[32]){
    memset(extra,0,sizeof(*extra));memset(reading_hash,0,32);
    if(slot<0||slot>=CB_SLOTS||!healthy[slot])return false;
    disk_extra_v2_t disk;uint8_t hash[32];
    if(!read_at(record_offset(slot)+EXTRA_OFFSET,&disk,sizeof(disk)))return false;
    if(blank(&disk,sizeof(disk_extra_t)))return true;
    bool valid=false;
    if(disk.magic==EXTRA_MAGIC){disk_extra_t *v1=(disk_extra_t *)&disk;valid=mbedtls_sha256((uint8_t *)v1,offsetof(disk_extra_t,checksum),hash,0)==0&&!memcmp(hash,v1->checksum,32);}
    else if(disk.magic==EXTRA_V2_MAGIC){valid=mbedtls_sha256((uint8_t *)&disk,offsetof(disk_extra_v2_t,checksum),hash,0)==0&&!memcmp(hash,disk.checksum,32);if(valid){uint8_t zero[32]={0};valid=memcmp(disk.reading_hash,zero,32)!=0;if(valid)memcpy(reading_hash,disk.reading_hash,32);}}
    if(valid&&memchr(disk.extra.session_id,0,CB_ID)&&memchr(disk.extra.book_id,0,CB_ID)&&memchr(disk.extra.book_version,0,65)){*extra=disk.extra;return true;}return false;
}
bool cb_storage_extra_locked(int slot,cb_record_extra_t *extra){
    memset(extra,0,sizeof(*extra));uint8_t hash[32];
    return slot>=CB_SLOTS?cb_card_extra_locked(slot,extra):extra_locked(slot,extra,hash);
}
bool cb_storage_extra(int slot,cb_record_extra_t *extra){
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    bool ok=cb_storage_extra_locked(slot,extra);
    xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_storage_reading(int slot,cb_frozen_reading_t *out){
    memset(out,0,sizeof(*out));xSemaphoreTake(cb_fs_lock,portMAX_DELAY);bool ok=false;
    if(slot>=CB_SLOTS)ok=cb_card_reading_locked(slot,out);
    else{cb_record_extra_t extra;uint8_t hash[32],zero[32]={0};ok=extra_locked(slot,&extra,hash);
        if(ok&&memcmp(hash,zero,32)){cb_reading_blob_t *blob=heap_caps_malloc(sizeof(*blob),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            ok=blob&&read_at(record_offset(slot)+READING_OFFSET,blob,sizeof(*blob))&&cb_reading_blob_valid(blob,&records[slot],hash)&&!strcmp(blob->reading.book_id,extra.book_id)&&!strcmp(blob->reading.book_version,extra.book_version)&&blob->reading.page==extra.book_page;
            if(ok)*out=blob->reading;
            free(blob);
        }
    }
    xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_storage_commit_extra(int slot,const cb_record_t *record,const cb_record_extra_t *extra,const uint8_t *pcm){return cb_storage_commit_reading(slot,record,extra,NULL,pcm);}
bool cb_storage_commit_reading(int slot,const cb_record_t *record,const cb_record_extra_t *extra,const cb_frozen_reading_t *reading,const uint8_t *pcm){
    static const cb_record_extra_t empty={0};
    if(!record||!pcm)return false;
    if(reading&&(!extra||!cb_reading_valid(reading)||strcmp(reading->book_id,extra->book_id)||strcmp(reading->book_version,extra->book_version)||reading->page!=extra->book_page))return false;
    cb_pm_work_begin();
    bool ok;
    if(slot>=CB_SLOTS){
        xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
        ok=cb_card_commit_reading_locked(slot,record,extra?extra:&empty,reading,pcm);
        xSemaphoreGive(cb_fs_lock);
    }else ok=commit_raw(slot,record,extra,reading,pcm);
    cb_pm_work_end();return ok;
}
bool cb_bundle_install(const cJSON *root){
    cb_pm_work_begin();
    install_active=true;
    bool ok=bundle_install(root);
    install_active=false;
    cb_pm_work_end();
    return ok;
}
