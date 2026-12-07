#include "app.h"
#include "media.h"
#include "raw_book_assets.h"
#include "shared_spi.h"
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "lfs.h"
#include "../cmake/tf-disk-status.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
/* Raw audio/cache occupy [0,0xA10000). No operation may cross this boundary. */
enum {TAIL_BASE=0xA10000,TAIL_BYTES=0x3E0000,BLOCK=4096};
static const esp_partition_t *partition;
static size_t disk_base;
static lfs_t fs;
/* All LittleFS allocation changes go through these partition callbacks under
   cb_fs_lock. Heartbeats may reuse the last traversal until any write. */
static int64_t internal_free=-1;
static struct lfs_config config;
static bool internal_ready;
static const char *internal_state="not_initialized";
static bool range(lfs_block_t block,lfs_off_t offset,lfs_size_t size){
 return block<TAIL_BYTES/BLOCK&&offset<=BLOCK&&size<=BLOCK-offset;
}
static int disk_read(const struct lfs_config *c,lfs_block_t block,lfs_off_t off,void *out,lfs_size_t n){
 (void)c;return range(block,off,n)&&esp_partition_read(partition,disk_base+block*BLOCK+off,out,n)==ESP_OK?0:LFS_ERR_IO;
}
static int disk_prog(const struct lfs_config *c,lfs_block_t block,lfs_off_t off,const void *data,lfs_size_t n){
 internal_free=-1;
 (void)c;if(!range(block,off,n))return LFS_ERR_IO;
 /* LittleFS cache may live in PSRAM; flash writes always use an internal copy. */
 uint8_t buffer[256];const uint8_t *p=data;
 while(n){size_t count=n>sizeof(buffer)?sizeof(buffer):n;memcpy(buffer,p,count);
  if(esp_partition_write(partition,disk_base+block*BLOCK+off,buffer,count)!=ESP_OK)return LFS_ERR_IO;
  p+=count;off+=count;n-=count;
 }return 0;
}
static int disk_erase(const struct lfs_config *c,lfs_block_t block){
 internal_free=-1;
 (void)c;return range(block,0,BLOCK)&&esp_partition_erase_range(partition,disk_base+block*BLOCK,BLOCK)==ESP_OK?0:LFS_ERR_IO;
}
static int disk_sync(const struct lfs_config *c){(void)c;return 0;}
static bool path_ok(const char *path){
#ifdef CB_BOARD_V3_NON_TOUCH
 if(path&&(!strcmp(path,CB_RAW_SHARP_FONT_NAME)||!strcmp(path,CB_RAW_LARGE_FONT_NAME)))return true;
#endif
 if(path&&(!strcmp(path,"Inbox")||!strcmp(path,"reader-font.bin")))return true;
 /* Only one filename supplied by the card's directory enumeration. Keep
    external Unicode filenames isolated from machine-owned book/cache paths. */
 if(path&&!strncmp(path,"Inbox/",6)){
  const char *name=path+6;
  if(!*name||strlen(name)>255||!strcmp(name,".")||!strcmp(name,".."))return false;
  for(const unsigned char *p=(const unsigned char *)name;*p;p++)
   if(*p<32||*p==127||*p=='/'||*p=='\\'||*p==':')return false;
  return true;
 }
 if(!path||!*path||strlen(path)>190||path[0]=='/'||strstr(path,".."))return false;
 for(const char *p=path;*p;p++)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='/'||*p=='_'||*p=='-'||*p=='.'))return false;
 return !strcmp(path,"books")||!strcmp(path,"recordings")||!strcmp(path,"tmp")||!strncmp(path,"books/",6)||!strncmp(path,"recordings/",11)||!strncmp(path,"tmp/",4);
}
static bool tf_path(const char *path,char out[288]){
 if(!path_ok(path)||!cb_spi_card_ready())return false;
 snprintf(out,288,"/tf/Continue/%s",path);return true;
}
bool cb_media_ready(cb_media_t volume){return volume==CB_MEDIA_TF?cb_spi_card_ready():internal_ready;}
bool cb_media_prepare_tf_locked(void){
 if(!cb_spi_card_ready())return false;
 const char *dirs[]={"/tf/Continue","/tf/Continue/books","/tf/Continue/recordings","/tf/Continue/tmp","/tf/Continue/Inbox"};
 for(unsigned i=0;i<sizeof(dirs)/sizeof(dirs[0]);i++){
  if(mkdir(dirs[i],0777)&&errno!=EEXIST){
#ifdef CB_TF_DMA_RESERVE
   printf("CB_TF_PREP dir=%u errno=%d\n",i,errno);
#endif
   cb_spi_card_failed();return false;
  }
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 /* A read-only card can still supply a shelf even if no journal can be created. */
 (void)mkdir("/tf/Continue/books/positions",0777);
#endif
 return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool tf_stream_active;
static void tf_access_failed(cb_tf_disk_epoch_t before)
{
 /* A streaming callback may release cb_fs_lock. An unrelated operation's
    failure must never classify that callback's error. */
 if(tf_stream_active||!cb_tf_disk_low_memory_since(before))cb_spi_card_failed();
}
static void tf_io_error(int error,cb_tf_disk_epoch_t before)
{
 if(error==EIO||error==ENODEV||error==ENXIO||error==ETIMEDOUT)tf_access_failed(before);
}
bool cb_media_tf_reader_locked(const char *path,bool (*read)(FILE *,void *),void *context){
 char name[288];if(!tf_path(path,name))return false;
 cb_tf_disk_epoch_t before=cb_tf_disk_epoch();
 FILE *file=fopen(name,"rb");
 if(!file){tf_io_error(errno,before);return false;}
 bool ok=read(file,context);
 bool failed=ferror(file)!=0;
 failed=fclose(file)!=0||failed;
 if(failed)tf_access_failed(before);
 return ok&&!failed;
}
bool cb_media_tf_stream_active_locked(void){return tf_stream_active;}
bool cb_media_tf_stream_locked(const char *path,bool (*read)(FILE *,void *),void *context){
 if(tf_stream_active)return false;
 tf_stream_active=true;
 bool ok=cb_media_tf_reader_locked(path,read,context);
 tf_stream_active=false;
 return ok;
}
#endif
bool cb_media_init_locked(void){
 internal_free=-1;
 if(!internal_ready&&cb_storage_ready){
  partition=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"media");
  disk_base=0;
  if(!partition){
   partition=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"outbox");
   disk_base=TAIL_BASE;
  }
  if(partition&&partition->address+disk_base==0xc20000&&partition->size==disk_base+TAIL_BYTES&&!partition->readonly){
   config=(struct lfs_config){.read=disk_read,.prog=disk_prog,.erase=disk_erase,.sync=disk_sync,
    .read_size=16,.prog_size=16,.block_size=BLOCK,.block_count=TAIL_BYTES/BLOCK,
    .block_cycles=500,.cache_size=256,.lookahead_size=128};
   int result=lfs_mount(&fs,&config);
   if(result){
    bool blank=true;uint8_t buffer[1024];
    for(size_t offset=0;offset<TAIL_BYTES&&blank;offset+=sizeof(buffer)){
     if(esp_partition_read(partition,disk_base+offset,buffer,sizeof(buffer))!=ESP_OK){blank=false;break;}
     for(unsigned i=0;i<sizeof(buffer);i++)if(buffer[i]!=0xff){blank=false;break;}
    }
    if(blank&&lfs_format(&fs,&config)==0)result=lfs_mount(&fs,&config);
    if(result)internal_state=blank?"initialization_failed":"mount_failed_not_formatted";
   }
   if(!result){internal_ready=true;internal_state="ready";lfs_mkdir(&fs,"books");lfs_mkdir(&fs,"tmp");lfs_mkdir(&fs,"recordings");}
  }else internal_state="partition_mismatch";
 }
 bool tf_ready=cb_media_prepare_tf_locked();
 return internal_ready||tf_ready;
}
static int64_t available_bytes_locked(cb_media_t volume){
 if(!cb_media_ready(volume))return -1;
 if(volume==CB_MEDIA_INTERNAL){
  if(internal_free>=0)return internal_free;
  lfs_ssize_t used=lfs_fs_size(&fs);
  if(used>=0&&used<=TAIL_BYTES/BLOCK)internal_free=TAIL_BYTES-(int64_t)used*BLOCK;
  return internal_free;
 }
 uint64_t total=0,free_bytes=0;
 return esp_vfs_fat_info("/tf",&total,&free_bytes)==ESP_OK&&free_bytes<=INT64_MAX?(int64_t)free_bytes:-1;
}
uint64_t cb_media_free_locked(cb_media_t volume){
 int64_t available=available_bytes_locked(volume);
 return available>=0?(uint64_t)available:0;
}
void cb_media_diagnostics_locked(cb_diag_storage_t *out){
 *out=(cb_diag_storage_t){
  .tf_state=cb_spi_card_state(),.internal_state=internal_state,
  .tf_free=available_bytes_locked(CB_MEDIA_TF),.internal_free=available_bytes_locked(CB_MEDIA_INTERNAL)
 };
}
int64_t cb_media_size_locked(cb_media_t volume,const char *path){
 if(!path_ok(path)||!cb_media_ready(volume))return -1;
 if(volume==CB_MEDIA_INTERNAL){struct lfs_info info;return lfs_stat(&fs,path,&info)==0&&info.type==LFS_TYPE_REG?(int64_t)info.size:-1;}
 char name[288];struct stat info;return tf_path(path,name)&&stat(name,&info)==0&&S_ISREG(info.st_mode)?info.st_size:-1;
}
bool cb_media_read_locked(cb_media_t volume,const char *path,size_t offset,void *out,size_t bytes){
 if(!path_ok(path)||!cb_media_ready(volume))return false;
 if(volume==CB_MEDIA_INTERNAL){int64_t size=cb_media_size_locked(volume,path);if(size<0||offset>(uint64_t)size||bytes>(uint64_t)size-offset)return false;
  lfs_file_t file;int result=lfs_file_open(&fs,&file,path,LFS_O_RDONLY);if(result)return false;
  bool ok=lfs_file_seek(&fs,&file,offset,LFS_SEEK_SET)==(lfs_soff_t)offset&&lfs_file_read(&fs,&file,out,bytes)==(lfs_ssize_t)bytes;
  return lfs_file_close(&fs,&file)==0&&ok;
 }
 char name[288];if(!tf_path(path,name))return false;
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_tf_disk_epoch_t before=cb_tf_disk_epoch();
#endif
 FILE *file=fopen(name,"rb");if(!file){
#ifdef CB_BOARD_V3_NON_TOUCH
  tf_io_error(errno,before);
#endif
  return false;
 }
 /* FAT directory lookup can span thousands of long-name entries. fstat uses
    the already open FIL and does not walk the directory a second time. */
 struct stat info;
 if(fstat(fileno(file),&info)||info.st_size<0||offset>(uint64_t)info.st_size||bytes>(uint64_t)info.st_size-offset){
  fclose(file);return false;
 }
 bool ok=(!offset||fseek(file,(long)offset,SEEK_SET)==0)&&fread(out,1,bytes,file)==bytes;
 ok=fclose(file)==0&&ok;
 if(!ok){
#ifdef CB_BOARD_V3_NON_TOUCH
  tf_access_failed(before);
#else
  cb_spi_card_failed();
#endif
 }
 return ok;
}
bool cb_media_write_locked(cb_media_t volume,const char *path,size_t offset,const void *data,size_t bytes,bool truncate){
 if(!path_ok(path)||!cb_media_ready(volume)||offset>UINT32_MAX||bytes>UINT32_MAX-offset)return false;
 if(volume==CB_MEDIA_INTERNAL){lfs_file_t file;int result=lfs_file_open(&fs,&file,path,LFS_O_WRONLY|LFS_O_CREAT|(truncate?LFS_O_TRUNC:0));if(result)return false;
  bool ok=lfs_file_seek(&fs,&file,offset,LFS_SEEK_SET)==(lfs_soff_t)offset&&lfs_file_write(&fs,&file,data,bytes)==(lfs_ssize_t)bytes&&lfs_file_sync(&fs,&file)==0;
  return lfs_file_close(&fs,&file)==0&&ok;
 }
 char name[288];if(!tf_path(path,name))return false;
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_tf_disk_epoch_t before=cb_tf_disk_epoch();
#endif
 FILE *file=fopen(name,truncate?"wb":"r+b");
 if(!file&&!truncate&&errno==ENOENT&&offset==0)file=fopen(name,"wb");
 if(!file){
#ifdef CB_BOARD_V3_NON_TOUCH
  tf_io_error(errno,before);
#endif
  return false;
 }
 bool ok=fseek(file,(long)offset,SEEK_SET)==0&&fwrite(data,1,bytes,file)==bytes&&fflush(file)==0&&fsync(fileno(file))==0;
 ok=fclose(file)==0&&ok;
 if(!ok&&errno!=ENOSPC){
#ifdef CB_BOARD_V3_NON_TOUCH
  tf_access_failed(before);
#else
  cb_spi_card_failed();
#endif
 }
 return ok;
}
bool cb_media_rename_locked(cb_media_t volume,const char *from,const char *to){
 if(!path_ok(from)||!path_ok(to)||!cb_media_ready(volume))return false;
 if(volume==CB_MEDIA_INTERNAL)return lfs_rename(&fs,from,to)==0;
 char a[288],b[288];return tf_path(from,a)&&tf_path(to,b)&&rename(a,b)==0;
}
bool cb_media_tf_shrink_locked(const char *path,size_t bytes){
 char name[288];
 int64_t current=cb_media_size_locked(CB_MEDIA_TF,path);
 return current>=0&&bytes<=(uint64_t)current&&tf_path(path,name)&&truncate(name,(off_t)bytes)==0;
}
#ifdef CB_BOARD_V3_NON_TOUCH
int cb_media_tf_entry_locked(const char *path){
 char name[288];struct stat info;
 if(!tf_path(path,name))return -1;
 if(stat(name,&info)!=0)return errno==ENOENT?0:-1;
 return S_ISREG(info.st_mode)?1:2;
}
int cb_media_tf_publish_new_locked(const char *from,const char *to){
 char a[288],b[288];if(!tf_path(from,a)||!tf_path(to,b))return -1;
 int entry=cb_media_tf_entry_locked(to);
 if(entry!=0)return entry>0?0:-1;
 /* IDF FatFs rename is also no-clobber, even on a case-insensitive match. */
 if(rename(a,b)==0)return 1;
 return errno==EEXIST?0:-1;
}
#endif
bool cb_media_remove_locked(cb_media_t volume,const char *path){
 if(!path_ok(path)||!cb_media_ready(volume))return false;
 if(volume==CB_MEDIA_INTERNAL){int result=lfs_remove(&fs,path);return result==0||result==LFS_ERR_NOENT;}
 char name[288];return tf_path(path,name)&&(unlink(name)==0||errno==ENOENT);
}
bool cb_media_atomic_locked(cb_media_t volume,const char *path,const void *data,size_t bytes){
 char temporary[200];if(!path_ok(path)||strlen(path)>184)return false;snprintf(temporary,sizeof(temporary),"%s.tmp",path);
 return cb_media_write_locked(volume,temporary,0,data,bytes,true)&&cb_media_rename_locked(volume,temporary,path);
}
bool cb_media_list_locked(cb_media_t volume,const char *path,cb_media_visit_t visit,void *context){
 if(!path_ok(path)||!cb_media_ready(volume))return false;
 if(volume==CB_MEDIA_INTERNAL){lfs_dir_t directory;if(lfs_dir_open(&fs,&directory,path))return false;struct lfs_info info;int result;
  while((result=lfs_dir_read(&fs,&directory,&info))>0)if(info.type==LFS_TYPE_REG&&!visit(info.name,context))break;
  bool ok=result>=0;lfs_dir_close(&fs,&directory);return ok;
 }
 char name[288];if(!tf_path(path,name))return false;
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_tf_disk_epoch_t before=cb_tf_disk_epoch();
#endif
 DIR *directory=opendir(name);
 if(!directory){
#ifdef CB_BOARD_V3_NON_TOUCH
  tf_io_error(errno,before);
#endif
  return false;
 }
 int error=0;
 for(;;){
  errno=0;struct dirent *entry=readdir(directory);
  if(!entry){error=errno;break;}
  if(strcmp(entry->d_name,".")&&strcmp(entry->d_name,"..")&&!visit(entry->d_name,context))break;
 }
 if(closedir(directory)&&!error)error=errno;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(error)tf_io_error(error,before);
#endif
 return !error;
}
void cb_media_status_locked(cJSON *parent){
 cJSON *out=cJSON_AddObjectToObject(parent,"storage");
 cJSON_AddStringToObject(out,"internalState",internal_state);cJSON_AddNumberToObject(out,"internalFreeBytes",(double)cb_media_free_locked(CB_MEDIA_INTERNAL));
 cJSON_AddStringToObject(out,"tfState",cb_spi_card_state());cJSON_AddNumberToObject(out,"tfFreeBytes",(double)cb_media_free_locked(CB_MEDIA_TF));
 cJSON_AddNumberToObject(out,"tfAllocationUnit",cb_spi_card_allocation_unit());cJSON_AddStringToObject(out,"tfFormat","FAT32");
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
 cJSON_AddBoolToObject(out,"coldInsertionOnly",false);cJSON_AddBoolToObject(out,"tfAutoProbe",true);
#ifdef CB_TF_DMA_RESERVE
 const cb_tf_mount_result_t mount=cb_spi_card_mount_result();
 cJSON *details=cJSON_AddObjectToObject(out,"tfMount");
 if(details){
  cJSON_AddStringToObject(details,"stage",mount.stage);
  cJSON_AddNumberToObject(details,"espError",mount.esp_error);
  if(mount.fat_result>=0)cJSON_AddNumberToObject(details,"fatResult",mount.fat_result);
  cJSON_AddNumberToObject(details,"attempts",mount.attempts);
 }
#endif
#ifdef CB_BOARD_V3_SD_NAND
 cJSON_AddBoolToObject(out,"tfRemovable",false);
#endif
#else
 cJSON_AddBoolToObject(out,"coldInsertionOnly",true);
#endif
}
