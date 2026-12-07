#include "app.h"
#include "card_audio.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include <assert.h>
#include <direct.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define fsync _commit
#define mkdir(path,mode) _mkdir(path)
#include "../main/media.c"

bool cb_spi_card_ready(void){return false;}
void cb_spi_card_failed(void){}
const char *cb_spi_card_state(void){return "absent";}
unsigned cb_spi_card_allocation_unit(void){return 0;}
static unsigned hints[2];
int nvs_open(const char *name,int mode,nvs_handle_t *h){
    (void)mode;*h=!strcmp(name,"cb_card")?0:1;return ESP_OK;
}
int nvs_get_u32(nvs_handle_t h,const char *key,uint32_t *out){(void)key;*out=hints[h];return ESP_OK;}
int nvs_set_u32(nvs_handle_t h,const char *key,uint32_t value){(void)key;hints[h]=value;return ESP_OK;}
int nvs_commit(nvs_handle_t h){(void)h;return ESP_OK;}
void nvs_close(nvs_handle_t h){(void)h;}

int main(int argc,char **argv){
    assert(argc==2&&!_putenv_s("CB_TEST_IMAGE",argv[1]));
    FILE *image=fopen(argv[1],"wb");assert(image);
    uint8_t block[4096];memset(block,0xff,sizeof(block));
    for(unsigned i=0;i<0xdf0000/sizeof(block);i++)assert(fwrite(block,1,sizeof(block),image)==sizeof(block));
    assert(!fclose(image));
    cb_storage_ready=true;assert(cb_media_init_locked());cb_card_audio_mount_locked();
    const char book[]="old book";assert(cb_media_atomic_locked(CB_MEDIA_INTERNAL,"books/original",book,sizeof(book)));
    enum {BYTES=16000*2*5};
    uint8_t *pcm=malloc(BYTES),*readback=malloc(BYTES);assert(pcm&&readback);
    cb_record_extra_t extra={.session_id="offline-session",.session_ended=true};
    cb_record_t record={.bytes=BYTES,.duration_ms=5000,.context={.kind="inspiration"}};
    unsigned count=0;int slot;
    while((slot=cb_card_reserve_locked())>=0){
        assert(slot>=CB_FLASH_FILE_BASE&&count<CB_FLASH_FILE_SLOTS);
        snprintf(record.id,sizeof(record.id),"offline-%u",count);
        memset(pcm,(int)count,BYTES);uint8_t digest[32];assert(!mbedtls_sha256(pcm,BYTES,digest,0));
        for(unsigned i=0;i<32;i++)snprintf(record.hash+2*i,3,"%02x",digest[i]);
        assert(cb_card_commit_locked(slot,&record,&extra,pcm));count++;
    }
    assert(count>3&&cb_pending==count&&cb_media_free_locked(CB_MEDIA_INTERNAL)>=262144);
    assert(!lfs_unmount(&fs));internal_ready=false;cb_pending=0;
    assert(cb_media_init_locked());cb_card_audio_mount_locked();assert(cb_pending==count);
    bool seen[CB_FLASH_FILE_SLOTS]={0};
    for(unsigned i=0;i<count;i++){
        assert(cb_card_peek_locked(&slot,&record)&&record.bytes==BYTES);
        unsigned number;assert(sscanf(record.id,"offline-%u",&number)==1&&number<count&&!seen[number]);
        seen[number]=true;assert(cb_card_read_locked(slot,0,readback,BYTES));
        memset(pcm,(int)number,BYTES);assert(!memcmp(pcm,readback,BYTES));
        assert(cb_card_ack_locked(slot,&record));
    }
    assert(!cb_pending&&cb_card_reserve_locked()>=CB_FLASH_FILE_BASE);
    char text[sizeof(book)];assert(cb_media_read_locked(CB_MEDIA_INTERNAL,"books/original",0,text,sizeof(text))&&!memcmp(text,book,sizeof(book)));
    assert(!lfs_unmount(&fs));free(readback);free(pcm);assert(!remove(argv[1]));
    printf("PASS production LittleFS: %u five-second originals, remount, readback, release, previous book intact\n",count);
    return 0;
}
