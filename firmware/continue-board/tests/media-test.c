#include "app.h"
#include "media.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <sys/stat.h>
#include <direct.h>
#include <io.h>
#define fsync _commit
#define mkdir(path,mode) _mkdir(path)
#include "../main/media.c"
static uint8_t *flash;
static int fail_after=-1,writes;
static unsigned erases,reads;
static const esp_partition_t fake_partition={.address=0x210000,.size=0xdf0000};
static const esp_partition_t split_media={.address=0xc20000,.size=0x3e0000};
static bool migrated;
atomic_bool cb_storage_ready=true;
bool cb_spi_card_ready(void){return false;}
void cb_spi_card_failed(void){}
const char *cb_spi_card_state(void){return "absent";}
unsigned cb_spi_card_allocation_unit(void){return 32768;}
const esp_partition_t *esp_partition_find_first(int type,int subtype,const char *name){
 (void)type;(void)subtype;
 if(!strcmp(name,"media"))return migrated?&split_media:NULL;
 assert(!strcmp(name,"outbox"));return &fake_partition;
}
static size_t physical_offset(const esp_partition_t *p,size_t offset,size_t n){
 assert(p==(migrated?&split_media:&fake_partition)&&offset+n<=p->size);
 size_t absolute=p->address-fake_partition.address+offset;
 assert(absolute>=TAIL_BASE&&absolute+n<=0xdf0000);
 return absolute;
}
int esp_partition_read(const esp_partition_t *p,size_t offset,void *out,size_t n){reads++;memcpy(out,flash+physical_offset(p,offset,n),n);return 0;}
int esp_partition_write(const esp_partition_t *p,size_t offset,const void *in,size_t n){offset=physical_offset(p,offset,n);if(fail_after>=0&&writes++>=fail_after)return -1;for(size_t i=0;i<n;i++){assert((flash[offset+i]&((const uint8_t *)in)[i])==((const uint8_t *)in)[i]);flash[offset+i]&=((const uint8_t *)in)[i];}return 0;}
int esp_partition_erase_range(const esp_partition_t *p,size_t offset,size_t n){offset=physical_offset(p,offset,n);assert(offset%4096==0&&n%4096==0);erases++;if(fail_after>=0&&writes++>=fail_after)return -1;memset(flash+offset,255,n);return 0;}
int main(int argc,char **argv){
 assert(argc==2);flash=malloc(0xdf0000);memset(flash,0x35,TAIL_BASE);memset(flash+TAIL_BASE,255,TAIL_BYTES);
 if(!strcmp(argv[1],"nonblank")){flash[TAIL_BASE+123]=0;assert(!cb_media_init_locked()&&erases==0);assert(flash[TAIL_BASE+123]==0);puts("PASS LittleFS: nonblank unknown tail never formats");return 0;}
 assert(cb_media_init_locked());assert(cb_media_free_locked(CB_MEDIA_INTERNAL)>3*1024*1024);
 uint64_t before=cb_media_free_locked(CB_MEDIA_INTERNAL);unsigned measured=reads;
 assert(cb_media_free_locked(CB_MEDIA_INTERNAL)==before&&reads==measured);
 uint8_t block[8192]={0};
 assert(cb_media_write_locked(CB_MEDIA_INTERNAL,"books/capacity",0,block,sizeof(block),true));
 assert(cb_media_free_locked(CB_MEDIA_INTERNAL)<before);
 assert(cb_media_remove_locked(CB_MEDIA_INTERNAL,"books/capacity"));
 assert(cb_media_free_locked(CB_MEDIA_INTERNAL)==before);
 const char payload[]="verified old edition";char got[sizeof(payload)];
 assert(cb_media_atomic_locked(CB_MEDIA_INTERNAL,"books/book.book",payload,sizeof(payload)));
 lfs_unmount(&fs);internal_ready=false;migrated=true;assert(cb_media_init_locked());
 assert(cb_media_read_locked(CB_MEDIA_INTERNAL,"books/book.book",0,got,sizeof(got))&&!memcmp(got,payload,sizeof(got)));
 for(int cut=0;cut<6;cut++){
  fail_after=cut;writes=0;(void)cb_media_atomic_locked(CB_MEDIA_INTERNAL,"books/new.book",payload,sizeof(payload));fail_after=-1;
  lfs_unmount(&fs);internal_ready=false;assert(cb_media_init_locked());
  assert(cb_media_read_locked(CB_MEDIA_INTERNAL,"books/book.book",0,got,sizeof(got))&&!memcmp(got,payload,sizeof(got)));
 }
 assert(!cb_media_write_locked(CB_MEDIA_INTERNAL,"../recordings/private",0,payload,sizeof(payload),true));
 assert(!range(TAIL_BYTES/BLOCK,0,16)&&!range(0,4090,16));
 for(unsigned i=0;i<TAIL_BASE;i++)assert(flash[i]==0x35);
 puts("PASS LittleFS: real mount/write/recovery, interrupted replacement retains old edition, strict tail bounds and path scope");free(flash);return 0;
}
