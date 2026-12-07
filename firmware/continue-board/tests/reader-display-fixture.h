#pragma once
#include "books.h"
#include "media.h"
#include "mbedtls/sha256.h"
char cb_hardware_id[33]="test-board";
void cb_settings_record_owner(char out[65]){out[0]=0;}
/* Most tests use only the built-in book. The shelf race also has one verified
 * in-memory TF marker, with no need to render its body. */
#define TEST_ZERO_SHA "0000000000000000000000000000000000000000000000000000000000000000"
static const char shelf_marker[]=TEST_ZERO_SHA
    "{\"manifest\":{\"bookId\":\"host_extra\",\"version\":\"" TEST_ZERO_SHA
    "\",\"title\":\"Another book\",\"pages\":[{}]}}";
static bool shelf_test_tf(void){return getenv("CB_READER_SHELF_RACE")!=NULL;}
bool cb_media_ready(cb_media_t m){return shelf_test_tf()&&m==CB_MEDIA_TF;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_media_tf_reader_locked(const char *path,bool (*read)(FILE *,void *),void *context){
    if(!shelf_test_tf()||strcmp(path,"books/extra.book"))return false;
    FILE *file=tmpfile();
    if(!file)return false;
    bool ok=fwrite(shelf_marker,1,sizeof(shelf_marker)-1,file)==sizeof(shelf_marker)-1&&
        !fseek(file,0,SEEK_SET)&&read(file,context)&&!ferror(file);
    return fclose(file)==0&&ok;
}
#endif
uint64_t cb_media_free_locked(cb_media_t m){(void)m;return 0;}
int64_t cb_media_size_locked(cb_media_t m,const char *p){
    return cb_media_ready(m)&&!strcmp(p,"books/extra.book")?(int64_t)sizeof(shelf_marker)-1:-1;
}
bool cb_media_read_locked(cb_media_t m,const char *p,size_t o,void *d,size_t n){
    if(cb_media_size_locked(m,p)<0||o>sizeof(shelf_marker)-1||n>sizeof(shelf_marker)-1-o)return false;
    memcpy(d,shelf_marker+o,n);return true;
}
bool cb_media_write_locked(cb_media_t m,const char *p,size_t o,const void *d,size_t n,bool t){(void)m;(void)p;(void)o;(void)d;(void)n;(void)t;return false;}
bool cb_media_atomic_locked(cb_media_t m,const char *p,const void *d,size_t n){(void)m;(void)p;(void)d;(void)n;return false;}
bool cb_media_remove_locked(cb_media_t m,const char *p){(void)m;(void)p;return false;}
bool cb_media_rename_locked(cb_media_t m,const char *a,const char *b){(void)m;(void)a;(void)b;return false;}
bool cb_media_list_locked(cb_media_t m,const char *p,cb_media_visit_t v,void *c){
    return cb_media_ready(m)&&!strcmp(p,"books")&&v("extra.book",c);
}
bool cb_book_source_available(cb_book_source_t source){
    (void)source;
    return false;
}
cJSON *cb_book_request(cb_book_source_t source,const char *path,const cJSON *body,size_t cap,int *status){
    (void)source;
    (void)path;
    (void)body;
    (void)cap;
    *status=-1;
    return NULL;
}
int mbedtls_sha256(const unsigned char *p,size_t n,unsigned char *d,int b){
    (void)b;
    if(!shelf_test_tf()||n!=sizeof(shelf_marker)-65||memcmp(p,shelf_marker+64,n))return -1;
    memset(d,0,32);return 0;
}
int mbedtls_base64_decode(unsigned char *o,size_t c,size_t *n,const unsigned char *i,size_t l){(void)o;(void)c;(void)n;(void)i;(void)l;return -1;}
