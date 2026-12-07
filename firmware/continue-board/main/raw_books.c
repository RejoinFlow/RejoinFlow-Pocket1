#include "app.h"
#include "books.h"
#include "cloud_config.h"
#include "media.h"
#include "power_control.h"
#include "power_idle.h"
#include "raw_books.h"
#include "raw_book_assets.h"
#include "reader_typography.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "reader_system_font.h"
#endif
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
#include "shared_spi.h"
#include "usb_tf_books.h"
#include <errno.h>
#include <unistd.h>
#endif
#include "raw_epub.h"
#include "record_ui.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include "miniz.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "esp_heap_caps.h"
#endif
#include "freertos/task.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { SOURCE_MAX=CB_RAW_BOOK_BYTES_MAX,FONT_BYTES=CB_RAW_READER_FONT_BYTES };
enum { FONT_CACHE_BITS=7,FONT_CACHE_COUNT=1<<FONT_CACHE_BITS };
typedef struct {
    uint16_t code;
#ifdef CB_BOARD_V3_NON_TOUCH
    uint8_t bits[112];
#else
    uint8_t bits[32];
#endif
} font_glyph_t;
typedef enum { FONT_VERIFIED,FONT_BAD_DIGEST,FONT_IO_ERROR } font_check_t;
static atomic_bool scan_requested=true;
static atomic_bool scan_failed;
static _Atomic(const char *) notice="";
static _Atomic(const char *) import_notice="";
static _Atomic(const char *) font_state="unknown";
static const char font_sha[]=CB_RAW_READER_FONT_SHA;
/* Only the local import worker uses the verified source for a scan. */
static bool font_verified;
static cb_media_t font_medium;
#ifdef CB_BOARD_V3_NON_TOUCH
enum { TF_INDEX_IDLE, TF_INDEX_FONTS, TF_INDEX_LISTING, TF_INDEX_HASH,
       TF_INDEX_PAGINATE, TF_INDEX_PUBLISH, TF_INDEX_MARKER, TF_INDEX_PAGE_BITS=11 };
static atomic_uint tf_index_state,tf_index_updated;
static void tf_index_touch(void){atomic_store(&tf_index_updated,(unsigned)cb_now());}
static void tf_index_progress(unsigned phase,unsigned pages){
    tf_index_touch();
    atomic_store(&tf_index_state,(phase<<TF_INDEX_PAGE_BITS)|pages);
}
void cb_raw_usb_index_status(cJSON *out){
    static const char *const phases[]={"idle","fonts","listing","hash","paginate","publish","marker"};
    const unsigned state=atomic_load(&tf_index_state);
    const unsigned updated=atomic_load(&tf_index_updated);
    const unsigned phase=state>>TF_INDEX_PAGE_BITS;
    cJSON *index=cJSON_AddObjectToObject(out,"tfIndex");
    if(!index)return;
    cJSON_AddStringToObject(index,"phase",phases[phase]);
    cJSON_AddNumberToObject(index,"pages",state&((1u<<TF_INDEX_PAGE_BITS)-1));
    cJSON_AddNumberToObject(index,"elapsedMs",phase?(unsigned)cb_now()-updated:0);
}
#else
#define tf_index_progress(phase,pages) ((void)0)
#define tf_index_touch() ((void)0)
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
enum { FONT_DMA_CHUNK=4096, FONT_DMA_SMALL_CHUNK=2048,
       FONT_DMA_RESERVE=2048, FONT_FALLBACK_CHUNK=1024 };
typedef struct {
    const char *name,*sha,*magic;
    unsigned size;
    uint16_t left,right,hang,top,bottom;
    uint8_t pixels;
} sharp_font_t;
static const sharp_font_t sharp_fonts[]={
    {CB_RAW_SHARP_FONT_NAME,CB_RAW_SHARP_FONT_SHA,"CBFONT2",CB_RAW_SHARP_FONT_BYTES,32,496,512,124,664,24},
    {CB_RAW_LARGE_FONT_NAME,CB_RAW_LARGE_FONT_SHA,"CBFONT3",CB_RAW_LARGE_FONT_BYTES,16,508,520,104,700,28},
};
enum { SHARP_FONT_COUNT=sizeof(sharp_fonts)/sizeof(sharp_fonts[0]) };
static atomic_uint sharp_verified;
unsigned cb_raw_sharp_fonts_ready(void){
    return (cb_media_ready(CB_MEDIA_TF)?sharp_verified:0)|(cb_system_reader_font_ready()?(2u|CB_RAW_SYSTEM_FONT_READY):0u);
}
bool cb_raw_sharp_font_ready(void){return cb_raw_sharp_fonts_ready()!=0;}
void cb_raw_sharp_font_invalidate_locked(void){sharp_verified=0;cb_raw_scan_request();}
#endif
const char *cb_raw_status(void){const char *state=notice;return *state?state:import_notice;}
const char *cb_raw_import_status(void){return import_notice;}
const char *cb_raw_font_state(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    const char *system=cb_system_reader_font_state();
    if(system)return system;
    unsigned sharp=cb_raw_sharp_fonts_ready();
    if(sharp&2u)return "tf_28_ready";
    if(sharp&1u)return "tf_24_ready";
#endif
    return font_state;
}
void cb_raw_scan_request(void){scan_requested=true;}
void cb_raw_shelf_opened(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Boot, card recovery and every USB commit already enqueue a scan. */
    if(scan_failed)cb_raw_scan_request();
#else
    cb_raw_scan_request();
#endif
}
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
static _Atomic(TaskHandle_t) import_worker;
#endif
static bool ready(void){
    if(cb_power_shutting_down()||!cb_media_ready(CB_MEDIA_TF))return false;
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
    /* A press racing one admitted file operation must not discard the book.
       The same worker pauses before its next operation, outside the mutex. */
    if(xTaskGetCurrentTaskHandle()==import_worker)return true;
#endif
    return !cb_record_active;
}
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
static bool import_io_deferred(void){
    return !cb_power_shutting_down()&&cb_media_ready(CB_MEDIA_TF)&&
           (cb_usb_tf_books_indexing_deferred()||cb_rec_pressed||cb_record_active||
            cb_audio_unsaved||cb_books_foreground_pending());
}
#endif
static void import_io_turn(void){
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
    if(xTaskGetCurrentTaskHandle()!=import_worker)return;
    while(import_io_deferred())vTaskDelay(pdMS_TO_TICKS(20));
#endif
}
static void lock_fs(void){
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
    if(xTaskGetCurrentTaskHandle()==import_worker){
        for(;;){
            import_io_turn();
            xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
            /* A foreground request may arrive while the importer is waiting. */
            if(!import_io_deferred())return;
            xSemaphoreGive(cb_fs_lock);
        }
    }
#endif
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
}
static void unlock_fs(void){xSemaphoreGive(cb_fs_lock);}
typedef struct staged_file {struct staged_file *next;char name[72];size_t bytes,offset;} staged_file_t;
enum { INDEX_BLOCK=4096, EDITION_LIMIT=196608 };
static const char page_spool[]="tmp/ri-pages.part";
/* Fixed short FAT names keep pagination independent of the directory size. */
static const char asset_spool[]="tmp/riassets.bin",publish_scratch[]="tmp/riasset.bin";
typedef struct {
    char path[272],id[40],revision[65],version[65];size_t size;
    cJSON *root,*edition,*pages,*starts,*toc,*labels;
    uint8_t *frame,*compressed;
    font_glyph_t *font_cache;
#ifdef CB_BOARD_V3_NON_TOUCH
    bool system_font;
#endif
    font_glyph_t *book_glyphs;
    unsigned glyph_count;
    tdefl_compressor *encoder;
    unsigned chapter,page_count,total,x,y;
    const char *failure;
    bool installed;
    staged_file_t *staged;
    size_t staged_bytes;
    char *index_block;
    size_t index_written,index_used;
} import_t;
static void hex(const uint8_t bytes[32],char out[65]){
    for(unsigned i=0;i<32;i++)sprintf(out+2*i,"%02x",bytes[i]);
}
static void hash(const void *data,size_t bytes,char out[65]){
    uint8_t value[32];mbedtls_sha256(data,bytes,value,0);hex(value,out);
}
static bool source_read(void *context,size_t offset,void *out,size_t bytes){
    import_t *s=context;uint8_t *target=out;
    while(bytes){
        size_t n=bytes<8192?bytes:8192;
        import_io_turn();if(!ready())return false;
        lock_fs();bool ok=cb_media_read_locked(CB_MEDIA_TF,s->path,offset,target,n);unlock_fs();
        if(!ok)return false;
        offset+=n;target+=n;bytes-=n;
    }
    return true;
}
static bool file_hash(import_t *s,char out[65],bool indexing){
    mbedtls_sha256_context ctx;mbedtls_sha256_init(&ctx);mbedtls_sha256_starts(&ctx,0);
    uint8_t *buffer=malloc(8192);bool ok=buffer!=NULL;
    for(size_t p=0;ok&&p<s->size;p+=8192){
        size_t n=s->size-p;if(n>8192)n=8192;
        ok=source_read(s,p,buffer,n)&&!mbedtls_sha256_update(&ctx,buffer,n);
        if(ok&&indexing)tf_index_touch();
    }
    uint8_t digest[32];if(ok){ok=!mbedtls_sha256_finish(&ctx,digest);if(ok)hex(digest,out);}
    free(buffer);mbedtls_sha256_free(&ctx);return ok;
}
#ifdef CB_BOARD_V3_NON_TOUCH
typedef struct {const uint8_t *data;size_t bytes;} expected_file_t;
static bool compare_stream(FILE *file,void *context){
    const expected_file_t *expected=context;
    uint8_t *chunk=malloc(4096);bool ok=chunk!=NULL;
    for(size_t at=0;ok&&at<expected->bytes;at+=4096){
        size_t n=expected->bytes-at;if(n>4096)n=4096;
        ok=fread(chunk,1,n,file)==n&&!memcmp(chunk,expected->data+at,n);
    }
    free(chunk);return ok&&fgetc(file)==EOF&&!ferror(file);
}
#endif
static bool matches_locked(const char *path,const void *data,size_t bytes){
#ifdef CB_BOARD_V3_NON_TOUCH
    expected_file_t expected={data,bytes};
    return cb_media_tf_reader_locked(path,compare_stream,&expected);
#else
    uint8_t *buf=malloc(4096);bool ok=buf!=NULL;
    for(size_t i=0;ok&&i<bytes;i+=4096){
        size_t n=bytes-i;if(n>4096)n=4096;
        ok=cb_media_read_locked(CB_MEDIA_TF,path,i,buf,n)&&!memcmp(buf,(const uint8_t *)data+i,n);
    }
    free(buf);return ok;
#endif
}
static bool immutable_locked(const char *path,const void *data,size_t bytes){
    int64_t existing=cb_media_size_locked(CB_MEDIA_TF,path);
    bool ok=existing==(int64_t)bytes;
    if(!ok&&existing<0&&cb_media_free_locked(CB_MEDIA_TF)>=bytes+65536)
        ok=cb_media_atomic_locked(CB_MEDIA_TF,path,data,bytes);
    return ok&&matches_locked(path,data,bytes);
}
static bool stage(import_t *s,const char *name,const void *data,size_t bytes){
    for(staged_file_t *f=s->staged;f;f=f->next)if(!strcmp(f->name,name))return true;
    lock_fs();
    if(cb_media_free_locked(CB_MEDIA_TF)<bytes+65536){
        char path[96];snprintf(path,sizeof(path),"books/%s",name);
        bool present=cb_media_size_locked(CB_MEDIA_TF,path)==(int64_t)bytes&&matches_locked(path,data,bytes);
        unlock_fs();return present;
    }
    bool ok=cb_media_write_locked(CB_MEDIA_TF,asset_spool,s->staged_bytes,data,bytes,!s->staged_bytes);
    unlock_fs();if(!ok)return false;
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
    staged_file_t *f=heap_caps_calloc(1,sizeof(*f),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    staged_file_t *f=calloc(1,sizeof(*f));
#endif
    if(!f)return false;
    snprintf(f->name,sizeof(f->name),"%s",name);f->bytes=bytes;f->offset=s->staged_bytes;
    f->next=s->staged;s->staged=f;s->staged_bytes+=bytes;return true;
}
static bool publish_files(import_t *s){
    for(staged_file_t *f=s->staged;f;f=f->next){
        import_io_turn();if(!ready())return false;
        char to[96],digest[65];snprintf(to,sizeof(to),"books/%s",f->name);
        uint8_t *data=malloc(f->bytes);if(!data)return false;
        lock_fs();bool ok=cb_media_read_locked(CB_MEDIA_TF,asset_spool,f->offset,data,f->bytes);unlock_fs();
        if(ok){hash(data,f->bytes,digest);ok=!strncmp(f->name,digest,64);}
        if(!ok){free(data);return false;}
        lock_fs();
        int64_t size=cb_media_size_locked(CB_MEDIA_TF,to);
        if(size>=0)ok=size==(int64_t)f->bytes&&matches_locked(to,data,f->bytes);
        else{
            /* Work backwards so a nearly full card can reclaim the published
               tail before allocating the next immutable file. */
            if(cb_media_free_locked(CB_MEDIA_TF)<f->bytes+65536)
                ok=cb_media_tf_shrink_locked(asset_spool,f->offset)&&cb_media_free_locked(CB_MEDIA_TF)>=f->bytes+65536;
            if(ok)ok=cb_media_write_locked(CB_MEDIA_TF,publish_scratch,0,data,f->bytes,true)&&
                matches_locked(publish_scratch,data,f->bytes)&&cb_media_rename_locked(CB_MEDIA_TF,publish_scratch,to);
        }
        unlock_fs();free(data);if(!ok)return false;
        tf_index_touch();
    }
    return true;
}
static void discard_staging(import_t *s){
    while(s->staged){
        staged_file_t *f=s->staged;s->staged=f->next;free(f);
    }
    lock_fs();cb_media_remove_locked(CB_MEDIA_TF,asset_spool);cb_media_remove_locked(CB_MEDIA_TF,publish_scratch);unlock_fs();
}
#ifdef CB_BOARD_V3_NON_TOUCH
/* On-device stdio refills a private buffer even for large fread() calls.
   Use the existing open descriptor directly so FatFs sees the DMA buffer. */
static int font_file_read(FILE *file,void *out,size_t bytes){
#ifdef ESP_PLATFORM
    errno=0;
    int got=(int)read(fileno(file),out,bytes);
    /* FatFs can return copied bytes along with a later sector error.
       A resource failure such as ENOMEM doesn't imply a missing card. */
    if(got<(int)bytes&&(errno==EIO||errno==ENODEV||errno==ENXIO||errno==ETIMEDOUT))
        cb_spi_card_failed();
    return got;
#else
    return (int)fread(out,1,bytes,file);
#endif
}
static bool font_file_seek(FILE *file,unsigned offset){
#ifdef ESP_PLATFORM
    return lseek(fileno(file),(off_t)offset,SEEK_SET)==(off_t)offset;
#else
    return fseek(file,(long)offset,SEEK_SET)==0;
#endif
}
typedef struct {
    mbedtls_sha256_context *sha;
    uint8_t *buffer;
    size_t length;
    bool copy;
} font_stream_t;
static bool digest_font_stream(FILE *file,void *context){
    const font_stream_t *stream=context;
    for(size_t offset=0;offset<stream->length;){
        if(!ready())return false;
        /* Keep DMA memory only for one chunk, so it is available to REC
           and the display while the background importer waits. Reserve a
           contiguous block for the nested FatFs and SDSPI transfers. */
        size_t limit=FONT_DMA_CHUNK;
        const unsigned caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA;
        const size_t largest=heap_caps_get_largest_free_block(caps);
        uint8_t *dma=largest>=limit+FONT_DMA_RESERVE?heap_caps_malloc(limit,caps):NULL;
        if(!dma){
            limit=FONT_DMA_SMALL_CHUNK;
            if(largest>=limit+FONT_DMA_RESERVE)dma=heap_caps_malloc(limit,caps);
        }
        uint8_t *buffer=dma?dma:stream->buffer;
        if(!dma)limit=FONT_FALLBACK_CHUNK;
        size_t bytes=stream->length-offset;
        if(bytes>limit)bytes=limit;
        if(font_file_read(file,buffer,bytes)!=(int)bytes||
           (stream->copy&&!cb_media_write_locked(CB_MEDIA_INTERNAL,"tmp/reader-font.part",
                                                 offset,buffer,bytes,offset==0))){
            free(dma);return false;
        }
        unlock_fs();
        bool ok=!mbedtls_sha256_update(stream->sha,buffer,bytes);
        free(dma);
        if(ok){
            tf_index_touch();
            vTaskDelay(1); /* Let waiting display and status work run with the filesystem unlocked. */
        }
        lock_fs();
        if(!ok)return false;
        offset+=bytes;
    }
    uint8_t trailer;
    return ready()&&font_file_read(file,&trailer,1)==0;
}
#endif
/* Supplying the exact setup font on a card is the provisioning gesture.
 * Publish only after a full readback, preserving room for local audio. */
static font_check_t font_digest(cb_media_t medium,const char *path,uint8_t *buffer,bool copy,
                                size_t length,const char *expected){
    mbedtls_sha256_context ctx;mbedtls_sha256_init(&ctx);mbedtls_sha256_starts(&ctx,0);
    bool ok=true;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(medium==CB_MEDIA_TF){
        font_stream_t stream={.sha=&ctx,.buffer=buffer,.length=length,.copy=copy};
        lock_fs();
        ok=ready()&&cb_media_tf_stream_locked(path,digest_font_stream,&stream);
        unlock_fs();
    }else
#endif
    for(size_t offset=0;ok&&offset<length;offset+=8192){
        size_t n=length-offset;if(n>8192)n=8192;
        lock_fs();ok=ready()&&cb_media_read_locked(medium,path,offset,buffer,n);
        if(ok&&copy)ok=cb_media_write_locked(CB_MEDIA_INTERNAL,"tmp/reader-font.part",offset,buffer,n,offset==0);
        unlock_fs();
        if(ok)ok=!mbedtls_sha256_update(&ctx,buffer,n);
        if(ok){
            tf_index_touch();
#ifdef CB_BOARD_V3_NON_TOUCH
            vTaskDelay(1);
#endif
        }
    }
    char actual[65];uint8_t digest[32];
    if(ok)ok=!mbedtls_sha256_finish(&ctx,digest);
    mbedtls_sha256_free(&ctx);
    if(!ok)return FONT_IO_ERROR;
    hex(digest,actual);return strcmp(actual,expected)?FONT_BAD_DIGEST:FONT_VERIFIED;
}
static void select_font(cb_media_t medium){
    font_medium=medium;font_verified=true;
    font_state=medium==CB_MEDIA_INTERNAL?"internal_ready":"card_only";
}
static void prepare_font(void){
    if(!strcmp(font_state,"internal_ready"))return;
    uint8_t *buf=malloc(8192);if(!buf)return;
    lock_fs();bool internal=cb_media_size_locked(CB_MEDIA_INTERNAL,"reader-font.bin")==FONT_BYTES;
    int64_t card=cb_media_size_locked(CB_MEDIA_TF,"reader-font.bin");unlock_fs();
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Existing compatibility fonts are verified only when pagination needs
     * them. A verified card fallback can repair a failed internal copy. */
    if(card!=FONT_BYTES||(internal&&!font_verified)){
        if(!font_verified)font_state=internal?"unknown":card<0?"missing":"invalid";
        free(buf);return;
    }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
    tf_index_progress(TF_INDEX_FONTS,0);
#else
    if(internal&&font_digest(CB_MEDIA_INTERNAL,"reader-font.bin",buf,false,FONT_BYTES,font_sha)==FONT_VERIFIED)select_font(CB_MEDIA_INTERNAL);
    else if(card!=FONT_BYTES)font_state=card<0?"missing":"invalid";
    else
#endif
    {
        bool room=false;
        lock_fs();
        if(cb_media_ready(CB_MEDIA_INTERNAL)){
            cb_media_remove_locked(CB_MEDIA_INTERNAL,"tmp/reader-font.part");
            room=cb_media_free_locked(CB_MEDIA_INTERNAL)>FONT_BYTES+262144+65536;
        }
        unlock_fs();font_state="preparing";
        font_check_t check=font_digest(CB_MEDIA_TF,"reader-font.bin",buf,room,FONT_BYTES,font_sha);
        if(check==FONT_VERIFIED){
            select_font(CB_MEDIA_TF);
            if(room&&font_digest(CB_MEDIA_INTERNAL,"tmp/reader-font.part",buf,false,FONT_BYTES,font_sha)==FONT_VERIFIED){
                lock_fs();if(cb_media_rename_locked(CB_MEDIA_INTERNAL,"tmp/reader-font.part","reader-font.bin"))select_font(CB_MEDIA_INTERNAL);unlock_fs();
            }
        }else font_state="invalid";
        lock_fs();cb_media_remove_locked(CB_MEDIA_INTERNAL,"tmp/reader-font.part");unlock_fs();
    }
    free(buf);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void prepare_sharp_font(void){
    uint8_t *buffer=NULL;
    for(unsigned i=SHARP_FONT_COUNT;i>0;){
        const unsigned index=--i,bit=1u<<index;
        if(sharp_verified&bit)continue;
        const sharp_font_t *font=&sharp_fonts[index];
        lock_fs();
        bool present=cb_media_size_locked(CB_MEDIA_TF,font->name)==font->size;
        unlock_fs();
        if(!present)continue;
        if(!buffer)buffer=malloc(FONT_FALLBACK_CHUNK);
        if(!buffer)break;
        if(font_digest(CB_MEDIA_TF,font->name,buffer,false,font->size,font->sha)==FONT_VERIFIED){
            lock_fs();
            bool published=ready();
            if(published)atomic_fetch_or(&sharp_verified,bit);
            unlock_fs();
            if(published)cb_books_sharp_atlas_published();
        }else if(cb_record_active){cb_raw_scan_request();break;}
    }
    free(buffer);
}
#endif
static bool verify_font_for_glyphs(import_t *s){
    if(font_verified)return true;
    uint8_t *buffer=malloc(8192);
    if(!buffer){s->failure="Reader font buffer unavailable";return false;}
    bool invalid=false,io_error=false;
    for(cb_media_t medium=CB_MEDIA_INTERNAL;medium<=CB_MEDIA_TF;medium++){
        lock_fs();int64_t length=cb_media_size_locked(medium,"reader-font.bin");unlock_fs();
        if(length!=FONT_BYTES){invalid|=length>=0;continue;}
        font_check_t check=font_digest(medium,"reader-font.bin",buffer,false,FONT_BYTES,font_sha);
        if(check==FONT_VERIFIED){select_font(medium);break;}
        invalid|=check==FONT_BAD_DIGEST;
        io_error|=check==FONT_IO_ERROR;
    }
    free(buffer);
    if(font_verified)return true;
    font_state=io_error||invalid?"invalid":"missing";
    s->failure=io_error?"Reader font read failed":invalid?"Reader font checksum or size invalid":"Copy reader-font.bin to Continue";
    return false;
}
static const uint8_t *font_bits(import_t *s,uint16_t code){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!s->system_font)
#endif
    if(!verify_font_for_glyphs(s))return NULL;
    unsigned lo=0,hi=s->glyph_count;
    while(lo<hi){
        unsigned mid=lo+(hi-lo)/2;
        if(s->book_glyphs[mid].code<code)lo=mid+1;else hi=mid;
    }
    if(lo<s->glyph_count&&s->book_glyphs[lo].code==code)return s->book_glyphs[lo].bits;
    if(!s->font_cache)s->font_cache=calloc(FONT_CACHE_COUNT,sizeof(*s->font_cache));
    if(!s->font_cache){s->failure="Reader font cache unavailable";return NULL;}
    unsigned index=((uint32_t)code*UINT32_C(2654435761))>>(32-FONT_CACHE_BITS);
    font_glyph_t *entry=&s->font_cache[index];
    if(entry->code!=code){
        lock_fs();
        bool ok;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(s->system_font)ok=cb_system_reader_font_glyph_locked(code,entry->bits);
        else
#endif
        ok=ready()&&cb_media_read_locked(font_medium,"reader-font.bin",8+32u*code,entry->bits,32);
        unlock_fs();
        if(!ok){s->failure="Reader font glyph read failed";return NULL;}
        entry->code=code;
    }
    return entry->bits;
}
static unsigned utf8(const unsigned char *p,size_t avail,uint32_t *code){
    if(!avail)return 0;
    unsigned n=*p<128?1:*p<194?0:*p<224?2:*p<240?3:*p<=244?4:0;
    if(!n||n>avail)return 0;
    uint32_t cp=n==1?*p:*p&((1u<<(7-n))-1);
    for(unsigned i=1;i<n;i++){if((p[i]&192)!=128)return 0;cp=(cp<<6)|(p[i]&63);}
    if(!cp||(n==3&&cp<2048)||(n==4&&cp<65536)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return 0;
    *code=cp;return n;
}
static bool private_use_codepoint(uint32_t cp){return cp>=0xe000&&cp<=0xf8ff;}
#ifdef CB_BOARD_V3_NON_TOUCH
enum { SHARP_STRIDE=66, SHARP_MAX_GLYPHS=600, SHARP_IO_MS=850,
       SHARP_SECTOR_BYTES=512, SHARP_WINDOW_BYTES=1024 };
typedef struct {uint16_t code;uint8_t bits[112];} sharp_glyph_t;
typedef struct {
    uint8_t *frame;
    const char *text;
    sharp_glyph_t *cache;
    unsigned glyph_count;
    const sharp_font_t *font;
    uint64_t deadline;
    unsigned pitch,letter_gap;
    bool native,strong,custom,reinforce,system;
} sharp_page_t;

static bool closing_punctuation(uint32_t cp){
    static const uint16_t closing[]={
        0x2019,0x201d,0x2026,0x3001,0x3002,0x3009,0x300b,0x300d,0x300f,
        0x3011,0x3015,0xff01,0xff05,0xff09,0xff0c,0xff0e,0xff1a,0xff1b,0xff1f,0xff3d,0xff5d
    };
    if(cp<0x2000)return false;
    for(unsigned i=0;i<sizeof(closing)/sizeof(closing[0]);i++)if(cp==closing[i])return true;
    return false;
}
static bool sharp_io_allowed(const sharp_page_t *page){
    return !cb_rec_pressed&&(page->system||ready())&&cb_now()<page->deadline;
}
static int glyph_order(const void *a,const void *b){
    return (int)*(const uint16_t *)a-(int)*(const uint16_t *)b;
}
/* Read nearby cells together without crossing a sector that holds no needed
   glyph. Preserve forward seeks and paint the page entirely from RAM. */
static bool read_page_glyphs(FILE *file,sharp_page_t *page,uint16_t *codes){
    unsigned count=0;
    bool has_private=false,has_square=false;
    size_t bytes=strlen(page->text);
    for(size_t pos=0;pos<bytes;){
        uint32_t cp;unsigned used=utf8((const unsigned char *)page->text+pos,bytes-pos,&cp);
        if(!used)return false;
        if(cp>65535){if(!page->system)return false;cp=0x25a1;}
        pos+=used;
        if(cp==0x3000||cp==0xfeff||cp<=(page->custom?32u:126u))continue;
        if(count==SHARP_MAX_GLYPHS)return false;
        codes[count++]=(uint16_t)cp;
        has_private|=private_use_codepoint(cp);
        has_square|=cp==0x25a1;
    }
    if((has_private||(page->system&&count))&&!has_square){
        if(count==SHARP_MAX_GLYPHS)return false;
        codes[count++]=0x25a1;
    }
    qsort(codes,count,sizeof(*codes),glyph_order);
    unsigned unique=0;
    for(unsigned i=0;i<count;i++)if(!i||codes[i]!=codes[i-1])codes[unique++]=codes[i];
    if(!unique)return true;
    page->cache=heap_caps_malloc(unique*sizeof(*page->cache),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!page->cache)return false;
    if(page->system){
        for(unsigned i=0;i<unique;i++){
            page->cache[i].code=codes[i];
            if(!sharp_io_allowed(page)||!cb_system_reader_font_glyph_locked(codes[i],page->cache[i].bits))return false;
        }
        page->glyph_count=unique;
        return true;
    }
    unsigned width=page->font->pixels,cell=width*((width+7)/8);
    uint8_t *window=heap_caps_malloc(SHARP_WINDOW_BYTES,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA);
    const bool direct=window!=NULL;
    if(!window)window=heap_caps_malloc(SHARP_WINDOW_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    bool loaded=true;
    for(unsigned i=0;i<unique;){
        const unsigned offset=8u+cell*codes[i];
        const unsigned start=direct?offset&~(SHARP_SECTOR_BYTES-1u):offset;
        unsigned end=offset+cell,next=i+1;
        while(window&&next<unique){
            const unsigned candidate=8u+cell*codes[next];
            if(candidate+cell-start>SHARP_WINDOW_BYTES||
               candidate/SHARP_SECTOR_BYTES>(end-1)/SHARP_SECTOR_BYTES+1)break;
            end=candidate+cell;
            next++;
        }
        const bool buffered=direct||next>i+1;
        uint8_t *data=buffered?window:page->cache[i].bits;
        if(direct){
            end=(end+SHARP_SECTOR_BYTES-1u)&~(SHARP_SECTOR_BYTES-1u);
            if(end>page->font->size)end=page->font->size;
        }
        const unsigned bytes=end-start;
        if(!sharp_io_allowed(page)||!font_file_seek(file,start)||
           !sharp_io_allowed(page)||font_file_read(file,data,bytes)!=(int)bytes){
            loaded=false;
            break;
        }
        for(;i<next;i++){
            page->cache[i].code=codes[i];
            if(buffered)memcpy(page->cache[i].bits,window+(8u+cell*codes[i]-start),cell);
        }
    }
    free(window);
    if(loaded)page->glyph_count=unique;
    return loaded;
}
static bool sharp_glyph(sharp_page_t *page,uint32_t cp,unsigned x,unsigned y){
    if(cp==9||cp==32||cp==0x3000||cp==0xfeff)return true;
    if(cp<127&&!page->custom){
        if(cp>=32){char ascii[2]={(char)cp,0};cb_ui_ascii_text(page->frame,ascii,x,y+page->font->pixels-24);page->native|=page->system;}
        return true;
    }
    uint16_t key=(uint16_t)(cp>65535?0x25a1:cp);
    const sharp_glyph_t *glyph=page->glyph_count?bsearch(&key,page->cache,page->glyph_count,sizeof(*glyph),glyph_order):NULL;
    if(!glyph)return false;
    const unsigned pixels=page->font->pixels;
    const bool smaller=page->system&&pixels==24;
    const unsigned stride=page->system?4:(pixels+7)/8;
    const bool reinforce=page->reinforce&&
        ((cp>=0x3400&&cp<=0x4dbf)||(cp>=0x4e00&&cp<=0x9fff)||(cp>=0xf900&&cp<=0xfaff));
    bool ink=false;
    for(unsigned dy=0;dy<pixels;dy++){
        const uint8_t *row=glyph->bits+(smaller?dy*7/6:dy)*stride;
        uint8_t *out=page->frame+(y+dy)*SHARP_STRIDE;
        for(unsigned dx=0;dx<pixels;dx++){
            const unsigned sx=smaller?dx*7/6:dx;
            if(!(row[sx/8]&(128u>>(sx%8))))continue;
            out[(x+dx)/8]&=(uint8_t)~(128u>>((x+dx)%8));
            /* Check the original glyph so a one-pixel gap stays open. */
            if((page->strong&&dx+1<pixels)||(reinforce&&dx+2<pixels&&
               !(row[(dx+1)/8]&(128u>>((dx+1)%8)))&&!(row[(dx+2)/8]&(128u>>((dx+2)%8)))))
                out[(x+dx+1)/8]&=(uint8_t)~(128u>>((x+dx+1)%8));
            ink=true;
        }
    }
    /* The published page already represents an unavailable publisher glyph
       with a square. Preserve that one cell without degrading the whole page. */
    if(!ink&&key!=0x25a1&&(page->system||private_use_codepoint(cp)))return sharp_glyph(page,0x25a1,x,y);
    page->native|=ink;
    return ink;
}
/* Measure from the same wrapping rules before opening the larger atlas. The
 * full immutable excerpt must fit; only then may the extra margins be used. */
static bool sharp_layout(sharp_page_t *page,bool paint){
    const sharp_font_t *font=page->font;
    const unsigned char *text=(const unsigned char *)page->text;
    size_t bytes=strlen(page->text);
    unsigned x=font->left,y=font->top,last_y=y;
    for(size_t offset=0;offset<bytes;){
        if(paint&&!sharp_io_allowed(page))return false;
        uint32_t cp;unsigned size=utf8(text+offset,bytes-offset,&cp);
        if(!size||(cp>65535&&!page->system))return false;
        offset+=size;
        if(cp=='\r')continue;
        if(cp=='\n'){x=font->left;y+=page->pitch;continue;}
        unsigned width=cp=='\t'?32:cp<128&&!page->custom?16:font->pixels;
        unsigned advance=width+page->letter_gap;
        unsigned right=cp>32&&cp<127&&!page->custom?496:font->right;
        if(x+advance>right&&!(x<=right&&x+advance<=font->hang&&closing_punctuation(cp))){
            x=font->left;y+=page->pitch;
        }
        if(y+font->pixels>font->bottom)return false;
        if(paint&&!sharp_glyph(page,cp,x,y))return false;
        x+=advance;last_y=y;
    }
    if(paint)return page->native&&sharp_io_allowed(page);
    if(page->custom||font->pixels==24)return true;
    unsigned steps=(last_y-font->top)/page->pitch;
    unsigned pitch=steps?(font->bottom-font->top-font->pixels)/steps:36;
    const unsigned max_pitch=font->bottom>700?40:36;
    page->pitch=pitch>max_pitch?max_pitch:pitch;
    return true;
}
static bool sharp_draw(FILE *file,void *context){
    sharp_page_t *page=context;
    const sharp_font_t *font=page->font;
    char header[8];
    if(!sharp_io_allowed(page)||(file&&(font_file_read(file,header,sizeof(header))!=sizeof(header)||
       memcmp(header,font->magic,8))))return false;
    /* The display worker shares its stack with the filesystem and SD driver. */
    uint16_t *codes=heap_caps_malloc(SHARP_MAX_GLYPHS*sizeof(*codes),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!codes)return false;
    bool loaded=read_page_glyphs(file,page,codes);
    free(codes);
    if(!loaded)return false;
    memset(page->frame+font->top*SHARP_STRIDE,0xff,(font->bottom-font->top)*SHARP_STRIDE);
    return sharp_layout(page,true);
}
static bool sharp_render(sharp_page_t *page){
    return page->system?sharp_draw(NULL,page):cb_media_tf_reader_locked(page->font->name,sharp_draw,page);
}
static bool sharp_profile(sharp_page_t *page,sharp_font_t *font,unsigned code,bool fullscreen){
    if(!code||!cb_reader_typography_valid(code))return false;
    unsigned bits=code-1,index=bits&1u;
    *font=sharp_fonts[index];
    font->top=104;font->bottom=fullscreen?780:700;
    font->left=16+8*(bits>>7);font->right=528-font->left;
    unsigned hang=font->right+12;font->hang=hang>520?520:hang;
    page->font=font;
    page->system=index==1&&cb_system_reader_font_ready();
    page->pitch=font->pixels+3+((bits>>4)&7u);
    page->letter_gap=(bits>>2)&3u;page->strong=(bits&2u)!=0;page->custom=true;
    return sharp_layout(page,false);
}
static unsigned sharp_attempt(sharp_page_t *page,const uint8_t *original){
    if(!sharp_io_allowed(page))return 0;
    const sharp_font_t *font=page->font;
    bool ok=sharp_render(page);
    free(page->cache);page->cache=NULL;page->glyph_count=0;page->native=false;
    if(ok)return font->pixels;
    const unsigned start=font->top*SHARP_STRIDE;
    memcpy(page->frame+start,original+start,(font->bottom-font->top)*SHARP_STRIDE);
    return 0;
}
unsigned cb_raw_sharp_page_locked(uint8_t *frame,const uint8_t *original,const char *excerpt,
                                  unsigned typography,bool fullscreen,bool *custom,unsigned *awaiting){
    if(custom)*custom=false;
    if(awaiting)*awaiting=0;
    const unsigned verified=cb_raw_sharp_fonts_ready();
    if((!verified&&!awaiting)||cb_rec_pressed)return 0;
    const uint64_t deadline=cb_now()+SHARP_IO_MS;
    sharp_page_t page={.frame=frame,.text=excerpt,.deadline=deadline};
    sharp_font_t preferred;
    bool attempted=false;
    if(sharp_profile(&page,&preferred,typography,fullscreen)){
        const unsigned bit=preferred.pixels==28?2u:1u;
        if(verified&bit){
            attempted=true;
            unsigned pixels=sharp_attempt(&page,original);
            if(pixels){if(custom)*custom=true;return pixels;}
        }else if(awaiting)*awaiting=bit;
    }
    const bool system=cb_system_reader_font_ready();
    for(unsigned i=SHARP_FONT_COUNT;i>0;){
        const unsigned index=--i,bit=1u<<index;
        const bool exact=(verified&bit)!=0;
        const bool internal=system&&(index==1||!exact);
        if(!exact&&!internal&&(attempted||!awaiting))continue;
        sharp_font_t font=sharp_fonts[index];
        if(fullscreen)font.bottom=780;
        page=(sharp_page_t){.frame=frame,.text=excerpt,.deadline=deadline,
                            .font=&font,.pitch=index?font.pixels:32,.reinforce=index!=0,.system=internal};
        if(!sharp_layout(&page,false))continue;
        if(!exact&&!internal){*awaiting|=bit;continue;}
        attempted=true;
        unsigned pixels=sharp_attempt(&page,original);
        if(pixels){
            if(awaiting&&!system&&pixels!=28)*awaiting|=CB_RAW_SYSTEM_FONT_READY;
            return pixels;
        }
    }
    if(awaiting&&!system)*awaiting|=CB_RAW_SYSTEM_FONT_READY;
    return 0;
}
bool cb_raw_native_title_locked(uint8_t *bitmap,const char *title){
    const unsigned verified=cb_raw_sharp_fonts_ready();
    if(!verified||cb_rec_pressed)return false;
    const bool system=cb_system_reader_font_ready();
    sharp_font_t font=sharp_fonts[system||!(verified&1u)?1:0];
    font.left=0;font.top=0;font.right=font.hang=464;font.bottom=32;
    /* Title bitmaps have room for one line. Truncate at a UTF-8 boundary. */
    char text[96];size_t bytes=strlen(title),pos=0;unsigned x=0;
    while(pos<bytes){
        uint32_t cp;unsigned used=utf8((const unsigned char *)title+pos,bytes-pos,&cp);
        if(!used||cp<32||(cp>65535&&!system))return false;
        x+=cp<128?16:font.pixels;
        if(x>464||pos+used>=sizeof(text))break;
        pos+=used;
    }
    if(!pos)return false;
    memcpy(text,title,pos);text[pos]=0;
    uint8_t *rows=heap_caps_malloc(32*SHARP_STRIDE,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!rows)return false;
    sharp_page_t page={.frame=rows,.text=text,.font=&font,.pitch=32,.deadline=cb_now()+300,.reinforce=true,
                       .system=system};
    bool ok=sharp_render(&page);
    if(ok)for(unsigned y=0;y<32;y++)memcpy(bitmap+y*58,rows+y*SHARP_STRIDE,58);
    free(page.cache);free(rows);return ok;
}
#endif
static unsigned import_cell(const import_t *s){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(s->system_font)return 28;
#else
    (void)s;
#endif
    return 24;
}
static bool glyph(import_t *s,uint32_t c,unsigned x,unsigned y){
    if(c==9||c==13||c==32||c==0x3000||c==0xfeff)return true;
    if(c<127){if(c>=32){char text[2]={(char)c,0};cb_ui_ascii_text(s->frame+8,text,x,y);}return true;}
    const unsigned cell=import_cell(s);
    const bool native=cell==28;
    if(c>65535){
        if(!native){s->failure="Unsupported character in book";return false;}
        c=0x25a1;
    }
    const uint8_t *bits=font_bits(s,(uint16_t)c);if(!bits)return false;
    static const uint8_t blank[112]={0};
    /* Keep unavailable scalars in the source and show a missing-glyph cell. */
    if((native||private_use_codepoint(c))&&!memcmp(bits,blank,native?112:32)){
        bits=font_bits(s,0x25a1);if(!bits)return false;
    }
    const unsigned stride=native?4:2;
    bool ink=false;
    for(unsigned dy=0;dy<cell;dy++){
        const uint8_t *row=bits+(native?dy:dy*2/3)*stride;
        for(unsigned dx=0;dx<cell;dx++){
            const unsigned sx=native?dx:dx*2/3;
            if(row[sx/8]&(128u>>(sx%8))){
                s->frame[8+(y+dy)*66+(x+dx)/8]&=(uint8_t)~(128>>((x+dx)%8));
                ink=true;
            }
        }
    }
    if(!ink)s->failure="Unsupported character in book";
    return ink;
}
static void clear_page(import_t *s){
    memcpy(s->frame,"CTF2\1\0\0\0",8);memset(s->frame+8,0xff,CB_FRAME_BYTES);s->x=32;s->y=124;
}
static bool encode_frame(import_t *s,char frame_hash[65],size_t *bytes){
    import_io_turn();
    if(s->page_count>=1024||!ready())return false;
    size_t input=CB_FRAME_WIRE_BYTES,packed=60000;
    if(tdefl_init(s->encoder,NULL,NULL,64|TDEFL_WRITE_ZLIB_HEADER)!=TDEFL_STATUS_OKAY||
        tdefl_compress(s->encoder,s->frame,&input,s->compressed,&packed,TDEFL_FINISH)!=TDEFL_STATUS_DONE||input!=CB_FRAME_WIRE_BYTES)return false;
    char path[96];hash(s->compressed,packed,frame_hash);
    snprintf(path,sizeof(path),"%s.ctz",frame_hash);
    *bytes=packed;return stage(s,path,s->compressed,packed);
}
static bool flush_index(import_t *s){
    if(!s->index_used)return true;
    lock_fs();
    bool ok=ready()&&cb_media_write_locked(CB_MEDIA_TF,page_spool,s->index_written,s->index_block,s->index_used,!s->index_written);
    unlock_fs();
    if(ok){s->index_written+=s->index_used;s->index_used=0;}
    return ok;
}
/* Keep only the current page object in RAM while the compressor is live. */
static bool append_spec(import_t *s,cJSON *page){
    char *json=cJSON_PrintUnformatted(page);cJSON_Delete(page);
    if(!json)return false;
    size_t n=strlen(json),separator=s->page_count!=0;
    bool ok=n+separator<=INDEX_BLOCK&&s->index_written+s->index_used+n+separator<EDITION_LIMIT;
    if(!ok)s->failure="Edition manifest too large";
    if(ok&&s->index_used+n+separator>INDEX_BLOCK)ok=flush_index(s);
    if(ok){
        if(separator)s->index_block[s->index_used++]=',';
        memcpy(s->index_block+s->index_used,json,n);s->index_used+=n;
        s->page_count++;
        tf_index_progress(TF_INDEX_PAGINATE,s->page_count);
    }
    cJSON_free(json);
    if(ok){
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
        if(s->page_count==1||s->page_count%16==0)
            printf("CB_METRIC {\"v\":1,\"kind\":\"book_index\",\"pages\":%u}\n",s->page_count);
#endif
        vTaskDelay(1);
    }
    return ok;
}
static bool save_page(import_t *s,const char *text,size_t n,unsigned start,unsigned end){
    char frame_hash[65],text_hash[65],path[140],chapter[32];size_t packed=0;
    if(end<=start||!encode_frame(s,frame_hash,&packed))return false;
    char *excerpt=malloc(n+1);if(!excerpt)return false;
    memcpy(excerpt,text,n);excerpt[n]=0;snprintf(chapter,sizeof(chapter),"ch_%u",s->chapter);
    cJSON *side=cJSON_CreateObject();
    cJSON_AddNumberToObject(side,"schema",1);cJSON_AddStringToObject(side,"bookId",s->id);
    cJSON_AddStringToObject(side,"frameSha256",frame_hash);cJSON_AddStringToObject(side,"sourceRevision",s->revision);
    cJSON_AddStringToObject(side,"chapterId",chapter);cJSON_AddNumberToObject(side,"startOffset",start);
    cJSON_AddNumberToObject(side,"endOffset",end);cJSON_AddStringToObject(side,"excerpt",excerpt);free(excerpt);
    char *json=cJSON_PrintUnformatted(side);cJSON_Delete(side);if(!json)return false;
    size_t text_bytes=strlen(json);hash(json,text_bytes,text_hash);snprintf(path,sizeof(path),"%s.txt",text_hash);
    bool ok=stage(s,path,json,text_bytes);cJSON_free(json);if(!ok)return false;
    cJSON *page=cJSON_CreateObject();if(!page)return false;
    cJSON_AddStringToObject(page,"kind","text");cJSON_AddNumberToObject(page,"chapter",s->chapter);
    cJSON_AddStringToObject(page,"sha256",frame_hash);cJSON_AddNumberToObject(page,"bytes",packed);
    cJSON_AddStringToObject(page,"sourceRevision",s->revision);cJSON_AddStringToObject(page,"chapterId",chapter);
    cJSON_AddNumberToObject(page,"startOffset",start);cJSON_AddNumberToObject(page,"endOffset",end);
    cJSON *side_spec=cJSON_AddObjectToObject(page,"text");cJSON_AddNumberToObject(side_spec,"schema",1);
    cJSON_AddStringToObject(side_spec,"sha256",text_hash);cJSON_AddNumberToObject(side_spec,"bytes",text_bytes);
    if(!append_spec(s,page))return false;
    s->total+=(unsigned)packed;return true;
}
static bool chapter(void *context,char *text,size_t n){
    import_t *s=context;size_t at=0,page_start=0;unsigned chars=0,start=0;
    cJSON_AddItemToArray(s->starts,cJSON_CreateNumber(s->page_count));
    char label[100];size_t first=0,used=0;
    while(first<n&&isspace((unsigned char)text[first]))first++;
    while(first+used<n&&used<sizeof(label)-4&&text[first+used]!='\n'){
        uint32_t cp;unsigned len=utf8((unsigned char *)text+first+used,n-first-used,&cp);if(!len)break;used+=len;
    }
    memcpy(label,text+first,used);label[used]=0;cJSON_AddItemToArray(s->labels,cJSON_CreateString(label));
    clear_page(s);
    while(at<n){
        uint32_t cp;unsigned used=utf8((unsigned char *)text+at,n-at,&cp);if(!used){s->failure="Expected UTF-8 source";return false;}
        unsigned advance=cp<128?16:import_cell(s);if(cp=='\t')advance=32;
        if(cp!='\n'&&s->x+advance>496){s->x=32;s->y+=32;}
        if(s->y+28>688||chars-start>=4000){
            if(!save_page(s,text+page_start,at-page_start,start,chars))return false;
            page_start=at;start=chars;clear_page(s);
        }
        if(cp=='\n'){s->x=32;s->y+=32;}
        else if(cp!='\r'){if(!glyph(s,cp,s->x,s->y))return false;s->x+=advance;}
        at+=used;chars++;
    }
    bool ok=at==page_start||save_page(s,text+page_start,at-page_start,start,chars);
    s->chapter++;return ok;
}
static bool contents_pages(import_t *s){
    for(unsigned base=0;base<s->chapter;base+=14){
        clear_page(s);cb_ui_ascii_text(s->frame+8,"Contents",32,116);
        for(unsigned row=0;row<14&&base+row<s->chapter;row++){
            char number[16];snprintf(number,sizeof(number),"%u.",base+row+1);
            unsigned y=162+32*row;cb_ui_ascii_text(s->frame+8,number,32,y);
            unsigned x=32+16*((unsigned)strlen(number)+1);const char *title=cJSON_GetStringValue(cJSON_GetArrayItem(s->labels,(int)(base+row)));
            if(!title)return false;
            size_t n=strlen(title);
            for(size_t at=0;at<n&&x<=472;){uint32_t cp;unsigned used=utf8((unsigned char *)title+at,n-at,&cp);
                if(!used||!glyph(s,cp,x,y))return false;
                at+=used;x+=cp<128?16:import_cell(s);}
        }
        char sha[65];size_t bytes;
        if(!encode_frame(s,sha,&bytes))return false;
        cJSON_AddItemToArray(s->toc,cJSON_CreateNumber(s->page_count));
        cJSON *page=cJSON_CreateObject();cJSON_AddStringToObject(page,"kind","toc");cJSON_AddNumberToObject(page,"chapter",base);
        cJSON_AddStringToObject(page,"sha256",sha);cJSON_AddNumberToObject(page,"bytes",bytes);
        if(!append_spec(s,page))return false;
        s->total+=(unsigned)bytes;
    }
    return true;
}
/* A Chinese novel repeatedly uses the same few thousand glyphs scattered
 * across a 2 MiB atlas. Read its occupied atlas blocks once for this import. */
static void preload_txt_glyphs(import_t *s,char *scratch){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(s->system_font)return;
#endif
    if(s->size<32768||!verify_font_for_glyphs(s))return;
    uint8_t *used=calloc(8192,1);if(!used)return;
    unsigned count=0;
    size_t offset=0;
    while(offset<s->size){
        size_t n=s->size-offset;if(n>8192)n=8192;
        if(!source_read(s,offset,scratch,n))goto done;
        size_t at=0;
        while(at<n){
            uint32_t cp;unsigned width=utf8((const unsigned char *)scratch+at,n-at,&cp);
            if(!width){if(n-at<=3&&offset+n<s->size)break;goto done;}
            at+=width;
            if(cp<127||cp>65535)continue;
            uint8_t bit=(uint8_t)(1u<<(cp%8));
            if(!(used[cp/8]&bit)){used[cp/8]|=bit;if(++count>3072)goto done;}
        }
        if(!at)goto done;
        offset+=at;
    }
    if(!count)goto done;
    s->book_glyphs=malloc(count*sizeof(*s->book_glyphs));
    if(!s->book_glyphs)goto done;
    for(unsigned base=0;base<65536;base+=128){
        if(!memcmp(used+base/8,(const uint8_t[16]){0},16))continue;
        lock_fs();bool ok=ready()&&cb_media_read_locked(font_medium,"reader-font.bin",8+base*32,scratch,4096);unlock_fs();
        if(!ok)break;
        for(unsigned i=0;i<128;i++){
            if(!(used[(base+i)/8]&(1u<<(i%8))))continue;
            font_glyph_t *entry=&s->book_glyphs[s->glyph_count++];
            entry->code=(uint16_t)(base+i);memcpy(entry->bits,scratch+i*32,32);
        }
        vTaskDelay(1);
    }
done:
    free(used);
}
static bool txt(import_t *s){
    /* A virtual chapter is 12000 Unicode scalar values, including whitespace. */
    size_t at=0;char *buf=malloc(48004);if(!buf)return false;bool ok=true;
    preload_txt_glyphs(s,buf);
    while(at<s->size&&ok){
        size_t n=s->size-at;if(n>48004)n=48004;
        if(!source_read(s,at,buf,n)){ok=false;break;}
        size_t p=!at&&n>=3&&!memcmp(buf,"\xef\xbb\xbf",3)?3:0,start=p;unsigned count=0;
        while(p<n&&count<12000){uint32_t cp;unsigned used=utf8((unsigned char *)buf+p,n-p,&cp);
            if(!used){s->failure="TXT needs UTF-8 encoding";ok=false;break;}p+=used;count++;}
        if(ok&&p>start)ok=chapter(s,buf+start,p-start);
        at+=p;
    }
    free(buf);return ok&&s->page_count;
}
static const char *txt_title(import_t *s,const char *fallback,char line[256]){
    size_t bytes=s->size<255?s->size:255;
    if(!source_read(s,0,line,bytes))return fallback;
    line[bytes]=0;
    char *start=line;
    if(!strncmp(start,"\xef\xbb\xbf",3))start+=3;
    size_t length=strcspn(start,"\r\n");
    if((start[length]==0&&bytes<s->size)||length<=6||strncmp(start,"《",3)||memcmp(start+length-3,"》",3))return fallback;
    start[length-3]=0;
    return start+3;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool marker_digest(const char *data,size_t bytes,char out[65]){
    uint8_t value[32];
    if(mbedtls_sha256((const uint8_t *)data,bytes,value,0))return false;
    hex(value,out);return true;
}
static bool read_marker(const char *path,char *raw,size_t bytes){
    for(size_t offset=0;offset<bytes;){
        size_t part=bytes-offset;
        if(part>8192)part=8192;
        lock_fs();bool ok=ready()&&cb_media_read_locked(CB_MEDIA_TF,path,offset,raw+offset,part);unlock_fs();
        if(!ok)return false;
        offset+=part;tf_index_touch();
    }
    char digest[65];
    return marker_digest(raw+64,bytes-64,digest)&&!memcmp(digest,raw,64);
}
#endif
static int64_t import_edition(import_t *s,unsigned raster,char marker[144]){
    char fingerprint[100];snprintf(fingerprint,sizeof(fingerprint),"local-reader-%u-%s",raster,s->revision);
    hash(fingerprint,strlen(fingerprint),s->version);
    snprintf(marker,144,"books/%s_%.16s.book",s->id,s->version);
    return cb_media_size_locked(CB_MEDIA_TF,marker);
}
static bool build(import_t *s,const char *name,bool epub){
    if(!file_hash(s,s->revision,true))return false;
    snprintf(s->id,sizeof(s->id),"tf_%.32s",s->revision);
    char marker[144];
    lock_fs();
    int64_t existing=import_edition(s,1,marker);
#ifdef CB_BOARD_V3_NON_TOUCH
    /* Reopen either installed edition, even before the system font is ready. */
    if(existing<0){
        existing=import_edition(s,2,marker);
        if(existing<0){
            s->system_font=cb_system_reader_font_ready();
            if(!s->system_font)existing=import_edition(s,1,marker);
        }
    }
#endif
    bool room=cb_books_can_receive_locked(s->id);unlock_fs();
    if(existing>=0){
        tf_index_progress(TF_INDEX_MARKER,0);
        const size_t n=(size_t)existing;
#ifdef CB_BOARD_V3_NON_TOUCH
        char *prior=n>64&&n<=EDITION_LIMIT+64?malloc(n+1):NULL;
        if(prior&&read_marker(marker,prior,n)){
            int pages;cJSON *root=cb_books_parse_verified_local(prior,n,&pages);
            char digest[64],current[64];memcpy(digest,prior,sizeof(digest));free(prior);
            if(!root)return false;
            cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest");
            const char *source=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(edition,"sourceRevision"));
            if(epub&&source&&!strcmp(source,s->revision)&&!cJSON_GetObjectItemCaseSensitive(edition,"author")){
                char author[CB_EPUB_AUTHOR_BYTES],check[65];
                if(!cb_raw_epub(s->size,s,source_read,NULL,author)&&author[0]&&
                   file_hash(s,check,true)&&!strcmp(check,s->revision))
                    cJSON_AddStringToObject(edition,"author",author);
            }
            /* A card change or replacement between chunks must not publish
               stale metadata. Writers commit immutable length/digest pairs. */
            lock_fs();
            bool indexed=ready()&&cb_media_size_locked(CB_MEDIA_TF,marker)==existing&&
                cb_media_read_locked(CB_MEDIA_TF,marker,0,current,sizeof(current))&&!memcmp(digest,current,sizeof(digest))&&
                cb_books_add_verified_local_locked(marker,s->id,root,pages);
            unlock_fs();cJSON_Delete(root);return indexed;
        }
        free(prior);
#else
        bool valid=false;char *prior=n>64&&n<=EDITION_LIMIT+64?malloc(n):NULL;
        if(prior){lock_fs();valid=cb_media_read_locked(CB_MEDIA_TF,marker,0,prior,n);unlock_fs();
            if(valid){char check[65];hash(prior+64,n-64,check);valid=!memcmp(prior,check,64);}free(prior);}
        if(valid){
            lock_fs();bool indexed=cb_books_add_local_locked(marker,s->id);unlock_fs();
            return indexed;
        }
#endif
        s->failure="Existing edition is damaged";return false;
    }
    if(!room){s->failure="Bookshelf is full";return false;}
    tf_index_progress(TF_INDEX_PAGINATE,0);
    if(strcmp(import_notice,"Importing TF books")){
        import_notice="Importing TF books";cb_books_shelf_changed();
    }
    s->frame=malloc(CB_FRAME_WIRE_BYTES);s->encoder=malloc(sizeof(*s->encoder));s->compressed=malloc(60000);s->index_block=malloc(INDEX_BLOCK);
    s->root=cJSON_CreateObject();s->edition=cJSON_AddObjectToObject(s->root,"manifest");
    s->starts=cJSON_AddArrayToObject(s->edition,"chapterStarts");s->toc=cJSON_AddArrayToObject(s->edition,"tocPages");s->pages=cJSON_AddArrayToObject(s->edition,"pages");
    s->labels=cJSON_AddArrayToObject(s->edition,"chapterTitles");
    if(!s->frame||!s->encoder||!s->compressed||!s->index_block||!s->pages||!s->starts||!s->toc||!s->labels)return false;
    char author[CB_EPUB_AUTHOR_BYTES]={0};
    if(epub){const char *error=cb_raw_epub(s->size,s,source_read,chapter,author);if(error){if(!s->failure)s->failure=error;return false;}}
    else if(!txt(s))return false;
    if(!s->page_count||!contents_pages(s))return false;
    tf_index_progress(TF_INDEX_HASH,s->page_count);
    char check[65];if(!file_hash(s,check,true)||strcmp(check,s->revision))return false;
    tf_index_progress(TF_INDEX_PAGINATE,s->page_count);
    cJSON_AddStringToObject(s->root,"bookId",s->id);cJSON_AddStringToObject(s->root,"version",s->version);
    cJSON_AddStringToObject(s->root,"storage","tf");cJSON_AddNumberToObject(s->root,"generation",0);
    cJSON_AddStringToObject(s->root,"inboxName",name);
    cJSON_AddStringToObject(s->edition,"bookId",s->id);cJSON_AddStringToObject(s->edition,"version",s->version);
    char title_line[256];const char *book_title=epub?name:txt_title(s,name,title_line);
    cJSON_AddStringToObject(s->edition,"title",book_title);cJSON_AddStringToObject(s->edition,"sourceRevision",s->revision);
    if(author[0])cJSON_AddStringToObject(s->edition,"author",author);
    cJSON_AddNumberToObject(s->edition,"totalBytes",s->total);
    /* Shelf titles are independent from page one. Reuse the same glyphs. */
    clear_page(s);unsigned x=32;size_t n=strlen(book_title);
    for(size_t i=0;i<n&&x<=472;){uint32_t cp;unsigned used=utf8((unsigned char *)book_title+i,n-i,&cp);if(!used||!glyph(s,cp,x,128))break;
        x+=cp<128?16:import_cell(s);i+=used;}
    uint8_t *title=malloc(1856);unsigned char *encoded=malloc(2480);size_t encoded_bytes=0;
    if(!title||!encoded){free(title);free(encoded);return false;}
    for(unsigned row=0;row<32;row++)memcpy(title+row*58,s->frame+8+(128+row)*66+4,58);
    char sha[65];hash(title,1856,sha);
    bool ok=!mbedtls_base64_encode(encoded,2480,&encoded_bytes,title,1856);free(title);
    if(ok){cJSON *bitmap=cJSON_AddObjectToObject(s->edition,"titleBitmap");cJSON_AddNumberToObject(bitmap,"width",464);cJSON_AddNumberToObject(bitmap,"height",32);
        cJSON_AddStringToObject(bitmap,"encoding","mono1-msb");cJSON_AddStringToObject(bitmap,"sha256",sha);cJSON_AddStringToObject(bitmap,"data",(char *)encoded);}
    free(encoded);if(!ok||!flush_index(s))return false;
    free(s->frame);s->frame=NULL;free(s->encoder);s->encoder=NULL;
    free(s->compressed);s->compressed=NULL;free(s->font_cache);s->font_cache=NULL;
    free(s->book_glyphs);s->book_glyphs=NULL;s->glyph_count=0;
    char *json=cJSON_PrintUnformatted(s->root);if(!json)return false;
    const char *empty=strstr(json,"\"pages\":[]");
    size_t base=strlen(json),len=base+s->index_written;
    if(!empty||len>EDITION_LIMIT){s->failure="Edition manifest too large";cJSON_free(json);return false;}
    char *checked=malloc(len+65);if(!checked){cJSON_free(json);return false;}
    size_t head=(size_t)(empty-json)+sizeof("\"pages\":[")-1;
    memcpy(checked+64,json,head);
    memcpy(checked+64+head+s->index_written,json+head,base-head);
    cJSON_free(json);
    for(size_t pos=0;pos<s->index_written;pos+=INDEX_BLOCK){
        size_t bytes=s->index_written-pos;if(bytes>INDEX_BLOCK)bytes=INDEX_BLOCK;
        lock_fs();ok=ready()&&cb_media_read_locked(CB_MEDIA_TF,page_spool,pos,checked+64+head+pos,bytes);unlock_fs();
        if(!ok){free(checked);return false;}
    }
    char digest[65];
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!marker_digest(checked+64,len,digest)){free(checked);return false;}
#else
    hash(checked+64,len,digest);
#endif
    memcpy(checked,digest,64);
    tf_index_progress(TF_INDEX_PUBLISH,s->page_count);
    ok=publish_files(s);
    if(ok){
        tf_index_progress(TF_INDEX_MARKER,s->page_count);
        lock_fs();
        room=cb_books_can_receive_locked(s->id);
        if(!room)s->failure="Bookshelf is full";
        ok=room&&ready()&&immutable_locked(marker,checked,len+64);
#ifdef CB_BOARD_V3_NON_TOUCH
        if(ok){
            int pages;cJSON *root=cb_books_parse_verified_local(checked,len+64,&pages);
            ok=root&&cb_books_add_verified_local_locked(marker,s->id,root,pages);
            cJSON_Delete(root);s->installed=ok;
        }
#else
        free(checked);checked=NULL;
        if(ok){ok=cb_books_add_local_locked(marker,s->id);s->installed=ok;}
#endif
        unlock_fs();
    }
    free(checked);
    return ok;
}
typedef struct {char names[8][256];unsigned count;size_t skip;bool more;} sources_t;
static size_t inbox_offset;
static const char *scan_error;
static bool scan_installed;
static bool list_source(const char *name,void *context){
    sources_t *sources=context;const char *dot=strrchr(name,'.');
    if(!dot||(strcasecmp(dot,".txt")&&strcasecmp(dot,".epub"))||strlen(name)>=256||strchr(name,'/')||strchr(name,'\\'))return true;
    if(sources->skip){sources->skip--;return true;}
    if(sources->count==sizeof(sources->names)/sizeof(sources->names[0])){sources->more=true;return false;}
    snprintf(sources->names[sources->count++],256,"%s",name);return true;
}
void cb_raw_local_step(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    bool had_system_font=cb_system_reader_font_ready();
    cb_system_reader_font_verify();
    if(!had_system_font&&cb_system_reader_font_ready())cb_raw_scan_request();
    if(cb_system_reader_font_verifying())return;
#endif
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH)
    import_worker=xTaskGetCurrentTaskHandle();
    if(cb_usb_tf_books_indexing_deferred())return;
#endif
    if(cb_record_active||!ready()||(!inbox_offset&&!atomic_exchange(&scan_requested,false)))return;
    sources_t *sources=calloc(1,sizeof(*sources));if(!sources){scan_requested=true;return;}
    cb_pm_work_begin();
    if(!inbox_offset){
        tf_index_progress(TF_INDEX_FONTS,0);
        scan_error=NULL;scan_installed=false;font_verified=false;
#ifdef CB_BOARD_V3_NON_TOUCH
        prepare_sharp_font();
#else
        prepare_font();
#endif
    }
    tf_index_progress(TF_INDEX_LISTING,0);
    sources->skip=inbox_offset;
    lock_fs();bool listed=cb_media_list_locked(CB_MEDIA_TF,"Inbox",list_source,sources);unlock_fs();
    unsigned i=0;
    for(;i<sources->count&&ready();i++){
        import_t *s=calloc(1,sizeof(*s));if(!s)break;
        tf_index_progress(TF_INDEX_HASH,0);
        snprintf(s->path,sizeof(s->path),"Inbox/%s",sources->names[i]);
        lock_fs();int64_t bytes=cb_media_size_locked(CB_MEDIA_TF,s->path);unlock_fs();
        bool epub=!strcasecmp(strrchr(sources->names[i],'.'),".epub");
        const char *failure=NULL;
        if(bytes>0&&bytes<=SOURCE_MAX){
            s->size=(size_t)bytes;
            if(!build(s,sources->names[i],epub))failure=s->failure?s->failure:"Book import incomplete";
        }else failure=bytes>0?"Book file limit: 20 MiB":"Book file empty or missing";
        scan_installed|=s->installed;
        discard_staging(s);cJSON_Delete(s->root);free(s->frame);free(s->encoder);free(s->compressed);free(s->font_cache);
        if(s->index_block){lock_fs();cb_media_remove_locked(CB_MEDIA_TF,page_spool);unlock_fs();free(s->index_block);}
        free(s->book_glyphs);free(s);
        if(!ready())break;
        if(failure&&!scan_error)scan_error=failure;
    }
    if(i<sources->count||sources->more){inbox_offset+=i;if(!inbox_offset)scan_requested=true;}
    else{
        inbox_offset=0;
        const char *result=!listed?"TF Inbox unavailable":scan_error?scan_error:scan_installed?"TF books imported":"";
        scan_failed=!listed||scan_error!=NULL;
        if(strcmp(import_notice,result)){import_notice=result;cb_books_shelf_changed();}
    }
    if(scan_installed)cb_books_shelf_changed();
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!inbox_offset&&ready())prepare_font();
#endif
    free(sources);
    tf_index_progress(TF_INDEX_IDLE,0);
    cb_pm_work_end();
}

/* One explicit transfer at a time. The source remains on the card. A retry
 * reconciles the server's byte count using the content digest and owner. */
static struct {
    import_t source;
    char owner[65],name[256];
    cJSON *edition;
    cb_media_t medium;
    bool checked,begun;
    size_t received;
    uint64_t retry;
} upload;
static atomic_bool upload_active;
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
void cb_raw_upload_media_changed_locked(void){
    if(!upload_active)return;
    upload.checked=false;upload.begun=false;upload.received=0;
}
#endif
static bool can_start_upload(void){
    if(!cb_cloud_enabled()){notice="Connect cloud to upload";return false;}
    if(upload_active){notice="Upload already in progress";return false;}
    memset(&upload,0,sizeof(upload));cb_cloud_owner(cb_cloud_config(),upload.owner);return true;
}
bool cb_raw_upload_request(const char *name,const char *book,const char *revision){
    if(!can_start_upload())return false;
    if(!name||!*name||strlen(name)>255||strchr(name,'/')||strchr(name,'\\')||!cb_hash_valid(revision))return false;
    char id[40];snprintf(id,sizeof(id),"tf_%.32s",revision);if(strcmp(id,book))return false;
    /* Caller owns both book and filesystem locks at author confirmation. */
    strcpy(upload.name,name);
    import_t *s=&upload.source;snprintf(s->path,sizeof(s->path),"Inbox/%s",name);strcpy(s->id,book);strcpy(s->revision,revision);
    int64_t bytes=cb_media_size_locked(CB_MEDIA_TF,s->path);if(bytes<=0||bytes>SOURCE_MAX){notice="Original file unavailable";return false;}
    s->size=(size_t)bytes;notice="Waiting to upload";upload_active=true;return true;
}
static const char *field(const cJSON *j,const char *key){return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,key));}
bool cb_raw_legacy_request(cb_media_t medium,const cJSON *edition){
    if(!can_start_upload())return false;
    int pages=cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(edition,"pages"));
    if(!cb_id_valid(field(edition,"bookId"))||!cb_hash_valid(field(edition,"version"))||pages<1||pages>1024)return false;
    upload.edition=cJSON_Duplicate(edition,true);if(!upload.edition)return false;
    /* Local-only metadata such as raw-inbox filenames is never transported. */
    cJSON_DeleteItemFromObject(upload.edition,"chapterTitles");
    upload.medium=medium;notice="Waiting to upload pages";upload_active=true;return true;
}
static void stop_upload(const char *state){cJSON_Delete(upload.edition);upload.edition=NULL;notice=state;upload_active=false;}
static void legacy_upload_step(void){
    const char *id=field(upload.edition,"bookId"),*version=field(upload.edition,"version");
    const cJSON *pages=cJSON_GetObjectItemCaseSensitive(upload.edition,"pages");size_t count=(size_t)cJSON_GetArraySize(pages);
    int status=0;char path[330];cJSON *reply=NULL;
    if(!upload.begun){
        snprintf(path,sizeof(path),"/v1/books/device/%s/uploads/legacy",cb_hardware_id);
        reply=cb_network_post(path,upload.edition,&status);
    }else if(upload.received<count){
        const cJSON *spec=cJSON_GetArrayItem(pages,(int)upload.received);const char *sha=field(spec,"sha256");
        double bytes=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(spec,"bytes"));
        if(!cb_hash_valid(sha)||!(bytes>=1&&bytes<=60000)||bytes!=(unsigned)bytes){stop_upload("Invalid installed page");return;}
        size_t n=(size_t)bytes,capacity=4*((n+2)/3)+1,encoded_bytes=0;uint8_t *bin=malloc(n),*encoded=malloc(capacity);
        char local[96],digest[65];snprintf(local,sizeof(local),"books/%s.ctz",sha);
        lock_fs();bool valid=bin&&encoded&&cb_media_size_locked(upload.medium,local)==(int64_t)n&&cb_media_read_locked(upload.medium,local,0,bin,n);unlock_fs();
        if(valid){hash(bin,n,digest);valid=!strcmp(digest,sha)&&!mbedtls_base64_encode(encoded,capacity,&encoded_bytes,bin,n);}
        free(bin);
        if(!valid){free(encoded);stop_upload("Installed page unavailable");return;}
        snprintf(path,sizeof(path),"/v1/books/device/%s/uploads/legacy/%s/%s/pages/%u",cb_hardware_id,id,version,(unsigned)upload.received);
        cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"data",(char *)encoded);free(encoded);
        reply=cb_network_put(path,body,&status);cJSON_Delete(body);
    }else{
        snprintf(path,sizeof(path),"/v1/books/device/%s/uploads/legacy/%s/%s/finish",cb_hardware_id,id,version);
        cJSON *body=cJSON_CreateObject();reply=cb_network_post(path,body,&status);cJSON_Delete(body);
        if(status==200&&field(reply,"bookId")&&!strcmp(field(reply,"bookId"),id)&&field(reply,"version")&&!strcmp(field(reply,"version"),version)&&
            cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(reply,"pageCount"))==(double)count){
            cJSON_Delete(reply);stop_upload("Installed pages saved");return;
        }
    }
    double next=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(reply,"nextIndex"));
    bool ok=status>=200&&status<300&&field(reply,"bookId")&&!strcmp(field(reply,"bookId"),id)&&field(reply,"version")&&!strcmp(field(reply,"version"),version)&&
        next>=0&&next<=count&&next==(size_t)next&&(!upload.begun||next>upload.received);
    cJSON_Delete(reply);
    if(ok){upload.begun=true;upload.received=(size_t)next;notice="Uploading installed pages";}
    else if(status==401||status==403||status==409||status==422)stop_upload("Page upload rejected");
    else{upload.begun=false;upload.retry=cb_now()+15000;notice="Waiting for cloud";}
}
static void opt_path(const char *book,char out[140]){snprintf(out,140,"books/%s.opt",book);}
bool cb_raw_position(const cb_frozen_reading_t *reading){
    if(!cb_cloud_enabled()||!reading||!cb_reading_valid(reading)||strncmp(reading->book_id,"tf_",3))return true;
    char owner[65],path[260],proof[65];cb_cloud_owner(cb_cloud_config(),owner);opt_path(reading->book_id,path);
    lock_fs();bool allowed=cb_media_size_locked(CB_MEDIA_TF,path)==sizeof(proof)&&
        cb_media_read_locked(CB_MEDIA_TF,path,0,proof,sizeof(proof))&&!memcmp(owner,proof,sizeof(proof));unlock_fs();
    if(!allowed)return true;
    snprintf(path,sizeof(path),"/v1/books/device/%s/uploads/%s/position",cb_hardware_id,reading->book_id);
    cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"bookVersion",reading->book_version);
    cJSON_AddStringToObject(body,"sourceRevision",reading->source_revision);cJSON_AddNumberToObject(body,"page",reading->page);
    cJSON_AddStringToObject(body,"chapterId",reading->chapter_id);cJSON_AddNumberToObject(body,"startOffset",reading->start_offset);
    cJSON_AddNumberToObject(body,"endOffset",reading->end_offset);cJSON_AddStringToObject(body,"excerpt",reading->excerpt);
    int status;cJSON *reply=cb_network_post(path,body,&status);cJSON_Delete(body);
    bool ok=status==200&&cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(reply,"verified"));
    cJSON_Delete(reply);return ok||status==403||status==404||status==422;
}
void cb_raw_upload_step(void){
    if(!upload_active||cb_record_active||cb_power_shutting_down()||cb_now()<upload.retry)return;
    char owner[65];cb_cloud_owner(cb_cloud_config(),owner);
    if(!cb_cloud_enabled()||strcmp(owner,upload.owner)){stop_upload("Account changed");return;}
    if(upload.edition){legacy_upload_step();return;}
    if(!ready())return;
    import_t *s=&upload.source;char path[270];int status=0;cJSON *body=NULL,*reply=NULL;
    if(!upload.checked){
        char actual[65];if(!file_hash(s,actual,false)||strcmp(actual,s->revision)){stop_upload("Original file changed");return;}
        upload.checked=true;
    }
    snprintf(path,sizeof(path),"/v1/books/device/%s/uploads",cb_hardware_id);
    size_t expected=0;
    if(!upload.begun){
        body=cJSON_CreateObject();cJSON_AddStringToObject(body,"name",upload.name);
        cJSON_AddNumberToObject(body,"bytes",s->size);cJSON_AddStringToObject(body,"sha256",s->revision);
        reply=cb_network_post(path,body,&status);
    }else if(upload.received<s->size){
        snprintf(path,sizeof(path),"/v1/books/device/%s/uploads/%s/chunks/%u",cb_hardware_id,s->id,(unsigned)(upload.received/24000));
        size_t n=s->size-upload.received;if(n>24000)n=24000;
        uint8_t *chunk=malloc(n),*encoded=malloc(32008);size_t encoded_bytes;
        if(chunk&&encoded&&source_read(s,upload.received,chunk,n)&&!mbedtls_base64_encode(encoded,32008,&encoded_bytes,chunk,n)){
            body=cJSON_CreateObject();cJSON_AddStringToObject(body,"data",(char *)encoded);
            reply=cb_network_put(path,body,&status);expected=upload.received+n;
        }
        free(chunk);free(encoded);
    }else{
        snprintf(path,sizeof(path),"/v1/books/device/%s/uploads/%s/finish",cb_hardware_id,s->id);
        body=cJSON_CreateObject();reply=cb_network_post(path,body,&status);
        const char *actual=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"sourceRevision"));
        const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"bookId"));
        if(status>=200&&status<300&&actual&&!strcmp(actual,s->revision)&&id&&!strcmp(id,s->id)){
            cJSON_Delete(body);cJSON_Delete(reply);char opt[140];opt_path(s->id,opt);
            lock_fs();bool saved=cb_media_remove_locked(CB_MEDIA_TF,opt)&&cb_media_atomic_locked(CB_MEDIA_TF,opt,upload.owner,sizeof(upload.owner));unlock_fs();
            stop_upload(saved?"Saved to private cloud":"Saved; position sync unavailable");return;
        }
    }
    double received=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(reply,"received"));
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"bookId"));
    bool accepted=status>=200&&status<300&&received>=0&&received<=(double)s->size&&received==(size_t)received&&
        ((size_t)received==s->size||(size_t)received%24000==0)&&
        (upload.begun?expected&&received==expected:id&&!strcmp(id,s->id));
    cJSON_Delete(body);cJSON_Delete(reply);
    if(accepted){upload.received=(size_t)received;upload.begun=true;notice="Uploading to private cloud";}
    else if(status==401||status==403||status==409||status==422){stop_upload("Upload rejected");}
    else{upload.begun=false;upload.retry=cb_now()+15000;notice="Waiting for cloud";}
}
