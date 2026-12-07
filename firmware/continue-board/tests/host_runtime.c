#include "app.h"
#include "esp_partition.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
SemaphoreHandle_t cb_lock,cb_fs_lock,cb_hw_lock;
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_safe,cb_memory_ok,cb_storage_ready,cb_wifi_ready,cb_rec_pressed;
atomic_bool cb_shutdown_requested;
bool cb_power_shutting_down(void){return cb_shutdown_requested;}
atomic_uint cb_pending;
uint8_t *cb_pcm;
char cb_boot_id[33],cb_hardware_id[33],cb_last_error[160],cb_record_state[32],cb_record_id[CB_ID];
cb_mode_t cb_mode;
bool cb_time_known;uint64_t cb_unix_ms,cb_sync_ms;
cb_bundle_t cb_bundle;cb_page_t cb_displayed;
char cb_display_revision[CB_REVISION];
bool cb_display_valid,cb_display_context_valid;
char cb_notice[40];
int cb_selected=-1,cb_display_requested=-1;
void cb_error(const char *s){snprintf(cb_last_error,sizeof(cb_last_error),"%s",s);}
uint64_t host_time=12345;
uint64_t cb_now(void){return host_time;}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_network_wake(void){}
#endif
static const esp_partition_t partition={.address=0x210000,.size=0xdf0000};
static const esp_partition_t ota_outbox={.address=0x210000,.size=0x610000};
static const esp_partition_t ota_cache={.address=0x820000,.size=0x1f0000};
static long position(const esp_partition_t *region,size_t offset){return (long)(region->address-partition.address+offset);}
int host_fail_after=-1,host_operations;
size_t host_erase_offset,host_erase_bytes;
unsigned host_erase_calls;
static FILE *image(void){FILE *f=fopen(getenv("CB_TEST_IMAGE"),"r+b");assert(f);return f;}
static bool failed(void){host_operations++;return host_fail_after>=0&&host_operations>=host_fail_after;}
const esp_partition_t *esp_partition_find_first(int type,int subtype,const char *name){(void)type;(void)subtype;bool ota=getenv("CB_TEST_OTA_LAYOUT")!=NULL;
    if(!strcmp(name,"outbox"))return ota?&ota_outbox:&partition;
    if(ota&&!strcmp(name,"pagecache"))return &ota_cache;
    return NULL;}
int esp_partition_read(const esp_partition_t *p,size_t offset,void *out,size_t n){
    if(offset+n>p->size)return ESP_FAIL;
    FILE *f=image();assert(!fseek(f,position(p,offset),SEEK_SET));size_t read=fread(out,1,n,f);fclose(f);return read==n?ESP_OK:ESP_FAIL;
}
int esp_partition_write(const esp_partition_t *p,size_t offset,const void *data,size_t n){
    if(offset+n>p->size)return ESP_FAIL;
    bool fail=failed();size_t amount=fail?n/2:n;
    FILE *f=image();assert(!fseek(f,position(p,offset),SEEK_SET));unsigned char *old=malloc(amount?amount:1);assert(old);
    assert(fread(old,1,amount,f)==amount);
    for(size_t i=0;i<amount;i++){assert((old[i]&((const unsigned char *)data)[i])==((const unsigned char *)data)[i]);old[i]&=((const unsigned char *)data)[i];}
    assert(!fseek(f,position(p,offset),SEEK_SET));assert(fwrite(old,1,amount,f)==amount);fflush(f);fclose(f);free(old);return fail?ESP_FAIL:ESP_OK;
}
int esp_partition_erase_range(const esp_partition_t *p,size_t offset,size_t n){
    assert(!(offset%4096)&&!(n%4096));if(offset+n>p->size)return ESP_FAIL;
    host_erase_offset=offset;host_erase_bytes=n;host_erase_calls++;
    bool fail=failed();size_t amount=fail?n/2:n;unsigned char buffer[4096];memset(buffer,0xff,sizeof(buffer));
    FILE *f=image();assert(!fseek(f,position(p,offset),SEEK_SET));
    while(amount){size_t count=amount>sizeof(buffer)?sizeof(buffer):amount;assert(fwrite(buffer,1,count,f)==count);amount-=count;}
    fflush(f);fclose(f);return fail?ESP_FAIL:ESP_OK;
}
void mbedtls_sha256_init(mbedtls_sha256_context *c){memset(c,0,sizeof(*c));}
int mbedtls_sha256_starts(mbedtls_sha256_context *c,int is224){
    if(is224)return -1;
    BCRYPT_ALG_HANDLE algorithm=NULL;BCRYPT_HASH_HANDLE hash=NULL;DWORD bytes=0,len=0;
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,NULL,0))return -1;
    if(BCryptGetProperty(algorithm,BCRYPT_OBJECT_LENGTH,(PUCHAR)&len,sizeof(len),&bytes,0)){BCryptCloseAlgorithmProvider(algorithm,0);return -1;}
    c->object=malloc(len);c->algorithm=algorithm;
    if(!c->object||BCryptCreateHash(algorithm,&hash,c->object,len,NULL,0,0))return -1;
    c->hash=hash;return 0;
}
int mbedtls_sha256_update(mbedtls_sha256_context *c,const unsigned char *data,size_t n){return BCryptHashData(c->hash,(PUCHAR)data,(ULONG)n,0)?-1:0;}
int mbedtls_sha256_finish(mbedtls_sha256_context *c,unsigned char *out){return BCryptFinishHash(c->hash,out,32,0)?-1:0;}
void mbedtls_sha256_free(mbedtls_sha256_context *c){if(c->hash)BCryptDestroyHash(c->hash);if(c->algorithm)BCryptCloseAlgorithmProvider(c->algorithm,0);free(c->object);memset(c,0,sizeof(*c));}
int mbedtls_sha256(const unsigned char *data,size_t n,unsigned char *out,int is224){mbedtls_sha256_context c;mbedtls_sha256_init(&c);int r=mbedtls_sha256_starts(&c,is224);if(!r)r=mbedtls_sha256_update(&c,data,n);if(!r)r=mbedtls_sha256_finish(&c,out);mbedtls_sha256_free(&c);return r;}
unsigned host_delay_calls,host_decode_calls;
size_t host_decode_max_bytes;
unsigned host_cancel_decode_after;
bool host_cancel_shutdown;
void vTaskDelay(uint32_t ticks){
    assert(ticks>0);host_delay_calls++;host_time+=ticks;
    if(host_cancel_decode_after&&host_decode_calls>=host_cancel_decode_after){
        if(host_cancel_shutdown)cb_shutdown_requested=true;else cb_record_active=true;
    }
}
int mbedtls_base64_decode(unsigned char *out,size_t cap,size_t *length,const unsigned char *data,size_t n){
    host_decode_calls++;if(n>host_decode_max_bytes)host_decode_max_bytes=n;
    DWORD size=(DWORD)cap;BOOL ok=CryptStringToBinaryA((LPCSTR)data,(DWORD)n,CRYPT_STRING_BASE64,out,&size,NULL,NULL);*length=size;return ok?0:-1;
}
int mbedtls_base64_encode(unsigned char *out,size_t cap,size_t *length,const unsigned char *data,size_t n){
    DWORD size=(DWORD)cap;BOOL ok=CryptBinaryToStringA(data,(DWORD)n,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,(LPSTR)out,&size);*length=ok?strlen((char *)out):size;return ok?0:-1;
}
#ifdef CB_TEST_LOCKS
bool host_fs_locked,host_fs_contended;unsigned host_fs_waits;
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){
 if(h==cb_fs_lock){
  if(host_fs_contended){if(!ticks)return 0;host_fs_waits++;host_fs_contended=false;}
  assert(!host_fs_locked);host_fs_locked=true;
 }return 1;
}
void xSemaphoreGive(SemaphoreHandle_t h){if(h==cb_fs_lock){assert(host_fs_locked);host_fs_locked=false;}}
#endif
