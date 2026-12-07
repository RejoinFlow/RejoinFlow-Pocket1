#include "local_sparks_storage.h"
#include "zhihu_explore.h"
#include "media.h"
#include "esp_heap_caps.h"
#include "mbedtls/sha256.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "mbedtls/base64.h"
#ifdef ESP_PLATFORM
#include "live_pcm.h"
#endif
#endif
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SPARK_MAGIC = 0x31505343, SPARK_FORMAT = 1, SPARK_BRIDGE_LIMIT = CB_STORAGE_SLOTS, SPARK_DIGEST_BYTES = 32 };
static const char spark_path[] = "recordings/local-sparks.bin";

typedef struct {
    cb_local_spark_t view;
    char owner[65];
    uint8_t resolved;
} bridge_entry_t;
typedef struct {
    uint32_t magic, version, count;
    bridge_entry_t entry[SPARK_BRIDGE_LIMIT];
    uint8_t max_digest[SPARK_DIGEST_BYTES];
} bridge_t;

/* The bridge contains only identifiers/timestamps, never trusted display data
   or an additional copy of the audio. It uses PSRAM and one atomic LFS file. */
static bridge_t *bridge;
static bool bridge_loaded;
#ifdef CB_BOARD_V3_NON_TOUCH
static uint8_t result_visibility[SPARK_BRIDGE_LIMIT];
/* Zero means no verified list/detail pair. Other values are the detail page index plus one. */
static uint8_t checked_cache_pages[SPARK_BRIDGE_LIMIT];
_Static_assert(CB_MAX_PAGES<=UINT8_MAX,"Spark detail index must fit in the cache");
static char checked_cache_owner[65],checked_cache_revision[CB_REVISION];
#endif

static bool id_or_empty(const char id[CB_ID]){
    return memchr(id,0,CB_ID)&&(!id[0]||cb_id_valid(id));
}
static size_t payload_bytes(unsigned count){return offsetof(bridge_t,entry)+count*sizeof(bridge_entry_t);}
static size_t wire_bytes(unsigned count){return payload_bytes(count)+SPARK_DIGEST_BYTES;}
static bool valid_bridge(const bridge_t *data,size_t bytes){
    uint8_t digest[SPARK_DIGEST_BYTES];
    const uint8_t *raw=(const uint8_t *)data;
    if(data->magic!=SPARK_MAGIC||data->version!=SPARK_FORMAT||data->count>SPARK_BRIDGE_LIMIT||
       bytes!=wire_bytes(data->count)||mbedtls_sha256(raw,payload_bytes(data->count),digest,0)||
       memcmp(raw+payload_bytes(data->count),digest,sizeof(digest)))return false;
    for(unsigned i=0;i<data->count;i++){
        const bridge_entry_t *entry=&data->entry[i];const cb_local_spark_t *row=&entry->view;
        if(!id_or_empty(row->recording_id)||!row->recording_id[0]||
           !id_or_empty(row->message_id)||!row->message_id[0]||!id_or_empty(row->thread_id)||
           !memchr(row->created_at,0,sizeof(row->created_at))||
           !memchr(entry->owner,0,sizeof(entry->owner))||(entry->owner[0]&&!cb_hash_valid(entry->owner))||
           entry->resolved>1||(entry->resolved&&!row->thread_id[0]))return false;
    }
    return true;
}
static bridge_t *load_bridge(void){
    if(bridge_loaded)return bridge;
    if(!cb_media_ready(CB_MEDIA_INTERNAL))return NULL;
    if(!bridge)bridge=heap_caps_calloc(1,sizeof(*bridge),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!bridge)return NULL;
    int64_t bytes=cb_media_size_locked(CB_MEDIA_INTERNAL,spark_path);
    if(bytes<0){
        memset(bridge,0,sizeof(*bridge));bridge->magic=SPARK_MAGIC;bridge->version=SPARK_FORMAT;
    }else if(bytes<(int64_t)wire_bytes(0)||bytes>(int64_t)wire_bytes(SPARK_BRIDGE_LIMIT)||
             !cb_media_read_locked(CB_MEDIA_INTERNAL,spark_path,0,bridge,(size_t)bytes)||
             !valid_bridge(bridge,(size_t)bytes))return NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
    memset(result_visibility,0,sizeof(result_visibility));
    checked_cache_revision[0]=0;
#endif
    bridge_loaded=true;
    return bridge;
}
static bool persist_bridge(bridge_t *next){
    uint8_t *raw=(uint8_t *)next;size_t payload=payload_bytes(next->count),bytes=wire_bytes(next->count);
    if(mbedtls_sha256(raw,payload,raw+payload,0)||
       !cb_media_atomic_locked(CB_MEDIA_INTERNAL,spark_path,next,bytes))return false;
    /* The previous in-memory view is unusable if the atomic rename succeeded
       and this readback failed. Reload the committed file on the next call. */
    bridge_loaded=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    memset(result_visibility,0,sizeof(result_visibility));
    checked_cache_revision[0]=0;
#endif
    if(!cb_media_read_locked(CB_MEDIA_INTERNAL,spark_path,0,bridge,bytes)||memcmp(next,bridge,bytes))return false;
    bridge_loaded=true;
    return true;
}
static bridge_t *working_copy(const bridge_t *current){
    bridge_t *copy=heap_caps_malloc(sizeof(*copy),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(copy)memcpy(copy,current,payload_bytes(current->count));
    return copy;
}
static int bridge_index(const bridge_t *data,const char *owner,const char *id){
    if(data)for(unsigned i=0;i<data->count;i++)if(!strcmp(owner,data->entry[i].owner)&&
            !strcmp(id,data->entry[i].view.recording_id))return (int)i;
    return -1;
}
#ifdef CB_BOARD_V3_NON_TOUCH
enum {
    SPARK_RESULT_LIMIT=12, SPARK_RESULT_RETRY_MS=15000, SPARK_DEFERRED_RETRY_MS=4000, SPARK_TERMINAL_REFRESH_MS=120000,
    SPARK_MISSING_PREVIEW_RETRIES=2,
    SPARK_RESULT_MAGIC=0x31525343, SPARK_RESULT_FORMAT=1, SPARK_RESULT_PATH=184,
    SPARK_TITLE_BYTES=CB_SPARK_TITLE_ROW_BYTES*CB_SPARK_TITLE_HEIGHT,
    SPARK_EXCERPT_BYTES=CB_SPARK_TITLE_ROW_BYTES*CB_SPARK_EXCERPT_HEIGHT,
    SPARK_HAS_TITLE=1, SPARK_HAS_EXCERPT=2, SPARK_LOCAL_RESERVE=128*1024,
    SPARK_VISIBLE=1, SPARK_HIDDEN=2, SPARK_PREVIEW=3
};
typedef struct {
    uint32_t magic,format,version,state,flags;
    char owner[65],id[CB_ID],message[CB_ID];
    uint8_t ink_hash[SPARK_DIGEST_BYTES],header_hash[SPARK_DIGEST_BYTES];
} disk_result_t;
typedef struct {
    char id[CB_ID], message[CB_ID];
    uint64_t next_check;
    uint32_t version;
    cb_local_spark_result_t state;
    uint8_t *title_ink,*excerpt_ink;
    bool dirty;
    unsigned missing_preview_count;
} spark_result_t;
static bool missing_preview_due(const spark_result_t *result){
    return result->missing_preview_count>0&&result->missing_preview_count<=SPARK_MISSING_PREVIEW_RETRIES;
}
static char result_owner[65];
static spark_result_t results[SPARK_RESULT_LIMIT];

/* A small cache can retain text even while the exact audio is still in the outbox. */
typedef struct {
    char owner[65],id[CB_ID];
    uint8_t ink[SPARK_EXCERPT_BYTES],hash[SPARK_DIGEST_BYTES];
} disk_excerpt_t;

static void excerpt_path(char path[40],const char *id){
    uint32_t index=2166136261u;
    for(const char *p=id;*p;p++)index=(index^(uint8_t)*p)*16777619u;
    snprintf(path,40,"recordings/spark-text-%u",(unsigned)(index%16));
}
bool cb_local_spark_preview_store_locked(const char owner[65],const char *id,const uint8_t *ink){
    if(!cb_hash_valid(owner)||!cb_id_valid(id)||
       cb_media_free_locked(CB_MEDIA_INTERNAL)<SPARK_LOCAL_RESERVE+sizeof(disk_excerpt_t))return false;
    disk_excerpt_t *draft=heap_caps_calloc(1,sizeof(*draft),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!draft)return false;
    strcpy(draft->owner,owner);strcpy(draft->id,id);
    memcpy(draft->ink,ink,sizeof(draft->ink));
    char path[40];
    excerpt_path(path,id);
    bool saved=!mbedtls_sha256((const uint8_t *)draft,offsetof(disk_excerpt_t,hash),draft->hash,0)&&
        cb_media_atomic_locked(CB_MEDIA_INTERNAL,path,draft,sizeof(*draft));
    free(draft);return saved;
}
bool cb_local_spark_preview_frame_locked(uint8_t *frame,unsigned top,const char owner[65],const char *id){
    if(!cb_hash_valid(owner)||!cb_id_valid(id)||top+CB_SPARK_EXCERPT_HEIGHT>792)return false;
    char path[40];
    excerpt_path(path,id);
    if(cb_media_size_locked(CB_MEDIA_INTERNAL,path)!=(int64_t)sizeof(disk_excerpt_t))return false;
    disk_excerpt_t *draft=heap_caps_malloc(sizeof(*draft),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!draft)return false;
    uint8_t hash[SPARK_DIGEST_BYTES];
    bool valid=cb_media_read_locked(CB_MEDIA_INTERNAL,path,0,draft,sizeof(*draft))&&
        !memcmp(draft->owner,owner,65)&&id_or_empty(draft->id)&&!strcmp(draft->id,id)&&
        !mbedtls_sha256((const uint8_t *)draft,offsetof(disk_excerpt_t,hash),hash,0)&&
        !memcmp(hash,draft->hash,sizeof(hash));
    if(valid)for(unsigned row=0;row<CB_SPARK_EXCERPT_HEIGHT;row++)
        memcpy(frame+(top+row)*66+5,draft->ink+row*CB_SPARK_TITLE_ROW_BYTES,CB_SPARK_TITLE_ROW_BYTES);
    free(draft);return valid;
}

void cb_local_spark_recheck_link_locked(unsigned link_generation){
    static unsigned previous;
    if(previous==link_generation)return;
    previous=link_generation;
    for(unsigned i=0;i<SPARK_RESULT_LIMIT;i++)results[i].next_check=0;
}

static bool result_path(char path[SPARK_RESULT_PATH],const char *owner,const char *id){
    if(!cb_hash_valid(owner)||!cb_id_valid(id))return false;
    snprintf(path,SPARK_RESULT_PATH,"recordings/spark-result-%s-%s",owner,id);
    return true;
}
static size_t ink_bytes(unsigned flags){
    return ((flags&SPARK_HAS_TITLE)?SPARK_TITLE_BYTES:0)+((flags&SPARK_HAS_EXCERPT)?SPARK_EXCERPT_BYTES:0);
}
static bool terminal_result(cb_local_spark_result_t state){
    return state==CB_SPARK_READY||state==CB_SPARK_SILENT||state==CB_SPARK_FAILED||state==CB_SPARK_EXCLUDED;
}
static bool read_result_header(const char *path,const char *owner,const cb_local_spark_t *row,disk_result_t *header){
    if(!cb_media_read_locked(CB_MEDIA_INTERNAL,path,0,header,sizeof(*header))||
       header->magic!=SPARK_RESULT_MAGIC||header->format!=SPARK_RESULT_FORMAT||
       header->flags&~(SPARK_HAS_TITLE|SPARK_HAS_EXCERPT)||
       !terminal_result((cb_local_spark_result_t)header->state)||
       (header->state!=CB_SPARK_READY&&header->flags)||
       memchr(header->owner,0,sizeof(header->owner))!=header->owner+64||
       strcmp(header->owner,owner)||!id_or_empty(header->id)||strcmp(header->id,row->recording_id)||
       !id_or_empty(header->message)||strcmp(header->message,row->message_id))return false;
    uint8_t hash[SPARK_DIGEST_BYTES];
    return cb_media_size_locked(CB_MEDIA_INTERNAL,path)==(int64_t)(sizeof(*header)+ink_bytes(header->flags))&&
        !mbedtls_sha256((const uint8_t *)header,offsetof(disk_result_t,header_hash),hash,0)&&
        !memcmp(hash,header->header_hash,sizeof(hash));
}
static uint8_t spark_visibility(cb_local_spark_result_t state,bool has_preview){
    if(state==CB_SPARK_EXCLUDED)return SPARK_HIDDEN;
    return has_preview?SPARK_PREVIEW:SPARK_VISIBLE;
}
static spark_result_t *cached_result(const char *owner,const cb_local_spark_t *row){
    if(strcmp(result_owner,owner))return NULL;
    for(unsigned i=0;i<SPARK_RESULT_LIMIT;i++)
        if(!strcmp(results[i].id,row->recording_id)&&!strcmp(results[i].message,row->message_id))
            return &results[i];
    return NULL;
}
static void free_result_ink(spark_result_t *result){
    free(result->title_ink);free(result->excerpt_ink);
}
static spark_result_t *spark_result(const char *owner,const cb_local_spark_t *row,bool load){
    spark_result_t *result=cached_result(owner,row);
    if(result){
        /* A verified manifest can resolve a previously queried row in RAM. */
        if(!row->awaiting_text&&!terminal_result(result->state)){
            const bridge_t *current=load_bridge();
            int i=bridge_index(current,owner,row->recording_id);
            if(i>=0&&current->entry[i].resolved&&!strcmp(row->message_id,current->entry[i].view.message_id)){
                result->state=CB_SPARK_READY;result->missing_preview_count=1;
            }
        }
        return result;
    }
    if(!load)return NULL;
    const bridge_t *current=row->message_id[0]?load_bridge():NULL;
    const int index=bridge_index(current,owner,row->recording_id);
    if(row->message_id[0]&&(index<0||strcmp(current->entry[index].view.message_id,row->message_id)))return NULL;
    char path[SPARK_RESULT_PATH];
    if(!result_path(path,owner,row->recording_id))return NULL;
    if(strcmp(result_owner,owner)){
        for(unsigned i=0;i<SPARK_RESULT_LIMIT;i++)free_result_ink(&results[i]);
        memset(results,0,sizeof(results));
        strcpy(result_owner,owner);
    }
    result=&results[0];
    for(unsigned i=1;i<SPARK_RESULT_LIMIT&&result->id[0];i++)
        if(!results[i].id[0]||results[i].next_check<result->next_check)result=&results[i];
    free_result_ink(result);
    memset(result,0,sizeof(*result));
    strcpy(result->id,row->recording_id);
    strcpy(result->message,row->message_id);
    /* Format-1 bridges already recorded an exact, visible done result for
       each resolved row. A bare upload receipt has resolved clear. */
    if(index>=0&&current->entry[index].resolved){result->state=CB_SPARK_READY;result->missing_preview_count=1;}
    disk_result_t header;
    if(!read_result_header(path,owner,row,&header))return result;
    result->state=(cb_local_spark_result_t)header.state;
    result->version=header.version;
    result->missing_preview_count=header.state==CB_SPARK_READY&&header.flags!=(SPARK_HAS_TITLE|SPARK_HAS_EXCERPT);
    result_visibility[index]=spark_visibility(result->state,
        header.flags==(SPARK_HAS_TITLE|SPARK_HAS_EXCERPT));
    size_t length=ink_bytes(header.flags);
    if(!length)return result;
    uint8_t *ink=heap_caps_malloc(length,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT),hash[SPARK_DIGEST_BYTES];
    if(ink&&cb_media_read_locked(CB_MEDIA_INTERNAL,path,sizeof(header),ink,length)&&
       !mbedtls_sha256(ink,length,hash,0)&&!memcmp(hash,header.ink_hash,sizeof(hash))){
        if(header.flags&SPARK_HAS_TITLE){
            result->title_ink=heap_caps_malloc(SPARK_TITLE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if(result->title_ink)memcpy(result->title_ink,ink,SPARK_TITLE_BYTES);
        }
        if(header.flags&SPARK_HAS_EXCERPT){
            result->excerpt_ink=heap_caps_malloc(SPARK_EXCERPT_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if(result->excerpt_ink)memcpy(result->excerpt_ink,ink+((header.flags&SPARK_HAS_TITLE)?SPARK_TITLE_BYTES:0),SPARK_EXCERPT_BYTES);
        }
    }
    free(ink);
    if(result->state==CB_SPARK_READY&&(!result->title_ink||!result->excerpt_ink))
        result->missing_preview_count=1;
    return result;
}
static uint8_t spark_row_visibility(const char *owner,const cb_local_spark_t *row,unsigned index){
    spark_result_t *result=cached_result(owner,row);
    if(result&&result->state!=CB_SPARK_UNVERIFIED)
        return spark_visibility(result->state,result->title_ink&&result->excerpt_ink);
    if(!result_visibility[index]){
        char path[SPARK_RESULT_PATH];disk_result_t header;
        if(result_path(path,owner,row->recording_id)&&read_result_header(path,owner,row,&header))
            result_visibility[index]=spark_visibility((cb_local_spark_result_t)header.state,
                header.flags==(SPARK_HAS_TITLE|SPARK_HAS_EXCERPT));
        else result_visibility[index]=SPARK_VISIBLE;
    }
    return result_visibility[index];
}
static bool result_excluded(const char *owner,const cb_local_spark_t *row,unsigned index){
    return spark_row_visibility(owner,row,index)==SPARK_HIDDEN;
}

bool cb_local_spark_reminder_ink_locked(const char owner[65],unsigned rotation,const char *after,
                                       const uint8_t **title,const uint8_t **excerpt,char id[CB_ID]){
    if(id)id[0]=0;
    if(!cb_hash_valid(owner))return false;
    const bridge_t *current=load_bridge();
    if(!current)return false;
    uint16_t candidates[SPARK_BRIDGE_LIMIT];
    unsigned count=0;
    /* Both unresolved and reconciled previews can qualify. Read cached
       metadata before loading the small amount of ink we will display. */
    for(unsigned end=current->count;end;end--){
        const bridge_entry_t *entry=&current->entry[end-1];
        if(!strcmp(entry->owner,owner)&&
           spark_row_visibility(owner,&entry->view,end-1)==SPARK_PREVIEW)
            candidates[count++]=(uint16_t)(end-1);
    }
    if(!count)return false;
    unsigned choice=rotation%count;
    for(unsigned i=0;after&&after[0]&&i<count;i++){
        if(!strcmp(current->entry[candidates[i]].view.recording_id,after)){
            choice=(i+1)%count;
            break;
        }
    }
    for(unsigned attempt=0;attempt<count;attempt++){
        const cb_local_spark_t *row=&current->entry[candidates[choice]].view;
        const spark_result_t *result=spark_result(owner,row,true);
        if(result&&result->title_ink&&result->excerpt_ink){
            *title=result->title_ink;
            *excerpt=result->excerpt_ink;
            if(id)strcpy(id,row->recording_id);
            return true;
        }
        if(++choice==count)choice=0;
    }
    return false;
}
static bool persist_result(const char *owner,const cb_local_spark_t *row,const spark_result_t *result){
    char path[SPARK_RESULT_PATH];
    if(!result_path(path,owner,result->id)||!cb_media_ready(CB_MEDIA_INTERNAL))return false;
    unsigned flags=(result->title_ink?SPARK_HAS_TITLE:0)|(result->excerpt_ink?SPARK_HAS_EXCERPT:0);
    size_t length=ink_bytes(flags),bytes=sizeof(disk_result_t)+length;
    bool defer_ink=length&&cb_media_free_locked(CB_MEDIA_INTERNAL)<SPARK_LOCAL_RESERVE+bytes;
    if(defer_ink){
        /* The existing compact terminal receipt fits independently of its
           optional bitmaps. Never downgrade an existing usable preview. */
        disk_result_t old;
        if(read_result_header(path,owner,row,&old)&&old.state==(unsigned)result->state&&
           (old.flags||old.version==result->version))return false;
        flags=0;length=0;bytes=sizeof(disk_result_t);
    }
    disk_result_t *header=heap_caps_calloc(1,bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!header)return false;
    header->magic=SPARK_RESULT_MAGIC;header->format=SPARK_RESULT_FORMAT;
    header->version=result->version;header->state=result->state;header->flags=flags;
    strcpy(header->owner,owner);strcpy(header->id,result->id);strcpy(header->message,result->message);
    uint8_t *ink=(uint8_t *)(header+1);
    if(flags&SPARK_HAS_TITLE)memcpy(ink,result->title_ink,SPARK_TITLE_BYTES);
    if(flags&SPARK_HAS_EXCERPT)memcpy(ink+((flags&SPARK_HAS_TITLE)?SPARK_TITLE_BYTES:0),result->excerpt_ink,SPARK_EXCERPT_BYTES);
    bool ok=!mbedtls_sha256(ink,length,header->ink_hash,0)&&
        !mbedtls_sha256((const uint8_t *)header,offsetof(disk_result_t,header_hash),header->header_hash,0)&&
        cb_media_atomic_locked(CB_MEDIA_INTERNAL,path,header,bytes);
    free(header);
    return ok&&!defer_ink;
}
const uint8_t *cb_local_spark_title_locked(const char owner[65],const cb_local_spark_t *row){
    spark_result_t *result=spark_result(owner,row,row->message_id[0]!=0);
    return result?result->title_ink:NULL;
}
const uint8_t *cb_local_spark_excerpt_locked(const char owner[65],const cb_local_spark_t *row){
    spark_result_t *result=spark_result(owner,row,row->message_id[0]!=0);
    return result?result->excerpt_ink:NULL;
}
static bool update_ink(uint8_t **current,const char *data,size_t bytes,bool ready){
    if(!ready){
        bool changed=*current!=NULL;
        free(*current);*current=NULL;
        return changed;
    }
    const size_t encoded=4*((bytes+2)/3);
    if(!data||strlen(data)!=encoded)return false;
    uint8_t *ink=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!ink)return false;
    size_t used=0;
    bool changed=mbedtls_base64_decode(ink,bytes,&used,(const uint8_t *)data,encoded)==0&&used==bytes&&
        (!*current||memcmp(*current,ink,bytes));
    if(changed){free(*current);*current=ink;}
    else free(ink);
    return changed;
}
cb_local_spark_result_t cb_local_spark_result_locked(const char owner[65],const cb_local_spark_t *row){
    spark_result_t *result=spark_result(owner,row,true);
    return result?result->state:CB_SPARK_UNVERIFIED;
}
bool cb_local_spark_result_pending_locked(const char owner[65],const char *id){
    if(!cb_hash_valid(owner)||!cb_id_valid(id))return false;
    const bridge_t *current=load_bridge();
    int index=bridge_index(current,owner,id);
    if(index<0)return false;
    spark_result_t *result=spark_result(owner,&current->entry[index].view,true);
    return (result&&missing_preview_due(result))||
        (!current->entry[index].resolved&&(!result||!terminal_result(result->state)));
}
bool cb_local_spark_result_terminal_locked(const char owner[65],const char *id){
    if(!cb_hash_valid(owner)||!cb_id_valid(id))return false;
    const bridge_t *current=load_bridge();
    int index=bridge_index(current,owner,id);
    return index>=0&&terminal_result(cb_local_spark_result_locked(owner,&current->entry[index].view));
}
bool cb_local_spark_probe_locked(const char owner[65],const char *id,uint64_t now){
    if(!cb_hash_valid(owner)||!cb_id_valid(id))return false;
    const bridge_t *current=load_bridge();
    int index=bridge_index(current,owner,id);
    cb_local_spark_t local={0};
    if(index<0&&(!cb_local_spark_find_locked(owner,id,false,&local)||local.message_id[0]))return false;
    spark_result_t *result=spark_result(owner,index<0?&local:&current->entry[index].view,true);
    if(!result)return false;
    if(now<result->next_check)return false;
    result->next_check=now+SPARK_RESULT_RETRY_MS;
    return true;
}
void cb_local_spark_probe_deferred_locked(const char owner[65],const char *id,uint64_t now){
    const bridge_t *current=load_bridge();
    const int index=bridge_index(current,owner,id);
    if(index<0)return;
    spark_result_t *result=cached_result(owner,&current->entry[index].view);
    if(result&&result->next_check>now+SPARK_DEFERRED_RETRY_MS)
        result->next_check=now+SPARK_DEFERRED_RETRY_MS;
}
bool cb_local_spark_result_apply_locked(const char owner[65],const char *id,const cJSON *reply,
                                        uint64_t now,bool requested_preview){
    const bridge_t *current=load_bridge();
    int index=bridge_index(current,owner,id);
    cb_local_spark_t local={0};
    if(index<0&&(!requested_preview||!cb_local_spark_find_locked(owner,id,false,&local)||local.message_id[0]))return false;
    const cb_local_spark_t *row=index<0?&local:&current->entry[index].view;
    spark_result_t *result=spark_result(owner,row,index>=0);
    const char *reply_id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"recordingId"));
    const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"messageId"));
    const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"state"));
    const cJSON *revision=cJSON_GetObjectItemCaseSensitive(reply,"resultVersion");
    double version=cJSON_GetNumberValue(revision);
    if(!result||!reply_id||strcmp(reply_id,id)||!cb_id_valid(message)||
       (index>=0&&strcmp(message,row->message_id))||!state||
       !cJSON_IsNumber(revision)||!(version>=0&&version<=UINT32_MAX)||
       version!=(uint32_t)version||version<result->version)return false;
    cb_local_spark_result_t next;
    if(!strcmp(state,"ready"))next=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(reply,"noSpeech"))?CB_SPARK_SILENT:CB_SPARK_READY;
    else if(!strcmp(state,"queued"))next=CB_SPARK_QUEUED;
    else if(!strcmp(state,"running"))next=CB_SPARK_RUNNING;
    else if(!strcmp(state,"waiting_model"))next=CB_SPARK_WAIT_MODEL;
    else if(!strcmp(state,"excluded")){
        const char *stage=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"syncStage"));
        const cJSON *frames=cJSON_GetObjectItemCaseSensitive(reply,"frames");
        if(!stage||strcmp(stage,"audio_received")||!cJSON_IsArray(frames)||cJSON_GetArraySize(frames))return false;
        next=CB_SPARK_EXCLUDED;
    }
    else if(!strcmp(state,"failed")||!strcmp(state,"interrupted")||!strcmp(state,"cancelled"))next=CB_SPARK_FAILED;
    else return false;
    /* LAN may retry or change visibility without editing the text revision. */
    const cJSON *title=cJSON_GetObjectItemCaseSensitive(reply,"sparkTitle");
    const cJSON *excerpt=cJSON_GetObjectItemCaseSensitive(reply,"sparkExcerpt");
    const char *text=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(title,"text"));
    const char *title_ink=text&&text[0]&&strlen(text)<=4u*220u&&!strpbrk(text,"\r\n")?
        cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(title,"ink")):NULL;
    const char *excerpt_ink=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(excerpt,"ink"));
    const bool ready=next==CB_SPARK_READY;
    const bool has_text=ready||next==CB_SPARK_RUNNING||next==CB_SPARK_QUEUED;
    if(index<0){
        /* A matching text reply can precede the local audio receipt. */
        if(!has_text||!update_ink(&result->excerpt_ink,excerpt_ink,SPARK_EXCERPT_BYTES,true))return false;
        result->version=(uint32_t)version;
        (void)cb_local_spark_preview_store_locked(owner,id,result->excerpt_ink);
        return true;
    }
    const bool terminal=terminal_result(next);
    if(result->state==CB_SPARK_EXCLUDED&&next!=CB_SPARK_EXCLUDED){
        /* An exact positive presentation is needed to reverse a durable exclusion. */
        result->next_check=now+SPARK_TERMINAL_REFRESH_MS;
        if(!ready)return false;
        update_ink(&result->title_ink,title_ink,SPARK_TITLE_BYTES,true);
        update_ink(&result->excerpt_ink,excerpt_ink,SPARK_EXCERPT_BYTES,true);
        if(!result->title_ink&&!result->excerpt_ink)return false;
    }else if(result->state==CB_SPARK_READY&&!terminal){
        /* A retry may report an unfinished phase without changing the last visible result. */
        result->next_check=now+SPARK_RESULT_RETRY_MS;
        return false;
    }
    bool changed=result->state!=next;
    if(terminal){
        changed=update_ink(&result->title_ink,title_ink,SPARK_TITLE_BYTES,ready)||changed;
        changed=update_ink(&result->excerpt_ink,excerpt_ink,SPARK_EXCERPT_BYTES,ready)||changed;
        result->dirty=result->dirty||changed||result->version!=(uint32_t)version;
    }else if(has_text)changed=update_ink(&result->excerpt_ink,excerpt_ink,SPARK_EXCERPT_BYTES,true)||changed;
    if(result->version!=(uint32_t)version)result->missing_preview_count=0;
    if(ready&&requested_preview&&(!result->title_ink||!result->excerpt_ink)){
        /* A ready result can precede rendering. Give the visible row two ordinary retries. */
        if(result->missing_preview_count<=SPARK_MISSING_PREVIEW_RETRIES)result->missing_preview_count++;
    }else result->missing_preview_count=0;
    result->state=next;
    result->version=(uint32_t)version;
    result->next_check=now+(ready&&cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(reply,"sparkTitlePending"))
        ?2000:terminal&&!missing_preview_due(result)?SPARK_TERMINAL_REFRESH_MS:SPARK_RESULT_RETRY_MS);
    result_visibility[index]=spark_visibility(next,result->title_ink&&result->excerpt_ink);
    if(terminal&&result->dirty&&persist_result(owner,row,result))result->dirty=false;
    return changed;
}
#endif
static bool plain_new_spark(const cb_record_t *record,const cb_record_extra_t *extra){
    /* Continuation audio is part of segment zero's Spark. Reading and the
       contextual recording paths keep their existing navigation behavior. */
    bool independent=!record->context.frame_id[0];
#ifdef CB_BOARD_V3_NON_TOUCH
    independent=independent||cb_zhihu_annotation_id(record->context.frame_id)!=NULL;
#endif
    return independent&&!strcmp(record->context.kind,"inspiration")&&!record->context.thread_id[0]&&
        !extra->book_id[0]&&extra->segment_index==0;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_local_spark_zhihu_locked(const char owner[65],const char *recording,char *question){
    cb_record_t record;
    for(int slot=0;slot<CB_STORAGE_SLOTS;slot++){
        if(!cb_storage_peek_slot_locked(slot,&record)||strcmp(record.id,recording)||strcmp(record.owner,owner))continue;
        const char *id=cb_zhihu_annotation_id(record.context.frame_id);
        if(!id)return false;
        strcpy(question,id);
        return true;
    }
    return false;
}
typedef struct {
    char id[CB_ID];
    uint32_t duration_ms;
    uint8_t digest[SPARK_DIGEST_BYTES];
} recent_spark_t;
static char recent_owner[65], recent_id[CB_ID];
static uint32_t recent_duration;
unsigned cb_local_spark_recent_revision;

static bool recent_path(char path[96],const char *owner){
    if(owner[0]&&!cb_hash_valid(owner))return false;
    snprintf(path,96,"recordings/recent-spark-%s",owner);
    return true;
}
static bool read_recent_locked(const char *path,recent_spark_t *saved){
    uint8_t digest[SPARK_DIGEST_BYTES];
    return cb_media_read_locked(CB_MEDIA_INTERNAL,path,0,saved,sizeof(*saved))&&
        saved->id[0]&&id_or_empty(saved->id)&&
        !mbedtls_sha256((const uint8_t *)saved,offsetof(recent_spark_t,digest),digest,0)&&
        !memcmp(saved->digest,digest,sizeof(digest));
}
bool cb_local_spark_recent_locked(const char owner[65],uint32_t *duration_ms){
    if(recent_duration&&!strcmp(recent_owner,owner)){
        *duration_ms=recent_duration;
        return true;
    }
    char path[96];recent_spark_t saved;
    if(!recent_path(path,owner)||!read_recent_locked(path,&saved))return false;
    *duration_ms=saved.duration_ms;
    return true;
}
bool cb_local_spark_remember(const cb_record_t *record,const cb_record_extra_t *extra){
    char path[96];
    if(!plain_new_spark(record,extra)||!recent_path(path,record->owner))return false;
    recent_spark_t saved={.duration_ms=record->duration_ms},readback;
    strcpy(saved.id,record->id);
    if(mbedtls_sha256((const uint8_t *)&saved,offsetof(recent_spark_t,digest),saved.digest,0))return false;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    strcpy(recent_owner,record->owner);
    strcpy(recent_id,record->id);
    recent_duration=record->duration_ms;
    cb_local_spark_recent_revision++;
    bool verified=cb_media_atomic_locked(CB_MEDIA_INTERNAL,path,&saved,sizeof(saved))&&
        cb_media_read_locked(CB_MEDIA_INTERNAL,path,0,&readback,sizeof(readback))&&
        !memcmp(&readback,&saved,sizeof(saved));
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
    cb_live_spark_persist_locked(record->owner,record->id);
#endif
    xSemaphoreGive(cb_fs_lock);
    return verified;
}

static bool forget_recent_locked(const cb_record_t *record){
    char path[96];recent_spark_t saved;
    if(!recent_path(path,record->owner))return false;
    if(read_recent_locked(path,&saved)&&!strcmp(saved.id,record->id)&&
       !cb_media_remove_locked(CB_MEDIA_INTERNAL,path))return false;
    if(!strcmp(recent_owner,record->owner)&&!strcmp(recent_id,record->id)){
        recent_duration=0;
        cb_local_spark_recent_revision++;
    }
    return true;
}

bool cb_local_spark_delete_pending_locked(const char owner[65],const char *id){
    const bridge_t *current=load_bridge();
    if(!current||!cb_id_valid(id)||bridge_index(current,owner,id)>=0)return false;

    int root_slot=-1;
    cb_record_t root;
    cb_record_extra_t root_extra;
    for(int slot=0;slot<CB_STORAGE_SLOTS;slot++){
        if(!cb_storage_peek_slot_locked(slot,&root)||strcmp(root.id,id))continue;
        if((root.owner[0]&&strcmp(root.owner,owner))||!cb_storage_extra_locked(slot,&root_extra)||
           !plain_new_spark(&root,&root_extra))return false;
        root_slot=slot;
        break;
    }
    if(root_slot<0)return false;
#ifdef ESP_PLATFORM
    if(!cb_live_forget_saved(root.id))return false;
#endif

    /* Keep the root visible until every continuation is retired, so a failed
       media write can be retried from the same Spark detail. */
    if(!root_extra.session_ended&&cb_id_valid(root_extra.session_id)){
        for(int slot=0;slot<CB_STORAGE_SLOTS;slot++){
            cb_record_t part;cb_record_extra_t extra;
            if(slot==root_slot||!cb_storage_peek_slot_locked(slot,&part)||strcmp(part.owner,root.owner)||
               !cb_storage_extra_locked(slot,&extra)||!extra.segment_index||
               strcmp(extra.session_id,root_extra.session_id))continue;
#ifdef ESP_PLATFORM
            if(!cb_live_forget_saved(part.id))return false;
#endif
            if(!cb_storage_retire_locked(slot,&part))return false;
        }
    }
    return forget_recent_locked(&root)&&cb_storage_retire_locked(root_slot,&root);
}
#endif
static void record_view(const cb_record_t *record,cb_local_spark_t *out){
    memset(out,0,sizeof(*out));
    strcpy(out->recording_id,record->id);
    if(record->context.time_known)strcpy(out->created_at,record->created_at);
    out->duration_ms=record->duration_ms;
}

typedef bool (*row_visit_t)(const cb_local_spark_t *,void *);
#ifdef CB_BOARD_V3_NON_TOUCH
static bool cached_spark_represents(const char *owner,unsigned index){
    return checked_cache_pages[index]&&checked_cache_revision[0]&&
        !strcmp(checked_cache_owner,owner)&&!strcmp(checked_cache_revision,cb_bundle.revision);
}
int cb_local_spark_cached_detail_locked(const char owner[65],const char *id){
    const bridge_t *current=load_bridge();
    int index=bridge_index(current,owner,id);
    if(index<0||!cached_spark_represents(owner,(unsigned)index))return -1;
    const cb_local_spark_t *row=&current->entry[index].view;
    unsigned page=checked_cache_pages[index]-1;
    if(page>=cb_bundle.count||strcmp(cb_bundle.pages[page].thread_id,row->thread_id)||
       result_excluded(owner,row,(unsigned)index))return -1;
    return (int)page;
}
static bool spark_cache_list_has(const cb_bundle_t *bundle,const char *thread){
    for(unsigned i=0;i<bundle->count;i++){
        const cb_page_t *page=&bundle->pages[i];
        if(page->page==CB_INSPIRATION&&page->detail<0&&!(page->appearance&CB_THEME_COVER)&&
           !strcmp(page->thread_id,thread))return true;
    }
    return false;
}
bool cb_local_spark_probe_cached_locked(const char owner[65],const char *thread_id,uint64_t now,char id[CB_ID]){
    if(!cb_hash_valid(owner)||(thread_id&&!cb_id_valid(thread_id)))return false;
    const bridge_t *current=load_bridge();
    if(!current)return false;
    for(unsigned end=current->count;end;end--){
        const bridge_entry_t *entry=&current->entry[end-1];
        const cb_local_spark_t *row=&entry->view;
        if(strcmp(owner,entry->owner))continue;
        if(thread_id){
            if(strcmp(thread_id,row->thread_id))continue;
        }else{
            /* Only a current cached representation makes a hidden row a retry candidate. */
            if(!cached_spark_represents(owner,end-1)||!result_excluded(owner,row,end-1))continue;
        }
        if(cb_local_spark_probe_locked(owner,row->recording_id,now)){
            strcpy(id,row->recording_id);
            return true;
        }
    }
    return false;
}
#endif
/* Return the raw audio scratch frame before opening delivered previews in LittleFS. */
static __attribute__((noinline)) bool visit_raw_rows(const bridge_t *current,const char *owner,
                                                     row_visit_t visit,void *argument){
    cb_local_spark_t view;
    for(int slot=0;cb_storage_ready&&slot<CB_STORAGE_SLOTS;slot++){
        cb_record_t record;cb_record_extra_t extra;
        if(!cb_storage_peek_slot_locked(slot,&record)||(record.owner[0]&&strcmp(record.owner,owner))||
           bridge_index(current,owner,record.id)>=0||!cb_storage_extra_locked(slot,&extra)||
           !plain_new_spark(&record,&extra))continue;
        record_view(&record,&view);
        if(!visit(&view,argument))return false;
    }
    return true;
}
static void visit_rows(const char *owner,bool include_history,row_visit_t visit,void *argument){
    const bridge_t *current=load_bridge();
    if(!visit_raw_rows(current,owner,visit,argument))return;
    if(current)for(unsigned end=current->count;end;end--){
        const bridge_entry_t *entry=&current->entry[end-1];
        if(strcmp(owner,entry->owner))continue;
#ifdef CB_BOARD_V3_NON_TOUCH
        /* A cached full note can coexist with this device's local preview. */
        if(entry->resolved&&(!include_history||!owner[0]||entry->view.awaiting_text||!entry->view.message_id[0]))continue;
        if(result_excluded(owner,&entry->view,end-1))continue;
#else
        if(entry->resolved)continue;
#endif
        if(!visit(&entry->view,argument))return;
    }
#ifndef CB_BOARD_V3_NON_TOUCH
    if(current&&include_history&&owner[0])for(unsigned end=current->count;end;end--){
        const bridge_entry_t *entry=&current->entry[end-1];
        if(!entry->resolved||entry->view.awaiting_text||!entry->view.message_id[0]||strcmp(owner,entry->owner))continue;
        if(!visit(&entry->view,argument))return;
    }
#endif
}
typedef struct {
    const char *id;
    unsigned index,count,rank;
    int direction;
    bool found,have_previous;
    cb_local_spark_t *out,*previous;
} row_query_t;
static bool select_row(const cb_local_spark_t *row,void *argument){
    row_query_t *q=argument;
    bool matches=q->id?!strcmp(row->recording_id,q->id):q->count==q->index;
    q->count++;
    if(!q->out){
        if(matches)q->rank=q->count-1;
        return true;
    }
    if(q->direction>0){
        if(q->have_previous){*q->out=*row;q->found=true;return false;}
        q->have_previous=matches;
    }else if(q->direction<0){
        if(matches){if(q->have_previous){*q->out=*q->previous;q->found=true;}return false;}
        *q->previous=*row;q->have_previous=true;
    }else if(matches){*q->out=*row;q->found=true;return false;}
    return true;
}
bool cb_local_spark_nth_locked(const char owner[65],unsigned n,bool include_history,cb_local_spark_t *out){
    row_query_t q={.index=n,.out=out};visit_rows(owner,include_history,select_row,&q);return q.found;
}
#ifdef CB_BOARD_V3_NON_TOUCH
typedef struct {
    unsigned skip, copied;
    cb_local_spark_t *rows;
} spark_list_window_t;

static bool copy_window_row(const cb_local_spark_t *row,void *argument){
    spark_list_window_t *window=argument;
    if(window->skip){
        window->skip--;
        return true;
    }
    window->rows[window->copied++]=*row;
    return window->copied<CB_LOCAL_SPARK_LIST_ROWS;
}

unsigned cb_local_spark_list_window_locked(const char owner[65],const char *selected_id,
        cb_local_spark_t rows[CB_LOCAL_SPARK_LIST_ROWS],unsigned *start,unsigned *rank){
    row_query_t position={.id=selected_id};
    visit_rows(owner,true,select_row,&position);
    *rank=position.rank;
    *start=position.rank/CB_LOCAL_SPARK_LIST_ROWS*CB_LOCAL_SPARK_LIST_ROWS;
    const unsigned last=position.count>CB_LOCAL_SPARK_LIST_ROWS?position.count-CB_LOCAL_SPARK_LIST_ROWS:0;
    if(*start>last)*start=last;
    if(position.count){
        spark_list_window_t window={.skip=*start,.rows=rows};
        visit_rows(owner,true,copy_window_row,&window);
        /* A media read can still fail between passes. Never render stale rows. */
        if(window.copied<position.count-*start && window.copied<CB_LOCAL_SPARK_LIST_ROWS)return 0;
    }
    return position.count;
}
#endif
bool cb_local_spark_find_locked(const char owner[65],const char *id,bool include_history,cb_local_spark_t *out){
    row_query_t q={.id=id,.out=out};visit_rows(owner,include_history,select_row,&q);return q.found;
}
bool cb_local_spark_rank_locked(const char owner[65],const char *id,bool include_history,unsigned *rank){
    cb_local_spark_t row;
    row_query_t q={.id=id,.out=&row};visit_rows(owner,include_history,select_row,&q);
    if(q.found)*rank=q.count-1;
    return q.found;
}
bool cb_local_spark_step_locked(const char owner[65],const char *id,int direction,bool include_history,cb_local_spark_t *out){
    cb_local_spark_t previous;
    row_query_t q={.id=id,.out=out,.direction=direction,.previous=&previous};
    visit_rows(owner,include_history,select_row,&q);return q.found;
}
unsigned cb_local_spark_count_locked(const char owner[65],bool include_history){
    row_query_t q={0};visit_rows(owner,include_history,select_row,&q);return q.count;
}
bool cb_local_spark_pending_thread_locked(const char owner[65],const char *thread_id){
    if(!cb_id_valid(thread_id))return false;
    const bridge_t *current=load_bridge();
    if(current)for(unsigned i=0;i<current->count;i++){
        const bridge_entry_t *entry=&current->entry[i];
        if(strcmp(owner,entry->owner)||strcmp(thread_id,entry->view.thread_id))continue;
        if(!entry->resolved)return true;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(result_excluded(owner,&entry->view,i))return true;
#endif
    }
    return false;
}
bool cb_local_spark_before_ack_locked(const cb_record_t *record,const cb_record_extra_t *extra,
                                     const char owner[65],const cJSON *reply){
    if(!plain_new_spark(record,extra))return true;
    const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"messageId"));
    const char *thread=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"threadId"));
    if(!cb_id_valid(message)||(owner[0]&&!cb_hash_valid(owner)))return false;
    const bridge_t *current=load_bridge();
    if(!current)return false;
    int existing=bridge_index(current,owner,record->id);
    if(existing>=0){
        const cb_local_spark_t *old=&current->entry[existing].view;
        return !strcmp(old->message_id,message)&&(!old->thread_id[0]||!cb_id_valid(thread)||!strcmp(old->thread_id,thread));
    }
    bridge_t *next=working_copy(current);
    if(!next)return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    char evicted[SPARK_RESULT_PATH]={0};
    unsigned removed=next->count;
    char previous_revision[CB_REVISION];
    strcpy(previous_revision,checked_cache_revision);
#endif
    if(next->count==SPARK_BRIDGE_LIMIT){
        unsigned oldest=0;
        while(oldest<next->count&&!next->entry[oldest].resolved){
#ifdef CB_BOARD_V3_NON_TOUCH
            if(result_excluded(next->entry[oldest].owner,&next->entry[oldest].view,oldest))break;
#endif
            oldest++;
        }
        if(oldest==next->count){
            oldest=0;
            while(oldest<next->count&&!strcmp(owner,next->entry[oldest].owner))oldest++;
        }
        if(oldest==next->count){
#ifdef CB_BOARD_V3_NON_TOUCH
            /* The bridge indexes receiver-acknowledged audio. Drop the oldest
               cached entry if none of the preferred rows can be evicted. */
            oldest=0;
#else
            free(next);return false;
#endif
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        removed=oldest;
        (void)result_path(evicted,next->entry[oldest].owner,next->entry[oldest].view.recording_id);
#endif
        memmove(&next->entry[oldest],&next->entry[oldest+1],(next->count-oldest-1)*sizeof(next->entry[0]));
        next->count--;
    }
    bridge_entry_t *entry=&next->entry[next->count++];
    memset(entry,0,sizeof(*entry));record_view(record,&entry->view);
    strcpy(entry->owner,owner);strcpy(entry->view.message_id,message);
    if(cb_id_valid(thread))strcpy(entry->view.thread_id,thread);
    entry->view.awaiting_text=true;
    bool ok=persist_bridge(next);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(ok&&previous_revision[0]){
        /* A new receipt does not replace the bundle or invalidate the other rows' proof. */
        if(removed<next->count-1)
            memmove(checked_cache_pages+removed,checked_cache_pages+removed+1,next->count-1-removed);
        checked_cache_pages[next->count-1]=0;
        strcpy(checked_cache_revision,previous_revision);
    }
    if(ok&&evicted[0])(void)cb_media_remove_locked(CB_MEDIA_INTERNAL,evicted);
#endif
    free(next);return ok;
}

static int find_transcript(const cJSON *pages,const cb_bundle_t *bundle,const cb_local_spark_t *row){
    for(unsigned i=0;i<bundle->count;i++){
        const cb_page_t *page=&bundle->pages[i];
        if(page->page!=CB_INSPIRATION||page->detail<0||(page->appearance&CB_THEME_COVER)||!cb_id_valid(page->thread_id)||
           (row->thread_id[0]&&strcmp(row->thread_id,page->thread_id)))continue;
        const cJSON *items=cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(pages,(int)i),"recordingResults"),*item;
        cJSON_ArrayForEach(item,items){
            const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"recordingId"));
            const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"messageId"));
            const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"state"));
            const cJSON *version=cJSON_GetObjectItemCaseSensitive(item,"resultVersion");
            if(id&&message&&state&&!strcmp(row->recording_id,id)&&!strcmp(row->message_id,message)&&
               !strcmp(state,"done")&&cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item,"visible"))&&
               cJSON_IsNumber(version)&&version->valuedouble>=0&&version->valuedouble<=UINT32_MAX&&
               version->valuedouble==(uint32_t)version->valuedouble)return (int)i;
        }
    }
    return -1;
}
int cb_local_spark_reconcile_locked(const char owner[65],const cJSON *manifest,const cb_bundle_t *bundle,
                                   const char *selected_id){
    const bridge_t *current=load_bridge();
    if(!current)return -1;
    const cJSON *pages=cJSON_GetObjectItemCaseSensitive(manifest,"pages");
    bridge_t *next=NULL;int selected=-1;
#ifdef CB_BOARD_V3_NON_TOUCH
    uint8_t checked[SPARK_BRIDGE_LIMIT]={0};
#endif
    for(unsigned i=0;i<current->count;i++){
        const bridge_entry_t *entry=&current->entry[i];
        if(strcmp(owner,entry->owner))continue;
        bool active=selected_id&&*selected_id&&!strcmp(entry->view.recording_id,selected_id);
#ifndef CB_BOARD_V3_NON_TOUCH
        if(entry->resolved&&!active)continue;
#endif
        int page=find_transcript(pages,bundle,&entry->view);
        if(page<0)continue;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(spark_cache_list_has(bundle,bundle->pages[page].thread_id))checked[i]=(uint8_t)(page+1);
#endif
        if(!entry->resolved){
            if(!next)next=working_copy(current);
            if(!next)return -1;
            bridge_entry_t *resolved=&next->entry[i];
            resolved->resolved=true;resolved->view.awaiting_text=false;
            strcpy(resolved->view.thread_id,bundle->pages[page].thread_id);
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        if(active&&checked[i]&&!result_excluded(owner,&entry->view,i))selected=page;
#else
        if(active)selected=page;
#endif
    }
    if(next&&!persist_bridge(next))selected=-1;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(bridge_loaded){
        memcpy(checked_cache_pages,checked,sizeof(checked));
        strcpy(checked_cache_owner,owner);
        strcpy(checked_cache_revision,bundle->revision);
    }
#endif
    free(next);return selected;
}
