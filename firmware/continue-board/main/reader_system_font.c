#include "reader_system_font.h"
#include "reader_system_font.generated.h"
#include "app.h"
#include "book_decoder.h"
#include "books.h"
#include "media.h"
#include "power_control.h"
#include "shared_spi.h"
#include "esp_heap_caps.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include <stdlib.h>
#include <string.h>

enum {
    FONT_GROUP_GLYPHS=128,
    FONT_GROUP_COUNT=65536/FONT_GROUP_GLYPHS,
    FONT_GLYPH_BYTES=112,
    FONT_BLOCK_BYTES=FONT_GROUP_GLYPHS*FONT_GLYPH_BYTES,
    FONT_INDEX_BYTES=8+4*(FONT_GROUP_COUNT+1),
    FONT_VERIFY_BYTES=8192
};
enum {FONT_NONE,FONT_INTERNAL,FONT_TF};
static atomic_uint font_source,font_generation;
static atomic_bool font_verifying;
static cb_reader_font_target_t verify_target;
static bool probe_tf_first;
static uint8_t font_index[FONT_INDEX_BYTES];
static uint64_t probe_after;
static size_t checked_bytes;
static mbedtls_sha256_context font_hash;
static uint8_t *check_buffer;

typedef struct {
    unsigned group;
    cb_reader_font_target_t target;
    uint8_t raw[FONT_BLOCK_BYTES];
    uint8_t packed[CB_READER_SYSTEM_FONT_MAX_PACKED_BLOCK];
} font_cache_t;
static font_cache_t *font_cache;

bool cb_system_reader_font_target_current(cb_reader_font_target_t target){
    return cb_media_ready(target.media)&&
           (target.media==CB_MEDIA_INTERNAL||cb_spi_card_generation()==target.generation);
}

static unsigned verified_source(void){
    unsigned source=atomic_load(&font_source);
    if(source==FONT_TF&&!cb_system_reader_font_target_current(
            (cb_reader_font_target_t){CB_MEDIA_TF,atomic_load(&font_generation)}))return FONT_NONE;
    return source;
}

bool cb_system_reader_font_ready(void){return verified_source()!=FONT_NONE;}
const char *cb_system_reader_font_state(void){
    unsigned source=verified_source();
    return source==FONT_INTERNAL?"internal_ready":source==FONT_TF?"tf_system_ready":NULL;
}
bool cb_system_reader_font_verifying(void){return atomic_load(&font_verifying);}

static uint32_t block_offset(unsigned group){
    const uint8_t *p=font_index+8+4*group;
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}

static bool index_valid(void){
    if(memcmp(font_index,"CBRF1\0\0",8)||block_offset(0)!=FONT_INDEX_BYTES||
       block_offset(FONT_GROUP_COUNT)!=CB_READER_SYSTEM_FONT_BYTES)return false;
    for(unsigned i=0;i<FONT_GROUP_COUNT;i++){
        uint32_t first=block_offset(i),next=block_offset(i+1);
        if(next<first||next-first>CB_READER_SYSTEM_FONT_MAX_PACKED_BLOCK)return false;
    }
    return true;
}

static bool read_slice(cb_reader_font_target_t target,const char *path,size_t offset,uint8_t *out,size_t bytes){
    if(cb_record_active||cb_rec_pressed||cb_power_shutting_down()||
       xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return false;
    bool read=cb_system_reader_font_target_current(target)&&cb_media_read_locked(target.media,path,offset,out,bytes);
    xSemaphoreGive(cb_fs_lock);
    return read;
}

static bool digest_matches(mbedtls_sha256_context *hash){
    uint8_t digest[32];
    static const uint8_t expected[]={CB_READER_SYSTEM_FONT_DIGEST};
    return !mbedtls_sha256_finish(hash,digest)&&!memcmp(digest,expected,sizeof(digest));
}

bool cb_system_reader_font_check_file(cb_reader_font_target_t target,const char *path){
    if(cb_record_active||cb_rec_pressed||cb_power_shutting_down()||
       xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return false;
    bool present=cb_system_reader_font_target_current(target)&&
                 cb_media_size_locked(target.media,path)==CB_READER_SYSTEM_FONT_BYTES;
    xSemaphoreGive(cb_fs_lock);
    if(!present)return false;
    uint8_t *buffer=heap_caps_malloc(FONT_VERIFY_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!buffer)return false;

    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    bool ok=!mbedtls_sha256_starts(&hash,0);
    for(size_t offset=0;ok&&offset<CB_READER_SYSTEM_FONT_BYTES;){
        size_t bytes=CB_READER_SYSTEM_FONT_BYTES-offset;
        if(bytes>FONT_VERIFY_BYTES)bytes=FONT_VERIFY_BYTES;
        ok=read_slice(target,path,offset,buffer,bytes)&&!mbedtls_sha256_update(&hash,buffer,bytes);
        offset+=bytes;
        if(ok&&offset<CB_READER_SYSTEM_FONT_BYTES)vTaskDelay(1);
    }
    ok=ok&&cb_system_reader_font_target_current(target)&&digest_matches(&hash);
    mbedtls_sha256_free(&hash);
    free(buffer);
    return ok;
}

static bool start_verification(void){
    if(cb_now()<probe_after||xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return false;
    cb_reader_font_target_t internal={CB_MEDIA_INTERNAL,0},tf={CB_MEDIA_TF,cb_spi_card_generation()};
    cb_reader_font_target_t first=probe_tf_first?tf:internal,second=probe_tf_first?internal:tf;
    bool present=false;
    for(unsigned attempt=0;attempt<2&&!present;attempt++){
        verify_target=attempt?second:first;
        present=cb_system_reader_font_target_current(verify_target)&&
                cb_media_size_locked(verify_target.media,CB_SYSTEM_READER_FONT_PATH)==CB_READER_SYSTEM_FONT_BYTES;
    }
    xSemaphoreGive(cb_fs_lock);
    if(!present){probe_after=cb_now()+5000;return false;}
    atomic_store(&font_source,FONT_NONE);
    check_buffer=heap_caps_malloc(FONT_VERIFY_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!check_buffer)return false;
    mbedtls_sha256_init(&font_hash);
    if(mbedtls_sha256_starts(&font_hash,0)){
        mbedtls_sha256_free(&font_hash);
        free(check_buffer);check_buffer=NULL;
        return false;
    }
    checked_bytes=0;
    atomic_store(&font_verifying,true);
    return true;
}

static void finish_verification(bool verified){
    mbedtls_sha256_free(&font_hash);
    free(check_buffer);check_buffer=NULL;
    checked_bytes=0;
    probe_after=verified?0:cb_now()+5000;
    probe_tf_first=!verified&&verify_target.media==CB_MEDIA_INTERNAL;
    if(verified){
        atomic_store(&font_generation,verify_target.generation);
        atomic_store(&font_source,verify_target.media==CB_MEDIA_INTERNAL?FONT_INTERNAL:FONT_TF);
    }
    atomic_store(&font_verifying,false);
    if(verified&&cb_system_reader_font_ready())cb_books_sharp_atlas_published();
}

void cb_system_reader_font_verify(void){
    if(cb_system_reader_font_ready()||cb_record_active||cb_rec_pressed||cb_power_shutting_down())return;
    if(!check_buffer&&!start_verification())return;
    for(unsigned slice=0;slice<16;slice++){
        if(cb_record_active||cb_rec_pressed||cb_power_shutting_down()||cb_books_foreground_pending()||
           xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
        size_t bytes=CB_READER_SYSTEM_FONT_BYTES-checked_bytes;
        if(bytes>FONT_VERIFY_BYTES)bytes=FONT_VERIFY_BYTES;
        bool read=cb_system_reader_font_target_current(verify_target)&&
                  cb_media_read_locked(verify_target.media,CB_SYSTEM_READER_FONT_PATH,checked_bytes,check_buffer,bytes);
        xSemaphoreGive(cb_fs_lock);
        if(!read||mbedtls_sha256_update(&font_hash,check_buffer,bytes)){
            finish_verification(false);return;
        }
        if(!checked_bytes)memcpy(font_index,check_buffer,sizeof(font_index));
        checked_bytes+=bytes;
        if(checked_bytes==CB_READER_SYSTEM_FONT_BYTES){
            finish_verification(digest_matches(&font_hash)&&index_valid());
            return;
        }
        vTaskDelay(1);
    }
}

bool cb_system_reader_font_glyph_locked(uint32_t codepoint,uint8_t glyph[112]){
    const unsigned source=verified_source();
    if(source==FONT_NONE||codepoint>=65536)return false;
    cb_reader_font_target_t target={source==FONT_INTERNAL?CB_MEDIA_INTERNAL:CB_MEDIA_TF,atomic_load(&font_generation)};
    const unsigned group=codepoint/FONT_GROUP_GLYPHS;
    if(!font_cache){
        font_cache=heap_caps_malloc(sizeof(*font_cache),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(!font_cache)return false;
        font_cache->group=FONT_GROUP_COUNT;
    }
    if(font_cache->group!=group||font_cache->target.media!=target.media||
       font_cache->target.generation!=target.generation){
        const uint32_t offset=block_offset(group),bytes=block_offset(group+1)-offset;
        if(!bytes)memset(font_cache->raw,0,sizeof(font_cache->raw));
        else{
            cb_book_decode_result_t result;
            if(!cb_media_read_locked(target.media,CB_SYSTEM_READER_FONT_PATH,offset,font_cache->packed,bytes)||
               !cb_book_decode(font_cache->raw,sizeof(font_cache->raw),font_cache->packed,bytes,&result)){
                font_cache->group=FONT_GROUP_COUNT;
                atomic_store(&font_source,FONT_NONE);
                return false;
            }
        }
        font_cache->group=group;
        font_cache->target=target;
    }
    memcpy(glyph,font_cache->raw+FONT_GLYPH_BYTES*(codepoint%FONT_GROUP_GLYPHS),FONT_GLYPH_BYTES);
    return true;
}
