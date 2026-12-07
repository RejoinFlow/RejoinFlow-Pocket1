#include "app.h"
#include "books.h"
#include "media.h"
#include "raw_books.h"
#include "cloud_config.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
#include "esp_heap_caps.h"
#include "raw_book_assets.h"
#include <zlib.h>
static bool short_font,short_large_font,interrupt_during_seek,fail_glyph_scratch,fail_glyph_window;
static bool indexing_markers,change_marker_prefix;
static unsigned marker_chunks,marker_rechecks,marker_readbacks,marker_admissions;
static unsigned legacy_author_recoveries;
static unsigned seek_delay_ms,sharp_read_count,sharp_seek_count;
static bool font_stream_open,tf_removed,remove_during_last_font_hash,hide_oversized_font_stat;
static unsigned current_font_stream,font_opens[3],font_reads[3],font_hashes[3],font_yields[3];
static unsigned legacy_font_reads;
static unsigned atlas_publications;
static bool fail_font_dma,small_font_dma,limited_font_dma,fail_glyph_dma;
static uint8_t *font_dma_scratch,*glyph_dma_scratch;
static size_t font_dma_bytes;
static unsigned aligned_glyph_reads;
static size_t font_stream_bytes;
static const size_t font_sizes[]={CB_RAW_READER_FONT_BYTES,CB_RAW_SHARP_FONT_BYTES,CB_RAW_LARGE_FONT_BYTES};
#ifdef CB_TEST_LOCKS
extern bool host_fs_locked;
#define EXPECT_FS_LOCKED(value) assert(host_fs_locked==(value))
#else
#define EXPECT_FS_LOCKED(value) ((void)0)
#endif
void cb_books_sharp_atlas_published(void){EXPECT_FS_LOCKED(false);atlas_publications++;}
bool cb_books_foreground_pending(void){return false;}
static bool check_forward;
static long previous_glyph;
extern uint64_t host_time;
static void expect_index(const char *phase,bool paginated,unsigned elapsed){
    cJSON *status=cJSON_CreateObject();
    assert(status);
    cb_raw_usb_index_status(status);
    const cJSON *index=cJSON_GetObjectItemCaseSensitive(status,"tfIndex");
    const cJSON *pages=cJSON_GetObjectItemCaseSensitive(index,"pages");
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(index,"phase")),phase));
    assert(cJSON_IsNumber(pages)&&(paginated?pages->valueint>0:pages->valueint==0));
    assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(index,"elapsedMs"))==elapsed);
    cJSON_Delete(status);
}
int raw_book_test_fseek(FILE *file,long offset,int whence){
    assert(!font_stream_open);
    if(check_forward){assert(whence==SEEK_SET&&offset>previous_glyph);previous_glyph=offset;}
    sharp_seek_count++;
    host_time+=seek_delay_ms;
    if(interrupt_during_seek)cb_rec_pressed=true;
    return fseek(file,offset,whence);
}
size_t raw_book_test_fread(void *out,size_t size,size_t count,FILE *file){
    sharp_read_count++;
    if(font_stream_open){
        EXPECT_FS_LOCKED(true);
        assert(size==1&&count>0&&ftell(file)==(long)font_stream_bytes);
        if(font_stream_bytes==font_sizes[current_font_stream]){
            assert(count==1&&!font_dma_scratch);
            return fread(out,size,count,file);
        }
        if(fail_font_dma)assert(!font_dma_scratch&&count<=1024);
        else assert(out==font_dma_scratch&&count<=font_dma_bytes);
        if(limited_font_dma)assert(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA)>=2048);
        font_reads[current_font_stream]++;
        font_stream_bytes+=count;
    }
    if(glyph_dma_scratch&&out==glyph_dma_scratch){
        assert(size==1&&count<=1024&&(count%512==0||count%512==8)&&ftell(file)%512==0);
        aligned_glyph_reads++;
    }
    return fread(out,size,count,file);
}
int raw_book_test_sha256_update(mbedtls_sha256_context *sha,const unsigned char *buf,size_t size){
    if(font_stream_open){
        EXPECT_FS_LOCKED(false);
        font_hashes[current_font_stream]++;
        if(remove_during_last_font_hash&&current_font_stream==2&&font_stream_bytes==font_sizes[2])tf_removed=true;
    }
    return mbedtls_sha256_update(sha,buf,size);
}
void raw_book_test_delay(uint32_t ticks){
    if(font_stream_open){
        EXPECT_FS_LOCKED(false);
        assert(ticks==1&&!font_dma_scratch);
        font_yields[current_font_stream]++;
    }
    vTaskDelay(ticks);
}
#endif

/* Drive the production importer with a real host FAT-like file tree and a
 * fresh process per boot. Python inspects the resulting CTF2 and sidecars. */
enum { RAW_MAX_CONTIGUOUS_ALLOCATION=1024*1024 };
void *raw_book_test_malloc(size_t bytes){
#ifdef CB_BOARD_V3_NON_TOUCH
    if((fail_glyph_scratch&&bytes==600*sizeof(uint16_t))||
       (fail_glyph_window&&bytes==1024))return NULL;
#endif
    return bytes<=RAW_MAX_CONTIGUOUS_ALLOCATION?malloc(bytes):NULL;
}
void *raw_book_test_calloc(size_t count,size_t bytes){return !bytes||count<=RAW_MAX_CONTIGUOUS_ALLOCATION/bytes?calloc(count,bytes):NULL;}
#ifdef CB_TEST_RAW_CAPS
size_t heap_caps_get_largest_free_block(unsigned caps){
    assert(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
    return (limited_font_dma?4096u:8192u)-font_dma_bytes;
}
void *heap_caps_malloc(size_t bytes,unsigned caps){
    if(!(caps&MALLOC_CAP_DMA))return raw_book_test_malloc(bytes);
    assert(caps&MALLOC_CAP_INTERNAL);
    if(bytes==4096||bytes==2048){
        assert(!font_dma_scratch);
        if(limited_font_dma)assert(bytes==2048);
        if(!fail_font_dma&&!(small_font_dma&&bytes==4096)){
            font_dma_scratch=raw_book_test_malloc(bytes);
            font_dma_bytes=font_dma_scratch?bytes:0;
        }
        return font_dma_scratch;
    }
    assert(bytes==1024&&!glyph_dma_scratch);
    if(!fail_glyph_dma)glyph_dma_scratch=raw_book_test_malloc(bytes);
    return glyph_dma_scratch;
}
void raw_book_test_free(void *ptr){
    if(ptr==font_dma_scratch){font_dma_scratch=NULL;font_dma_bytes=0;}
    if(ptr==glyph_dma_scratch)glyph_dma_scratch=NULL;
    free(ptr);
}
#endif
static bool fail_glyph_reads;
static bool corrupt_spool,low_publish_space,need_reclaim;
static unsigned reclaimed;
static unsigned inbox_enumerations;
static void full(char path[544],cb_media_t media,const char *file){snprintf(path,544,"%s/%s",media==CB_MEDIA_TF?"tf":"internal",file);}
void cb_pm_work_begin(void){}
void cb_pm_work_end(void){}
unsigned cb_spi_card_generation(void){return 1;}
bool cb_media_ready(cb_media_t volume){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(volume==CB_MEDIA_TF&&tf_removed)return false;
#else
    (void)volume;
#endif
    return true;
}
uint64_t cb_media_free_locked(cb_media_t volume){return volume==CB_MEDIA_TF&&need_reclaim?65536:32*1024*1024;}
int64_t cb_media_size_locked(cb_media_t medium,const char *name){
    if(!cb_media_ready(medium))return -1;
    char path[544];full(path,medium,name);struct stat s;
    if(stat(path,&s)||!S_ISREG(s.st_mode))return -1;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(hide_oversized_font_stat&&medium==CB_MEDIA_TF&&!strcmp(name,CB_RAW_LARGE_FONT_NAME))
        return CB_RAW_LARGE_FONT_BYTES;
#endif
    return s.st_size;
}
bool cb_media_read_locked(cb_media_t medium,const char *name,size_t offset,void *out,size_t bytes){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!strcmp(name,"reader-font.bin"))legacy_font_reads++;
#endif
    if(fail_glyph_reads&&bytes==32&&!strcmp(name,"reader-font.bin"))return false;
    char path[544];full(path,medium,name);FILE *f=fopen(path,"rb");if(!f)return false;
    bool ok=!fseek(f,(long)offset,SEEK_SET)&&fread(out,1,bytes,f)==bytes;fclose(f);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(indexing_markers&&medium==CB_MEDIA_TF&&strstr(name,".book")){
        assert(bytes<=8192);
        if(!offset&&bytes==64){
            marker_rechecks++;
            if(ok&&change_marker_prefix)((unsigned char *)out)[0]^=1;
        }else marker_chunks++;
    }
#endif
    if(ok&&!strcmp(name,"tmp/riassets.bin")){
        need_reclaim=low_publish_space;
        if(corrupt_spool&&bytes)((unsigned char *)out)[0]^=1;
    }
    return ok;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_media_tf_reader_locked(const char *name,bool (*read)(FILE *,void *),void *context){
    const bool large=!strcmp(name,CB_RAW_LARGE_FONT_NAME);
    const bool font=large||!strcmp(name,CB_RAW_SHARP_FONT_NAME);
    assert(font||!strncmp(name,"tmp/",4)||!strncmp(name,"books/",6));
    if(indexing_markers&&strstr(name,".book"))marker_readbacks++;
    char path[544];
    snprintf(path,sizeof(path),"tf/%s",name);
    const bool short_read=font&&(short_font||(large&&short_large_font));
    FILE *file=short_read?tmpfile():fopen(path,"rb");
    if(!file)return false;
    if(short_read){assert(fwrite(large?"CBFONT3":"CBFONT2",1,8,file)==8);rewind(file);}
    bool ok=read(file,context);
    return fclose(file)==0&&ok;
}
bool cb_media_tf_stream_locked(const char *name,bool (*read)(FILE *,void *),void *context){
    EXPECT_FS_LOCKED(true);
    assert(!font_stream_open);
    if(!strcmp(name,CB_RAW_LARGE_FONT_NAME))current_font_stream=2;
    else if(!strcmp(name,CB_RAW_SHARP_FONT_NAME))current_font_stream=1;
    else {
        assert(!strcmp(name,"reader-font.bin"));current_font_stream=0;
        if(getenv("CB_TEST_EXPECT_FONT_ONLY_PROVISION"))assert(cb_raw_sharp_fonts_ready()==3);
    }
    char path[544];full(path,CB_MEDIA_TF,name);
    FILE *file=fopen(path,"rb");if(!file)return false;
    font_stream_bytes=0; font_opens[current_font_stream]++;font_stream_open=true;
    const bool ok=read(file,context);
    EXPECT_FS_LOCKED(true);
    font_stream_open=false;
    return fclose(file)==0&&ok;
}
#endif
bool cb_media_write_locked(cb_media_t medium,const char *name,size_t offset,const void *data,size_t bytes,bool truncate){
    char path[544];full(path,medium,name);FILE *f=fopen(path,truncate?"wb":"r+b");if(!f)return false;
    bool ok=!fseek(f,(long)offset,SEEK_SET)&&fwrite(data,1,bytes,f)==bytes;return fclose(f)==0&&ok;
}
bool cb_media_rename_locked(cb_media_t medium,const char *from,const char *to){
    char a[544],b[544];full(a,medium,from);full(b,medium,to);return !rename(a,b);
}
bool cb_media_tf_shrink_locked(const char *name,size_t bytes){
    char path[544];full(path,CB_MEDIA_TF,name);FILE *f=fopen(path,"r+b");if(!f)return false;
    assert(!fseek(f,0,SEEK_END)&&(size_t)ftell(f)>=bytes);
    reclaimed++;need_reclaim=false;
#ifdef _WIN32
    bool ok=_chsize_s(_fileno(f),bytes)==0;
#else
    bool ok=ftruncate(fileno(f),bytes)==0;
#endif
    return fclose(f)==0&&ok;
}
bool cb_media_remove_locked(cb_media_t medium,const char *name){
    char path[544];full(path,medium,name);return !remove(path)||errno==ENOENT;
}
bool cb_media_atomic_locked(cb_media_t medium,const char *name,const void *data,size_t bytes){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(strstr(name,".book"))expect_index("marker",true,0);
#endif
    char tmp[400];snprintf(tmp,sizeof(tmp),"%s.tmp",name);
    return cb_media_write_locked(medium,tmp,0,data,bytes,true)&&cb_media_rename_locked(medium,tmp,name);
}
bool cb_media_list_locked(cb_media_t medium,const char *name,cb_media_visit_t visit,void *ctx){
    if(!strcmp(name,"Inbox")){
        inbox_enumerations++;
#ifdef CB_BOARD_V3_NON_TOUCH
        host_time+=17;
        expect_index("listing",false,17);
#endif
    }
    char path[544];full(path,medium,name);DIR *d=opendir(path);if(!d)return false;
    struct dirent *e;while((e=readdir(d)))if(!visit(e->d_name,ctx))break;closedir(d);return true;
}
void cb_ui_ascii_text(uint8_t *frame,const char *s,unsigned x,unsigned y){while(*s++&&x<496){frame[y*66+x/8]=0x0f;x+=16;}}
bool cb_books_can_receive_locked(const char *id){(void)id;return true;}
void cb_books_init_locked(void){}
bool cb_books_add_local_locked(const char *marker,const char *id){assert(!strncmp(marker,"books/",6)&&!strncmp(id,"tf_",3));return true;}
#ifdef CB_BOARD_V3_NON_TOUCH
cJSON *cb_books_parse_verified_local(char *raw,size_t bytes,int *pages){
    uint8_t digest[32];char hash[65];
    assert(bytes>64&&!mbedtls_sha256((const unsigned char *)raw+64,bytes-64,digest,0));
    for(unsigned i=0;i<32;i++)snprintf(hash+2*i,3,"%02x",digest[i]);
    assert(!memcmp(hash,raw,64));
    raw[bytes]=0;
    cJSON *root=cJSON_ParseWithLength(raw+64,bytes-64);
    *pages=cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetObjectItem(root,"manifest"),"pages"));
    return root;
}
bool cb_books_add_verified_local_locked(const char *marker,const char *id,cJSON *root,int pages){
    const cJSON *edition=cJSON_GetObjectItem(root,"manifest");
    assert(root&&pages>0&&!strncmp(marker,"books/",6)&&!strncmp(id,"tf_",3));
    assert(!strcmp(id,cJSON_GetStringValue(cJSON_GetObjectItem(edition,"bookId"))));
    if(getenv("CB_TEST_EXPECT_LEGACY_AUTHOR")&&
       !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(root,"inboxName")),"story.epub")){
        const char *author=cJSON_GetStringValue(cJSON_GetObjectItem(edition,"author"));
        assert(author&&!strcmp(author,"Exact & Verified"));
        legacy_author_recoveries++;
    }
    marker_admissions++;
    return true;
}
#endif
void cb_books_shelf_changed(void){}
static bool cloud;
static unsigned received,expected,pages,next_page,positions,finalized;
static char id[81],version[65],source[65];
static uint8_t *uploaded;
bool cb_cloud_enabled(void){return cloud;}
const cb_cloud_config_t *cb_cloud_config(void){return NULL;}
void cb_cloud_owner(const cb_cloud_config_t *cfg,char out[65]){(void)cfg;memset(out,'a',64);out[64]=0;}
static const char *word(const cJSON *j,const char *key){return cJSON_GetStringValue(cJSON_GetObjectItem(j,key));}
static cJSON *receipt(void){cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"bookId",id);cJSON_AddStringToObject(j,"version",version);return j;}
cJSON *cb_network_put(const char *path,const cJSON *body,int *status){
    assert(cloud&&strstr(path,id));*status=200;cJSON *reply=receipt();
    if(strstr(path,"/legacy/")){next_page++;cJSON_AddNumberToObject(reply,"nextIndex",next_page);return reply;}
    size_t length=0;assert(uploaded&&received<expected);
    const char *data=word(body,"data");assert(data&&!mbedtls_base64_decode(uploaded+received,expected-received,&length,(unsigned char *)data,strlen(data)));
    assert(length>0&&length<=24000);received+=(unsigned)length;cJSON_AddNumberToObject(reply,"received",received);return reply;
}
cJSON *cb_network_post(const char *path,const cJSON *body,int *status){
    assert(cloud);*status=200;
    if(strstr(path,"/legacy")){
        if(strstr(path,"/finish")){assert(next_page==pages);cJSON *j=receipt();cJSON_AddNumberToObject(j,"pageCount",pages);finalized++;return j;}
        strcpy(id,word(body,"bookId"));strcpy(version,word(body,"version"));pages=(unsigned)cJSON_GetArraySize(cJSON_GetObjectItem(body,"pages"));
        cJSON *j=receipt();cJSON_AddNumberToObject(j,"nextIndex",0);return j;
    }
    if(strstr(path,"/position")){assert(strstr(path,id)&&!strcmp(word(body,"sourceRevision"),source));positions++;return cJSON_Parse("{\"verified\":true}");}
    if(strstr(path,"/finish")){
        assert(strstr(path,id)&&received==expected);uint8_t digest[32];char actual[65];mbedtls_sha256(uploaded,received,digest,0);
        for(unsigned i=0;i<32;i++)sprintf(actual+2*i,"%02x",digest[i]);
        assert(!strcmp(actual,source));cJSON *j=receipt();cJSON_AddStringToObject(j,"sourceRevision",actual);finalized++;return j;
    }
    assert(!strcmp(word(body,"sha256"),source));expected=(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItem(body,"bytes"));uploaded=malloc(expected);
    cJSON *j=receipt();cJSON_AddNumberToObject(j,"received",0);return j;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void read_exact(const char *file,void *out,size_t size){
    FILE *f=fopen(file,"rb");
    assert(f&&fread(out,1,size,f)==size&&fclose(f)==0);
}
static unsigned render_default(uint8_t *frame,const uint8_t *original,const char *excerpt){
    return cb_raw_sharp_page_locked(frame,original,excerpt,0,false,NULL,NULL);
}
static bool frame_ink(const uint8_t *frame,unsigned x,unsigned y){
    return !(frame[y*66+x/8]&(128u>>(x%8)));
}
static void check_default_strokes(uint8_t *output,const uint8_t *original){
    const char *mixed="\xe7\x81\xaf\xef\xbc\x8c"; /* A Han character and fullwidth comma. */
    uint8_t *normal=malloc(CB_FRAME_BYTES);assert(normal);
    memcpy(normal,original,CB_FRAME_BYTES);
    bool exact=false;
    assert(cb_raw_sharp_page_locked(normal,original,mixed,2,false,&exact,NULL)==28&&exact);
    memcpy(output,original,CB_FRAME_BYTES);
    assert(render_default(output,original,mixed)==28);
    bool strengthened=false;
    for(unsigned row=104;row<132;row++)for(unsigned x=16;x<72;x++){
        const bool native=frame_ink(normal,x,row);
        const bool extend=x>16&&x+1<44&&frame_ink(normal,x-1,row)&&
                          !native&&!frame_ink(normal,x+1,row);
        assert(frame_ink(output,x,row)==(native||extend));
        strengthened|=extend;
    }
    assert(strengthened);
    assert(cb_raw_sharp_page_locked(output,original,mixed,4,false,&exact,NULL)==28&&exact);
    for(unsigned row=104;row<132;row++)for(unsigned x=16;x<72;x++){
        const bool extend=x!=16&&x!=44&&frame_ink(normal,x-1,row);
        assert(frame_ink(output,x,row)==(frame_ink(normal,x,row)||extend));
    }
    free(normal);
}
static void check_glyph_batching(unsigned pixels,const uint8_t *original,uint8_t *frame){
    /* Six nearby glyphs and a distant one, in non-atlas order with a repeat. */
    static const char text[]="\xe4\xba\x8c\xe4\xb8\x89\xe4\xb8\x80\xe4\xb8\x8b"
                             "\xe4\xb8\x81\xe4\xb8\x8a\xe4\xb8\x83\xe4\xb8\x80";
    uint8_t *unbatched=malloc(CB_FRAME_BYTES);assert(unbatched);
    memcpy(unbatched,original,CB_FRAME_BYTES);
    fail_glyph_dma=true;
    fail_glyph_window=true;sharp_seek_count=0;
    assert(render_default(unbatched,original,text)==pixels);
    assert(sharp_seek_count==7);

    fail_glyph_window=false;sharp_seek_count=0;sharp_read_count=0;
    previous_glyph=0;check_forward=true;
    memcpy(frame,original,CB_FRAME_BYTES);
    assert(render_default(frame,original,text)==pixels);
    check_forward=false;
    assert(sharp_seek_count==(pixels==28?3:2)&&sharp_read_count==sharp_seek_count+1);
    assert(!memcmp(frame,unbatched,CB_FRAME_BYTES));
    fail_glyph_dma=false;
    const unsigned prior_aligned_reads=aligned_glyph_reads;
    previous_glyph=0;check_forward=true;sharp_seek_count=0;
    memcpy(frame,original,CB_FRAME_BYTES);
    assert(render_default(frame,original,text)==pixels);
    check_forward=false;
    assert(aligned_glyph_reads==prior_aligned_reads+sharp_seek_count&&sharp_seek_count>0);
    assert(!memcmp(frame,unbatched,CB_FRAME_BYTES));
    free(unbatched);
}
static void check_typography(const char *path){
    assert(cb_raw_sharp_fonts_ready()==3);
    FILE *input=fopen(path,"rb");assert(input);
    assert(!fseek(input,0,SEEK_END));
    long bytes=ftell(input);assert(bytes>0&&bytes<4096);
    assert(!fseek(input,0,SEEK_SET));
    char text[4096];assert(fread(text,1,(size_t)bytes,input)==(size_t)bytes&&!fclose(input));
    text[bytes]=0;
    uint8_t *original=malloc(CB_FRAME_BYTES),*frame=malloc(CB_FRAME_BYTES);
    assert(original&&frame);
    memset(original,0xff,CB_FRAME_BYTES);
    const unsigned codes[]={34,379},sizes[]={28,24};
    for(unsigned i=0;i<2;i++){
        memcpy(frame,original,CB_FRAME_BYTES);
        bool exact=false;
        assert(cb_raw_sharp_page_locked(frame,original,text,codes[i],false,&exact,NULL)==sizes[i]);
        assert(exact&&!memcmp(frame,original,104*66)&&!memcmp(frame+700*66,original+700*66,92*66));
        char name[48];snprintf(name,sizeof(name),"typography-%u.raw",codes[i]);
        FILE *f=fopen(name,"wb");
        assert(f&&fwrite(frame,1,CB_FRAME_BYTES,f)==CB_FRAME_BYTES&&!fclose(f));
    }
    bool exact=true;
    assert(cb_raw_sharp_page_locked(frame,original,text,511,false,&exact,NULL)==28&&!exact);
    short_large_font=true;
    memset(original,0xf0,CB_FRAME_BYTES);memcpy(frame,original,CB_FRAME_BYTES);
    assert(cb_raw_sharp_page_locked(frame,original,text,34,false,&exact,NULL)==24&&!exact);
    assert(!memcmp(frame,original,124*66)&&!memcmp(frame+664*66,original+664*66,128*66));
    short_font=true;memcpy(frame,original,CB_FRAME_BYTES);
    assert(!cb_raw_sharp_page_locked(frame,original,text,34,false,&exact,NULL)&&!exact);
    assert(!memcmp(frame,original,CB_FRAME_BYTES));
    short_font=short_large_font=false;

    fail_glyph_scratch=true;exact=true;
    assert(!cb_raw_sharp_page_locked(frame,original,text,34,false,&exact,NULL)&&!exact);
    assert(!memcmp(frame,original,CB_FRAME_BYTES));
    fail_glyph_scratch=false;
    assert(cb_raw_sharp_page_locked(frame,original,text,34,false,&exact,NULL)==28&&exact);
    char tall[20 * 4 + 1];
    for(unsigned row=0;row<20;row++)memcpy(tall+row*4,"\xe7\x81\xaf\n",4);
    tall[sizeof(tall)-1]=0;
    memset(original,0xff,CB_FRAME_BYTES);memcpy(frame,original,CB_FRAME_BYTES);
    /* The requested spacing fails here, but default 28px can fit the page. */
    assert(cb_raw_sharp_page_locked(frame,original,tall,34,false,&exact,NULL)==28&&!exact);
    memcpy(frame,original,CB_FRAME_BYTES);
    assert(cb_raw_sharp_page_locked(frame,original,tall,34,true,&exact,NULL)==28&&exact);
    assert(memcmp(frame+700*66,original+700*66,80*66));
    assert(!memcmp(frame+780*66,original+780*66,12*66));
    free(frame);free(original);
}
static void check_sharp(const char *scenario,const cJSON *edition){
    const bool large=!strcmp(scenario,"large")||!strcmp(scenario,"large-only");
    const unsigned pixels=large?28:!strcmp(scenario,"sharp")?24:0;
    assert(cb_raw_sharp_font_ready()==(pixels!=0));
    if(pixels){
        uint8_t *original=malloc(CB_FRAME_BYTES),*expected=malloc(CB_FRAME_BYTES),*frame=malloc(CB_FRAME_BYTES);
        assert(original&&expected&&frame);
        memset(original,0xff,CB_FRAME_BYTES);
        memcpy(expected,original,CB_FRAME_BYTES);memcpy(frame,original,CB_FRAME_BYTES);
        assert(render_default(expected,original,"\xe7\x81\xaf\xe2\x96\xa1\xe7\x81\xaf")==pixels);
        assert(render_default(frame,original,"\xe7\x81\xaf\xee\x80\x80\xe7\x81\xaf")==pixels);
        assert(!memcmp(frame,expected,CB_FRAME_BYTES));
        free(frame);free(expected);free(original);
    }
    if(pixels){
        uint8_t footer[1856];
        assert(cb_raw_native_title_locked(footer,"\xe7\xab\xa0\xe8\x8a\x82"));
    }
    if(cb_raw_sharp_fonts_ready()&1u){
        uint8_t bitmap[1856],cell[72];
        assert(cb_raw_native_title_locked(bitmap,"阅读"));
        FILE *atlas=fopen("tf/reader-font-24.bin","rb");assert(atlas);
        assert(!fseek(atlas,8+0x9605*72,SEEK_SET)&&fread(cell,1,72,atlas)==72&&!fclose(atlas));
        for(unsigned y=0;y<24;y++){
            unsigned row=(unsigned)cell[y*3]<<16|(unsigned)cell[y*3+1]<<8|cell[y*3+2];
            row|=(row>>1)&~(row|(row<<1))&0xfffffeu;
            for(unsigned x=0;x<3;x++)assert(bitmap[y*58+x]==(uint8_t)((row>>(16-8*x))^255u));
        }
        FILE *title=fopen("native-title.raw","wb");
        assert(title&&fwrite(bitmap,1,sizeof(bitmap),title)==sizeof(bitmap)&&!fclose(title));
    }
    const cJSON *specs=cJSON_GetObjectItem(edition,"pages");
    assert(cJSON_GetArraySize(specs)==6);
    for(unsigned i=0;i<(large?5:2);i++){
        const cJSON *spec=cJSON_GetArrayItem(specs,(int)i);
        const cJSON *side_spec=cJSON_GetObjectItem(spec,"text");
        const char *frame_hash=word(spec,"sha256");
        const size_t packed_size=(size_t)cJSON_GetNumberValue(cJSON_GetObjectItem(spec,"bytes"));
        const size_t side_size=(size_t)cJSON_GetNumberValue(cJSON_GetObjectItem(side_spec,"bytes"));
        char filename[120];
        uint8_t *packed=malloc(packed_size),*raw=malloc(CB_FRAME_WIRE_BYTES),*frame=malloc(CB_FRAME_BYTES);
        char *side=malloc(side_size);
        cb_frozen_reading_t *reading=malloc(sizeof(*reading));
        assert(packed&&raw&&frame&&side&&reading);
        snprintf(filename,sizeof(filename),"tf/books/%s.ctz",frame_hash);
        read_exact(filename,packed,packed_size);
        unsigned long n=CB_FRAME_WIRE_BYTES;
        assert(uncompress(raw,&n,packed,packed_size)==Z_OK&&n==CB_FRAME_WIRE_BYTES);
        snprintf(filename,sizeof(filename),"tf/books/%s.txt",word(side_spec,"sha256"));
        read_exact(filename,side,side_size);
        assert(cb_reading_parse(side,side_size,id,version,i,spec,reading));
        assert(!strcmp(reading->frame_hash,frame_hash));
        assert(reading->page==i&&cb_reading_valid(reading));
        memcpy(frame,raw+8,CB_FRAME_BYTES);
        unsigned awaiting=0;
        assert(cb_raw_sharp_page_locked(frame,raw+8,reading->excerpt,0,false,NULL,&awaiting)==pixels);
        assert(awaiting==(pixels==24?(2u|CB_RAW_SYSTEM_FONT_READY):pixels==0?(3u|CB_RAW_SYSTEM_FONT_READY):0u));
        assert((memcmp(frame,raw+8,CB_FRAME_BYTES)!=0)==(pixels!=0));
        const unsigned top=large?104:124,bottom=large?700:664;
        assert(!memcmp(frame,raw+8,top*66));
        assert(!memcmp(frame+bottom*66,raw+8+bottom*66,(792-bottom)*66));
        if(pixels){
            snprintf(filename,sizeof(filename),"%s-page-%u.raw",large?"large":"sharp",i+1);
            FILE *f=fopen(filename,"wb");assert(f&&fwrite(frame,1,CB_FRAME_BYTES,f)==CB_FRAME_BYTES&&fclose(f)==0);
            snprintf(filename,sizeof(filename),"original-page-%u.raw",i+1);
            f=fopen(filename,"wb");assert(f&&fwrite(raw+8,1,CB_FRAME_BYTES,f)==CB_FRAME_BYTES&&fclose(f)==0);
            memcpy(frame,raw+8,CB_FRAME_BYTES);
            short_font=true;
            assert(!render_default(frame,raw+8,reading->excerpt)&&!memcmp(frame,raw+8,CB_FRAME_BYTES));
            short_font=false;
            const char missing[]="\xe7\x81\xaf\xf0\x9f\x8c\x88";
            assert(!render_default(frame,raw+8,missing)&&!memcmp(frame,raw+8,CB_FRAME_BYTES));
            char overflow[3+24+4];
            memcpy(overflow,"\xe7\x81\xaf",3);
            memset(overflow+3,'\n',24);
            memcpy(overflow+27,"\xe7\x81\xaf",4);
            assert(!render_default(frame,raw+8,overflow)&&!memcmp(frame,raw+8,CB_FRAME_BYTES));
            cb_rec_pressed=true;
            assert(!render_default(frame,raw+8,reading->excerpt)&&!memcmp(frame,raw+8,CB_FRAME_BYTES));
            cb_rec_pressed=false;
            if(i==1){
                check_glyph_batching(pixels,raw+8,frame);
                memcpy(frame,raw+8,CB_FRAME_BYTES);
                uint64_t started=host_time;
                seek_delay_ms=3;previous_glyph=0;check_forward=true;
                assert(render_default(frame,raw+8,reading->excerpt)==pixels);
                assert(host_time>started&&host_time-started<850);check_forward=false;
                memcpy(frame,raw+8,CB_FRAME_BYTES);
                seek_delay_ms=425;
                started=host_time;
                assert(!cb_raw_sharp_page_locked(frame,raw+8,reading->excerpt,0,false,NULL,&awaiting)&&
                       !memcmp(frame,raw+8,CB_FRAME_BYTES));
                assert(awaiting==((pixels==24?2u:0u)|CB_RAW_SYSTEM_FONT_READY));
                assert(host_time-started==850);
                seek_delay_ms=0;
                sharp_read_count=0;interrupt_during_seek=true;
                assert(!render_default(frame,raw+8,reading->excerpt)&&!memcmp(frame,raw+8,CB_FRAME_BYTES));
                assert(sharp_read_count==1&&cb_rec_pressed); /* Header only; REC blocked glyph read. */
                interrupt_during_seek=false;cb_rec_pressed=false;
            }
        }
        assert(cb_reading_valid(reading)&&!strcmp(reading->frame_hash,frame_hash));
        free(reading);free(side);free(frame);free(raw);free(packed);
    }
    if(large){
        /* Nineteen fullwidth glyphs on each original hard line require
           two 28px rows. An entire 24px page still fits exactly. */
        char dense[17*58+1];size_t length=0;
        for(unsigned row=0;row<17;row++){
            for(unsigned col=0;col<19;col++){
                memcpy(dense+length,"\xe7\x81\xaf",3);length+=3;
            }
            dense[length++]='\n';
        }
        dense[length]=0;
        uint8_t *original=malloc(CB_FRAME_BYTES),*output=malloc(CB_FRAME_BYTES);
        assert(original&&output);
        memset(original,0xf0,CB_FRAME_BYTES);memcpy(output,original,CB_FRAME_BYTES);
        const unsigned fallback=!strcmp(scenario,"large-only")?0:24;
        assert(render_default(output,original,dense)==fallback);
        bool exact=true;
        memcpy(output,original,CB_FRAME_BYTES);
        assert(cb_raw_sharp_page_locked(output,original,dense,380,false,&exact,NULL)==fallback&&!exact);
        assert(!memcmp(output,original,124*66)&&!memcmp(output+664*66,original+664*66,128*66));
        assert((memcmp(output,original,CB_FRAME_BYTES)!=0)==(fallback!=0));
        /* Twenty native rows fit with a 29px final pitch, but not with 31px. */
        char tall[20*4+1];
        for(unsigned row=0;row<20;row++)memcpy(tall+row*4,"\xe7\x81\xaf\n",4);
        tall[sizeof(tall)-1]=0;
        memcpy(output,original,CB_FRAME_BYTES);
        assert(render_default(output,original,tall)==28);
        bool last_ink=false;
        for(unsigned y=655;y<683;y++)for(unsigned x=16;x<44;x++)last_ink|=frame_ink(output,x,y);
        assert(last_ink);
        assert(!memcmp(output,original,104*66)&&!memcmp(output+700*66,original+700*66,92*66));
        check_default_strokes(output,original);
        free(output);free(original);
    }
    cb_raw_sharp_font_invalidate_locked();
    assert(!cb_raw_sharp_font_ready());
}
#endif
int main(int argc,char **argv){
    fail_glyph_reads=getenv("CB_TEST_FAIL_GLYPH_READS")!=NULL;
    corrupt_spool=getenv("CB_TEST_CORRUPT_SPOOL")!=NULL;
    low_publish_space=getenv("CB_TEST_LOW_PUBLISH_SPACE")!=NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
    indexing_markers=true;
    change_marker_prefix=getenv("CB_TEST_DRIFT_MARKER_PREFIX")!=NULL;
    remove_during_last_font_hash=getenv("CB_TEST_REMOVE_AT_FONT_COMPLETION")!=NULL;
    hide_oversized_font_stat=getenv("CB_TEST_OVERSIZED_FONT_AFTER_STAT")!=NULL;
    fail_font_dma=getenv("CB_TEST_FAIL_FONT_DMA")!=NULL;
    small_font_dma=getenv("CB_TEST_SMALL_FONT_DMA")!=NULL;
    limited_font_dma=getenv("CB_TEST_LIMITED_FONT_DMA")!=NULL;
#endif
    const bool system_fixture=getenv("CB_TEST_SYSTEM_READER")!=NULL;
    for(unsigned i=0;i<(system_fixture?20u:4u);i++)cb_raw_local_step();
#ifdef CB_BOARD_V3_NON_TOUCH
    indexing_markers=false;
    if(system_fixture){
        assert(cb_raw_sharp_fonts_ready()==(2u|CB_RAW_SYSTEM_FONT_READY)&&atlas_publications==1);
        assert(!font_opens[0]&&!font_opens[1]&&!font_opens[2]&&!legacy_font_reads);
        uint8_t *frame=malloc(CB_FRAME_BYTES),*original=malloc(CB_FRAME_BYTES);assert(frame&&original);
        memset(original,0xff,CB_FRAME_BYTES);memcpy(frame,original,CB_FRAME_BYTES);
        tf_removed=true;
        assert(cb_raw_sharp_fonts_ready()==(2u|CB_RAW_SYSTEM_FONT_READY));
        xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
        assert(render_default(frame,original,"清晰的阅读文字。\n直接导入中文。\n")==28);
        xSemaphoreGive(cb_fs_lock);
        FILE *native=fopen("system-render.raw","wb");
        assert(native&&fwrite(frame,1,CB_FRAME_BYTES,native)==CB_FRAME_BYTES&&!fclose(native));
        char dense[17*(18*3+1)+1],*out=dense;
        for(unsigned row=0;row<17;row++){
            for(unsigned col=0;col<18;col++){memcpy(out,"清",3);out+=3;}
            *out++='\n';
        }
        *out=0;memcpy(frame,original,CB_FRAME_BYTES);
        xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
        assert(render_default(frame,original,dense)==24);
        xSemaphoreGive(cb_fs_lock);
        native=fopen("system-dense.raw","wb");
        assert(native&&fwrite(frame,1,CB_FRAME_BYTES,native)==CB_FRAME_BYTES&&!fclose(native));
        tf_removed=false;
        free(original);free(frame);
    }
    if(remove_during_last_font_hash){
        assert(tf_removed&&!font_stream_open&&font_opens[2]==1);
        tf_removed=false; /* Expose an incorrectly published bit before any new scan. */
        assert(!cb_raw_sharp_fonts_ready());
        return 0;
    }
    const unsigned font_chunk=fail_font_dma?1024:(small_font_dma||limited_font_dma)?2048:4096;
    if(hide_oversized_font_stat){
        assert(!font_stream_open&&font_opens[2]==1&&font_hashes[2]==(font_sizes[2]+font_chunk-1)/font_chunk);
        assert(cb_raw_sharp_fonts_ready()==1);
    }
    if(getenv("CB_TEST_EXPECT_FONT_STREAMS")){
        assert(cb_raw_sharp_fonts_ready()==3&&font_opens[1]==1&&font_opens[2]==1&&atlas_publications==2);
        for(unsigned i=1;i<=2;i++){
            assert(font_reads[i]==(font_sizes[i]+font_chunk-1)/font_chunk);
            assert(font_reads[i]==font_hashes[i]&&font_reads[i]==font_yields[i]);
        }
    }
    if(getenv("CB_TEST_EXPECT_FONT_ONLY_PROVISION")){
        assert(!strcmp(cb_raw_font_state(),"tf_28_ready")&&font_opens[0]==1);
        assert(font_hashes[0]==font_yields[0]);
    }
    if(getenv("CB_TEST_EXPECT_LEGACY_DEFERRED"))assert(!legacy_font_reads&&!font_opens[0]);
    if(getenv("CB_TEST_EXPECT_FRESH_MARKER_READBACK"))
        assert(marker_readbacks&&marker_admissions==marker_readbacks&&!marker_chunks&&!marker_rechecks);
    if(getenv("CB_TEST_EXPECT_EXISTING_MARKER_CHUNKS"))
        assert(marker_chunks>1&&!marker_readbacks&&marker_rechecks&&marker_admissions==marker_rechecks);
    if(getenv("CB_TEST_EXPECT_LEGACY_AUTHOR"))assert(legacy_author_recoveries==1);
    if(change_marker_prefix)
        assert(marker_chunks&&marker_rechecks&&!marker_readbacks&&!marker_admissions);
    expect_index("idle",false,0);
    if(!cb_raw_status()[0]||!strcmp(cb_raw_status(),"TF books imported")){
        unsigned scanned=inbox_enumerations;
        cb_raw_shelf_opened();cb_raw_local_step();
        assert(inbox_enumerations==scanned);
    }
#endif
    if(low_publish_space)assert(reclaimed);
    cb_raw_upload_step();puts(cb_raw_font_state());puts(cb_raw_status());
    if(argc==1)return 0;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(argc==3&&!strcmp(argv[1],"typography")){check_typography(argv[2]);return 0;}
#endif
    cloud=true;assert(argc==3);FILE *f=fopen(argv[2],"rb");assert(f);fseek(f,0,SEEK_END);long len=ftell(f);
    char *buf=malloc((size_t)len);fseek(f,0,SEEK_SET);assert(fread(buf,1,(size_t)len,f)==(size_t)len);fclose(f);
    cJSON *root=cJSON_ParseWithLength(buf+64,(size_t)len-64),*edition=cJSON_GetObjectItem(root,"manifest");
    strcpy(id,word(edition,"bookId"));strcpy(version,word(edition,"version"));strcpy(source,word(edition,"sourceRevision"));
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!strcmp(argv[1],"sharp")||!strcmp(argv[1],"font-fallback")||
       !strcmp(argv[1],"large")||!strcmp(argv[1],"large-only")){
        check_sharp(argv[1],edition);free(buf);cJSON_Delete(root);return 0;
    }
#endif
    if(!strcmp(argv[1],"raw"))assert(cb_raw_upload_request(word(root,"inboxName"),id,source));
    else assert(cb_raw_legacy_request(CB_MEDIA_TF,edition));
    for(unsigned i=0;i<2048&&!finalized;i++)cb_raw_upload_step();
    assert(finalized==1);
    if(!strcmp(argv[1],"raw")){
        cb_frozen_reading_t r={.page=0,.end_offset=1};strcpy(r.book_id,id);strcpy(r.book_version,version);strcpy(r.source_revision,source);
        strcpy(r.frame_hash,source);strcpy(r.chapter_id,"ch_0");strcpy(r.excerpt,"A");
        assert(cb_raw_position(&r)&&positions==1);
    }
    free(uploaded);free(buf);cJSON_Delete(root);return 0;
}
