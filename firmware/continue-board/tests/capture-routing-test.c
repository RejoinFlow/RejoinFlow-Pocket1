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
static unsigned erases;
static const esp_partition_t fake_partition={.address=0x210000,.size=0xdf0000};
atomic_bool cb_storage_ready=true;
bool cb_spi_card_ready(void){return false;}
void cb_spi_card_failed(void){}
const char *cb_spi_card_state(void){return "absent";}
unsigned cb_spi_card_allocation_unit(void){return 32768;}
const esp_partition_t *esp_partition_find_first(int type,int subtype,const char *name){(void)type;(void)subtype;return !strcmp(name,"outbox")?&fake_partition:NULL;}
int esp_partition_read(const esp_partition_t *p,size_t offset,void *out,size_t n){assert(p==&fake_partition&&offset>=TAIL_BASE&&offset+n<=0xdf0000);memcpy(out,flash+offset,n);return 0;}
int esp_partition_write(const esp_partition_t *p,size_t offset,const void *in,size_t n){assert(p==&fake_partition&&offset>=TAIL_BASE&&offset+n<=0xdf0000);if(fail_after>=0&&writes++>=fail_after)return -1;for(size_t i=0;i<n;i++){assert((flash[offset+i]&((const uint8_t *)in)[i])==((const uint8_t *)in)[i]);flash[offset+i]&=((const uint8_t *)in)[i];}return 0;}
int esp_partition_erase_range(const esp_partition_t *p,size_t offset,size_t n){assert(p==&fake_partition&&offset>=TAIL_BASE&&offset+n<=0xdf0000&&offset%4096==0&&n%4096==0);erases++;if(fail_after>=0&&writes++>=fail_after)return -1;memset(flash+offset,255,n);return 0;}

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include "esp_heap_caps.h"
static bool route_memory_fail;
static void *route_calloc(size_t n,size_t bytes,unsigned caps){
 assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 return route_memory_fail?NULL:heap_caps_calloc(n,bytes,caps);
}
#define heap_caps_calloc route_calloc
#include "../main/capture_routing.c"
#undef heap_caps_calloc
SemaphoreHandle_t cb_lock,cb_fs_lock,cb_hw_lock;
atomic_bool cb_record_active,cb_display_busy;
char cb_hardware_id[33]="device_a";
int cb_selected,cb_display_requested;
static uint64_t now=1000;
uint64_t cb_now(void){return now;}
void cb_pm_work_begin(void){}
void cb_pm_work_end(void){}
int mbedtls_sha256(const unsigned char *data,size_t bytes,unsigned char *out,int sha224){
 (void)sha224;BCRYPT_ALG_HANDLE alg;BCRYPT_HASH_HANDLE hash;DWORD len=0,size=0;
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,NULL,0))return -1;
 BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,(PUCHAR)&size,sizeof(size),&len,0);unsigned char *object=malloc(size);
 bool ok=object&&BCryptCreateHash(alg,&hash,object,size,NULL,0,0)==0;
 if(ok){ok=BCryptHashData(hash,(PUCHAR)data,(ULONG)bytes,0)==0&&BCryptFinishHash(hash,out,32,0)==0;BCryptDestroyHash(hash);}
 free(object);BCryptCloseAlgorithmProvider(alg,0);return ok?0:-1;
}
bool cb_network_owner(char out[65]){memset(out,'a',64);out[64]=0;return true;}
void cb_ui_ascii_text(uint8_t *f,const char *s,unsigned x,unsigned y){(void)f;(void)s;(void)x;(void)y;}
int mbedtls_base64_decode(unsigned char *out,size_t cap,size_t *len,const unsigned char *in,size_t n){DWORD bytes=(DWORD)cap;bool ok=CryptStringToBinaryA((const char *)in,(DWORD)n,CRYPT_STRING_BASE64,out,&bytes,NULL,NULL);*len=bytes;return ok?0:-1;}
static uint8_t screen[CB_FRAME_BYTES];
static cb_record_t record={.id="first_segment",.context={.kind="inspiration"}};
static void render(void){unsigned rev=cb_capture_routing_frame(screen);assert(rev);cb_capture_routing_shown_locked(rev);}
/* Inject an already-open legacy picker to keep persistence, receipt and crash
   recovery coverage independent of the removed automatic post-save entry. */
static void legacy_picker(unsigned org){cb_capture_routing_begin_locked(&record,org);picker.active=true;picker.choosing=true;picker.until=cb_now()+8000;}
static void choose(void){assert(cb_capture_routing_key("right",false));render();assert(cb_capture_routing_key("action",false));}
static void restart(void){assert(lfs_unmount(&fs)==0);internal_ready=false;assert(cb_media_init_locked());pending=0;cb_capture_routing_init_locked();}
int main(void){
 cb_lock=(void *)1;cb_fs_lock=(void *)2;memset(record.owner,'a',64);record.owner[64]=0;
 flash=malloc(0xdf0000);memset(flash,0x35,TAIL_BASE);memset(flash+TAIL_BASE,255,TAIL_BYTES);assert(cb_media_init_locked());
 cJSON *settings=cJSON_Parse("{\"captureRoutingVersion\":1,\"captureDestinations\":[{\"id\":\"custom2\",\"label\":\"Page\"}]}");cb_capture_routing_settings(settings);cJSON_Delete(settings);

 assert(destinations.entries[1].available&&!destinations.entries[1].bitmap);memset(&destinations,0,sizeof(destinations));restart();assert(destinations.entries[1].available&&!strcmp(destinations.entries[1].label,"Page"));
 cb_capture_routing_begin_locked(&record,0);unsigned revision=picker.revision;cb_display_requested=-1;
 cb_capture_routing_saved(record.id);cb_capture_routing_saved(NULL);cb_capture_routing_saved("older_recording");
 assert(!picker.active&&!picker.choosing&&!cb_capture_routing_frame(screen)&&picker.revision==revision&&cb_display_requested==-1&&!pending);
 const char *keys[]={"action","left","right","back","power"};
 for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++){assert(!cb_capture_routing_key(keys[i],false));assert(!cb_capture_routing_key(keys[i],true));}
 now+=8001;cb_capture_routing_tick();assert(!picker.active&&cb_display_requested==-1&&picker.revision==revision&&!pending);
 puts("PASS post-capture: save never arms classifier, redraw or expiry; Action and navigation pass through immediately");
 // Arbitrary Chinese labels arrive as exact-size checked settings bitmaps, not a guessed page number.
 unsigned char bitmap[1856];memset(bitmap,0xa5,sizeof(bitmap));DWORD encoded_size=0;assert(CryptBinaryToStringA(bitmap,sizeof(bitmap),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,NULL,&encoded_size));char *encoded=malloc(encoded_size);assert(CryptBinaryToStringA(bitmap,sizeof(bitmap),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded,&encoded_size));
 settings=cJSON_Parse("{\"captureRoutingVersion\":1,\"captureDestinations\":[{\"id\":\"custom2\",\"label\":\"Page\"}]}");cJSON_AddStringToObject(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(settings,"captureDestinations"),0),"labelBitmap",encoded);free(encoded);cb_capture_routing_settings(settings);cJSON_Delete(settings);assert(destinations.entries[1].bitmap);
 legacy_picker(0);for(unsigned i=0;i<4;i++)assert(cb_capture_routing_key("right",false));assert(picker.choice==5);render();for(unsigned y=0;y<32;y++)assert(!memcmp(screen+(694+y)*66+4,bitmap+y*58,58));cb_capture_routing_key("back",false);
 memset(&destinations,0,sizeof(destinations));restart();assert(destinations.entries[1].bitmap&&!memcmp(destinations.entries[1].pixels,bitmap,1856));
 puts("PASS routing: custom Chinese label pixels exact; checked local cache survives reboot and remains owner-bound");
 legacy_picker(0);assert(cb_capture_routing_key("right",false));assert(cb_capture_routing_key("action",false)&&picker.active);assert(!pending);render();assert(cb_capture_routing_key("action",false));assert(!picker.active&&pending==1);
 restart();assert(pending==1);cb_display_requested=-1;cb_capture_routing_saved(record.id);assert(pending==1&&cb_display_requested==-1&&!cb_capture_routing_key("action",false));assert(!retry_routes);route_memory_fail=true;
 assert(!cb_capture_routing_next(record.owner)&&pending==1&&!retry_routes);
 assert(!strcmp(journal_error,"route_memory_unavailable"));
 cb_capture_routing_result("route_missing_ram",409);assert(!retry_routes&&pending==1);
 route_memory_fail=false;
 cJSON *next=cb_capture_routing_next(record.owner);assert(retry_routes&&pending==1&&!journal_error[0]);
 puts("PASS routing allocation failure: persisted request retained, PSRAM retry recovers without internal fallback");assert(next&&same(next,next,"operationId"));
 assert(!strcmp(value(next,"recordingId"),record.id)&&!strcmp(value(next,"sessionId"),record.id));
 char other[65];memset(other,'b',64);other[64]=0;assert(!cb_capture_routing_next(other));
 cJSON *receipt=cJSON_Duplicate(next,true);cJSON_AddStringToObject(receipt,"status","pending");assert(!cb_capture_routing_ack(receipt)&&pending==1);
 cJSON_ReplaceItemInObjectCaseSensitive(receipt,"status",cJSON_CreateString("applied"));cJSON_AddStringToObject(receipt,"threadId","thread_a");cJSON_AddNumberToObject(receipt,"organizationVersion",1);
 cJSON_ReplaceItemInObjectCaseSensitive(receipt,"deviceId",cJSON_CreateString("other_device"));assert(!cb_capture_routing_ack(receipt)&&pending==1);
 cJSON_ReplaceItemInObjectCaseSensitive(receipt,"deviceId",cJSON_CreateString(cb_hardware_id));assert(cb_capture_routing_ack(receipt)&&pending==0);assert(!cb_capture_routing_ack(receipt));cJSON_Delete(receipt);cJSON_Delete(next);
 puts("PASS routing: real LittleFS reboot, display-confirmed choice, exact device/session/target receipt, wrong owner and pending retained");
 strcpy(record.id,"old_detail");strcpy(record.context.thread_id,"frozen_thread");
 cb_capture_routing_begin_locked(&record,7);cb_capture_routing_saved(record.id);
 assert(!picker.active&&!cb_capture_routing_frame(screen)&&!cb_capture_routing_key("action",false));
 puts("PASS append keeps its note and never steals Action with a post-save classifier");
 // Existing explicit/legacy organization requests remain safely journaled.
 assert(!persist(&record,0,1)&&!pending);assert(persist(&record,7,1)&&pending==1);next=cb_capture_routing_next(record.owner);assert(!strcmp(value(next,"expectedThreadId"),"frozen_thread"));assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(next,"expectedOrganizationVersion"))==7);cJSON_Delete(next);
 puts("PASS routing: legacy detail cannot overwrite organization; confirmed detail freezes thread and independent organization version");
 cJSON *strict=cb_capture_routing_next(record.owner);assert(strict);cJSON_AddStringToObject(strict,"status","applied");cJSON_AddStringToObject(strict,"threadId","frozen_thread");cJSON_AddNumberToObject(strict,"organizationVersion",7.5);assert(!cb_capture_routing_ack(strict));cJSON_ReplaceItemInObjectCaseSensitive(strict,"organizationVersion",cJSON_CreateNumber(9));assert(!cb_capture_routing_ack(strict));cJSON_Delete(strict);
 record.context.thread_id[0]=0;strcpy(record.id,"skip");legacy_picker(0);now+=8001;cb_capture_routing_tick();assert(!picker.active&&pending==1);
 cb_record_t next_record=record;strcpy(next_record.id,"new_capture");cb_capture_routing_begin_locked(&next_record,0);cb_capture_routing_saved(record.id);assert(!picker.active&&!strcmp(picker.record.id,"new_capture"));
 uint8_t *snapshot=malloc(0xdf0000);memcpy(snapshot,flash,0xdf0000);
 for(int cut=0;cut<8;cut++){
  assert(lfs_unmount(&fs)==0);memcpy(flash,snapshot,0xdf0000);internal_ready=false;fail_after=-1;assert(cb_media_init_locked());
  strcpy(record.id,"interrupted");legacy_picker(0);writes=0;fail_after=cut;choose();fail_after=-1;restart();
  next=cb_capture_routing_next(record.owner);assert(next);cJSON_Delete(next);assert(pending>=1&&pending<=2);
 }

 // Conflict and pending work are retained without starving later new recordings.
 memset(retry_routes,0,MAX_ROUTES*sizeof(*retry_routes));route_cursor[0]=0;
 strcpy(record.id,"zzz_new");legacy_picker(0);choose();assert(pending>=2);
 next=cb_capture_routing_next(record.owner);assert(next);char conflict[CB_ID];strcpy(conflict,value(next,"operationId"));cb_capture_routing_result(conflict,409);cJSON_Delete(next);
 next=cb_capture_routing_next(record.owner);assert(next&&strcmp(value(next,"operationId"),conflict));char later[CB_ID];strcpy(later,value(next,"operationId"));cb_capture_routing_result(later,202);cJSON_Delete(next);
 assert(retry_routes[0].after||retry_routes[1].after);now+=15001;next=cb_capture_routing_next(record.owner);assert(next&&strcmp(value(next,"operationId"),conflict));cJSON_Delete(next);
 puts("PASS routing: conflict item is retained with backoff; later recordings keep progressing");
 free(snapshot);puts("PASS routing: skipped picker changes nothing; interrupted journal writes never lose prior operation or expose unchecked JSON");
 return 0;
}
