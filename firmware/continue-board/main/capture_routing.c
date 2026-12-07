#include "capture_routing.h"
#include "media.h"
#include "record_ui.h"
#include <routing.generated.h>
#include "power_idle.h"
#include "esp_heap_caps.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stddef.h>
#define MAX_ROUTE_BYTES 2048
#define MAX_ROUTES 128
static struct {cb_record_t record;uint32_t organization;uint64_t until;unsigned choice,revision,shown;bool active,saving,failed,choosing;} picker;
static unsigned generation;
typedef struct {char owner[65];struct {uint8_t available,bitmap;char label[30];uint8_t pixels[1856];} entries[4];uint8_t hash[32];} destinations_t;
/* Ordinary cached labels/pixels, never used by an ISR. */
static destinations_t *destinations_storage;
#define destinations (*destinations_storage)
static bool destinations_ready(void){if(!destinations_storage)destinations_storage=heap_caps_calloc(1,sizeof(*destinations_storage),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);return destinations_storage!=NULL;}
static atomic_bool supported;
static bool custom_available(unsigned i){return destinations_storage&&destinations.entries[i].available&&!strcmp(destinations.owner,picker.record.owner);}
static bool destinations_valid(const destinations_t *d){uint8_t hash[32];return d->owner[64]==0&&cb_hash_valid(d->owner)&&mbedtls_sha256((const uint8_t *)d,offsetof(destinations_t,hash),hash,0)==0&&!memcmp(hash,d->hash,32);}

static atomic_uint pending;
static const char *journal_error="";
static const char *value(const cJSON *j,const char *key){const char *s=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,key));return s?s:"";}
static void digest(const void *data,size_t bytes,char out[65]){uint8_t h[32];memset(out,0,65);if(mbedtls_sha256(data,bytes,h,0)){out[0]=0;return;}for(unsigned i=0;i<32;i++)snprintf(out+i*2,3,"%02x",h[i]);}
static bool same(const cJSON *a,const cJSON *b,const char *key){return !strcmp(value(a,key),value(b,key));}
static bool target_equal(const cJSON *a,const cJSON *b){return same(a,b,"kind")&&same(a,b,"devicePageId");}
static bool request_valid(const cJSON *j){
 if(!cb_id_valid(value(j,"operationId"))||!cb_id_valid(value(j,"recordingId"))||!cb_id_valid(value(j,"sessionId"))||!cb_id_valid(value(j,"deviceId")))return false;
 const cJSON *t=cJSON_GetObjectItemCaseSensitive(j,"target");const char *kind=value(t,"kind"),*page=value(t,"devicePageId");
 if(!strcmp(kind,"device_page")){if(strlen(page)!=7||strncmp(page,"custom",6)||page[6]<'1'||page[6]>'4')return false;}
 else if(strcmp(kind,"inspiration")&&strcmp(kind,"thinking")&&strcmp(kind,"todo"))return false;
 const char *thread=value(j,"expectedThreadId");const cJSON *org=cJSON_GetObjectItemCaseSensitive(j,"expectedOrganizationVersion");
 return !thread[0]||(cb_id_valid(thread)&&cJSON_IsNumber(org)&&org->valuedouble>0&&org->valuedouble<=UINT32_MAX&&org->valuedouble==(uint32_t)org->valuedouble);
}
static cJSON *read_checked(const char *path){
 int64_t n=cb_media_size_locked(CB_MEDIA_INTERNAL,path);if(n<66||n>MAX_ROUTE_BYTES)return NULL;
 char *bytes=malloc((size_t)n+1),hash[65];if(!bytes)return NULL;if(!cb_media_read_locked(CB_MEDIA_INTERNAL,path,0,bytes,(size_t)n)){free(bytes);return NULL;}
 bytes[n]=0;digest(bytes+64,(size_t)n-64,hash);if(memcmp(bytes,hash,64)){free(bytes);return NULL;}
 cJSON *j=cJSON_ParseWithOpts(bytes+64,NULL,true);free(bytes);const cJSON *request=cJSON_GetObjectItemCaseSensitive(j,"request");
 if(!j||!request_valid(request)||(value(j,"owner")[0]&&!cb_hash_valid(value(j,"owner")))){cJSON_Delete(j);return NULL;}return j;
}
static bool count_route(const char *name,void *ctx){(void)ctx;size_t n=strlen(name);if(n>6&&!strcmp(name+n-6,".route"))pending++;return true;}
static void count_locked(void){pending=0;cb_media_list_locked(CB_MEDIA_INTERNAL,"recordings",count_route,NULL);}
void cb_capture_routing_init_locked(void){count_locked();if(!destinations_ready())return;destinations_t *saved=malloc(sizeof(*saved));if(saved&&cb_media_size_locked(CB_MEDIA_INTERNAL,"books/routes.cfg")==sizeof(*saved)&&cb_media_read_locked(CB_MEDIA_INTERNAL,"books/routes.cfg",0,saved,sizeof(*saved))&&destinations_valid(saved))destinations=*saved;free(saved);}
void cb_capture_routing_begin_locked(const cb_record_t *r,uint32_t org){
 picker.record=*r;picker.organization=org;picker.active=picker.saving=picker.failed=picker.choosing=false;picker.choice=0;picker.revision=++generation;picker.shown=0;
}
void cb_capture_routing_cancel_locked(void){picker.active=false;picker.revision=++generation;}
void cb_capture_routing_saved(const char *id){
 /* Saving keeps Action available to the visible note/recording card. Existing
    organization requests remain in their independent delivery journal. */
 (void)id;
}
static cJSON *request(const cb_record_t *r,uint32_t org,unsigned choice){
 cJSON *j=cJSON_CreateObject();char op[CB_ID];snprintf(op,sizeof(op),"route_%.64s",r->id);
 cJSON_AddStringToObject(j,"operationId",op);cJSON_AddStringToObject(j,"recordingId",r->id);cJSON_AddStringToObject(j,"sessionId",r->id);cJSON_AddStringToObject(j,"deviceId",cb_hardware_id);
 cJSON *target=cJSON_AddObjectToObject(j,"target");cJSON_AddStringToObject(target,"kind",choice==1?"inspiration":choice==2?"thinking":choice==3?"todo":"device_page");
 if(choice>=4&&choice<=7){char id[8]="custom1";id[6]=(char)('1'+choice-4);cJSON_AddStringToObject(target,"devicePageId",id);}
 if(r->context.thread_id[0]){cJSON_AddStringToObject(j,"expectedThreadId",r->context.thread_id);cJSON_AddNumberToObject(j,"expectedOrganizationVersion",org);}return j;
}
static bool persist(const cb_record_t *r,uint32_t org,unsigned choice){
 cJSON *body=request(r,org,choice);if(!request_valid(body)){cJSON_Delete(body);return false;}
 cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"owner",r->owner);cJSON_AddItemToObject(j,"request",body);
 char *json=cJSON_PrintUnformatted(j);size_t n=json?strlen(json):0;char *bytes=n&&n+64<=MAX_ROUTE_BYTES?malloc(n+65):NULL,path[112];bool ok=bytes!=NULL;
 if(ok){digest(json,n,bytes);ok=cb_hash_valid(bytes);memcpy(bytes+64,json,n);snprintf(path,sizeof(path),"recordings/%s.route",value(body,"operationId"));}
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);count_locked();
 if(ok)ok=cb_media_ready(CB_MEDIA_INTERNAL)&&pending<MAX_ROUTES&&cb_media_free_locked(CB_MEDIA_INTERNAL)>n+12288;
 if(ok){cJSON *existing=read_checked(path);if(existing){ok=cJSON_Compare(cJSON_GetObjectItemCaseSensitive(existing,"request"),body,true);cJSON_Delete(existing);}else ok=cb_media_atomic_locked(CB_MEDIA_INTERNAL,path,bytes,n+64);}
 if(ok){cJSON *verified=read_checked(path);ok=verified&&cJSON_Compare(cJSON_GetObjectItemCaseSensitive(verified,"request"),body,true);cJSON_Delete(verified);}
 count_locked();journal_error=ok?"":"route_not_persisted";xSemaphoreGive(cb_fs_lock);free(bytes);free(json);cJSON_Delete(j);return ok;
}
bool cb_capture_routing_key(const char *key,bool held){
 xSemaphoreTake(cb_lock,portMAX_DELAY);if(!picker.active){xSemaphoreGive(cb_lock);return false;}
 if(picker.saving){xSemaphoreGive(cb_lock);return true;}
 if(held||cb_now()>=picker.until||(!picker.choosing&&strcmp(key,"action"))){cb_capture_routing_cancel_locked();cb_display_requested=cb_selected;xSemaphoreGive(cb_lock);return false;}
 if(!picker.choosing){picker.choosing=true;picker.until=cb_now()+8000;picker.revision=++generation;picker.shown=0;cb_display_requested=cb_selected;xSemaphoreGive(cb_lock);return true;}
 if(!strcmp(key,"back")||!strcmp(key,"power")){cb_capture_routing_cancel_locked();cb_display_requested=cb_selected;xSemaphoreGive(cb_lock);return true;}
 int direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
 bool locked=picker.record.context.thread_id[0]&&!picker.organization;
 if(direction&&!locked){do {picker.choice=(picker.choice+8+direction)%8;}while(picker.choice>=4&&!custom_available(picker.choice-4));picker.revision=++generation;picker.shown=0;picker.until=cb_now()+8000;picker.failed=false;cb_display_requested=cb_selected;}
 bool submit=!strcmp(key,"action")&&picker.shown==picker.revision&&!cb_display_busy;
 if(!submit){xSemaphoreGive(cb_lock);return true;}
 if(!picker.choice||locked){cb_capture_routing_cancel_locked();cb_display_requested=cb_selected;xSemaphoreGive(cb_lock);return true;}
 cb_record_t frozen=picker.record;unsigned choice=picker.choice,rev=picker.revision;uint32_t org=picker.organization;picker.saving=true;
 xSemaphoreGive(cb_lock);cb_pm_work_begin();bool ok=persist(&frozen,org,choice);cb_pm_work_end();xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(picker.revision==rev){picker.saving=false;picker.failed=!ok;picker.active=!ok;picker.until=cb_now()+8000;picker.revision=++generation;picker.shown=0;cb_display_requested=cb_selected;}
 xSemaphoreGive(cb_lock);return true;
}
void cb_capture_routing_tick(void){xSemaphoreTake(cb_lock,portMAX_DELAY);if(picker.active&&!picker.saving&&cb_now()>=picker.until){cb_capture_routing_cancel_locked();cb_display_requested=cb_selected;}xSemaphoreGive(cb_lock);}
static bool paint(uint8_t *out,const unsigned char *packed,size_t bytes){
 const size_t length=112*66;
 size_t written=0;
 for(size_t at=0;at<bytes;){
  const unsigned tag=packed[at++],count=(tag&127u)+1;
  const bool repeat=(tag&128u)!=0;
  const size_t encoded=repeat?1:count;
  if(count>length-written||encoded>bytes-at)return false;
  if(repeat)memset(out+written,packed[at],count);
  else memcpy(out+written,packed+at,count);
  written+=count;
  at+=encoded;
 }
 return written==length;
}
uint32_t cb_capture_routing_frame(uint8_t *frame){
 xSemaphoreTake(cb_lock,portMAX_DELAY);unsigned choice=!picker.choosing?10:picker.failed?9:picker.record.context.thread_id[0]&&!picker.organization?8:picker.choice;unsigned rev=picker.active&&picker.choosing&&!cb_record_active?picker.revision:0;
 if(rev){(void)paint(frame+680*66,cb_routing_templates[choice],cb_routing_sizes[choice]);
  if(choice>=4&&choice<=7&&custom_available(choice-4)){
   memset(frame+690*66,255,48*66);const unsigned index=choice-4;
   if(destinations.entries[index].bitmap){for(unsigned y=0;y<32;y++)memcpy(frame+(694+y)*66+4,destinations.entries[index].pixels+y*58,58);}
   else cb_ui_ascii_text(frame,destinations.entries[index].label,32,696);
  }
 }
 xSemaphoreGive(cb_lock);return rev;
}
void cb_capture_routing_shown_locked(uint32_t revision){if(picker.active&&revision==picker.revision)picker.shown=revision;}
void cb_capture_routing_settings(const cJSON *j){
 bool enabled=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,"captureRoutingVersion"))==1;supported=enabled;
 destinations_t *next=calloc(1,sizeof(*next));if(!next)return;
 (void)cb_network_owner(next->owner);
 const cJSON *item;if(enabled)cJSON_ArrayForEach(item,cJSON_GetObjectItemCaseSensitive(j,"captureDestinations")){
  const char *id=value(item,"id"),*label=value(item,"label"),*bitmap=value(item,"labelBitmap");
  if(strlen(id)!=7||strncmp(id,"custom",6)||id[6]<'1'||id[6]>'4')continue;
  unsigned i=(unsigned)(id[6]-'1');size_t size=0;
  if(strlen(bitmap)==2476&&mbedtls_base64_decode(next->entries[i].pixels,1856,&size,(const unsigned char *)bitmap,strlen(bitmap))==0&&size==1856){next->entries[i].bitmap=1;next->entries[i].available=1;}
  else if(strlen(label)>0&&strlen(label)<=29){bool ascii=true;for(const unsigned char *p=(const unsigned char *)label;*p;p++)if(*p<32||*p>126)ascii=false;
   if(ascii){strcpy(next->entries[i].label,label);next->entries[i].available=1;}}
 }
 if(!cb_hash_valid(next->owner)||mbedtls_sha256((const uint8_t *)next,offsetof(destinations_t,hash),next->hash,0)){free(next);return;}
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(!destinations_ready()){xSemaphoreGive(cb_lock);xSemaphoreGive(cb_fs_lock);free(next);return;}
 bool changed=memcmp(&destinations,next,sizeof(*next))!=0;if(changed){destinations=*next;if(picker.active&&picker.choice>=4){if(!custom_available(picker.choice-4))picker.choice=0;picker.revision=++generation;picker.shown=0;cb_display_requested=cb_selected;}}xSemaphoreGive(cb_lock);
 if(changed&&!cb_media_atomic_locked(CB_MEDIA_INTERNAL,"books/routes.cfg",next,sizeof(*next)))journal_error="destinations_cache_failed";
 xSemaphoreGive(cb_fs_lock);free(next);
}

static char route_cursor[CB_ID];
typedef struct {char operation[CB_ID];uint64_t after;} route_retry_t;
static route_retry_t *retry_routes;
/* This non-ISR journal index does not need scarce internal/DMA RAM.
 * Allocate only when a persisted route needs delivery; never drop the journal
 * or send without backoff bookkeeping if external RAM is unavailable. */
static bool retry_memory(void){
 if(!retry_routes)retry_routes=heap_caps_calloc(MAX_ROUTES,sizeof(*retry_routes),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!retry_routes){journal_error="route_memory_unavailable";return false;}
 if(!strcmp(journal_error,"route_memory_unavailable"))journal_error="";
 return true;
}
typedef struct {const char *owner;bool wrap;cJSON *found;char operation[CB_ID];} lookup_t;
static bool find_next(const char *name,void *data){
 lookup_t *lookup=data;size_t n=strlen(name);if(n<7||strcmp(name+n-6,".route"))return true;
 char path[192];snprintf(path,sizeof(path),"recordings/%.180s",name);cJSON *j=read_checked(path);const cJSON *r=cJSON_GetObjectItemCaseSensitive(j,"request");const char *op=value(r,"operationId");
 bool eligible=j&&(!value(j,"owner")[0]||!strcmp(value(j,"owner"),lookup->owner))&&(lookup->wrap||strcmp(op,route_cursor)>0);
 for(unsigned i=0;eligible&&i<MAX_ROUTES;i++)if(!strcmp(retry_routes[i].operation,op)&&cb_now()<retry_routes[i].after)eligible=false;
 if(eligible&&(!lookup->found||strcmp(op,lookup->operation)<0)){cJSON_Delete(lookup->found);lookup->found=cJSON_Duplicate(r,true);snprintf(lookup->operation,sizeof(lookup->operation),"%s",op);}
 cJSON_Delete(j);return true;
}
cJSON *cb_capture_routing_next(const char *owner){
 if(!pending||!supported||cb_record_active||!owner||!cb_hash_valid(owner))return NULL;
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);if(!retry_memory()){xSemaphoreGive(cb_fs_lock);return NULL;}lookup_t lookup={.owner=owner};cb_media_list_locked(CB_MEDIA_INTERNAL,"recordings",find_next,&lookup);
 if(!lookup.found){lookup.wrap=true;cb_media_list_locked(CB_MEDIA_INTERNAL,"recordings",find_next,&lookup);}
 if(lookup.found)strcpy(route_cursor,lookup.operation);
 xSemaphoreGive(cb_fs_lock);return lookup.found;
}
void cb_capture_routing_result(const char *operation,int status){
 if(!operation||!cb_id_valid(operation))return;
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);if(!retry_memory()){xSemaphoreGive(cb_fs_lock);return;}unsigned slot=0;uint64_t oldest=UINT64_MAX;
 for(unsigned i=0;i<MAX_ROUTES;i++){if(!strcmp(retry_routes[i].operation,operation)){slot=i;break;}if(retry_routes[i].after<oldest){oldest=retry_routes[i].after;slot=i;}}
 snprintf(retry_routes[slot].operation,sizeof(retry_routes[slot].operation),"%s",operation);retry_routes[slot].after=cb_now()+(status==409?3600000:status==202?15000:30000);
 if(status==409)journal_error="classification_conflict_retained";
 xSemaphoreGive(cb_fs_lock);
}
bool cb_capture_routing_ack(const cJSON *reply){
 if(strcmp(value(reply,"status"),"applied")||!cb_id_valid(value(reply,"operationId")))return false;
 char path[112];snprintf(path,sizeof(path),"recordings/%s.route",value(reply,"operationId"));xSemaphoreTake(cb_fs_lock,portMAX_DELAY);cJSON *j=read_checked(path);const cJSON *r=cJSON_GetObjectItemCaseSensitive(j,"request");
 bool ok=j&&same(r,reply,"operationId")&&same(r,reply,"recordingId")&&same(r,reply,"sessionId")&&same(r,reply,"deviceId")&&target_equal(cJSON_GetObjectItemCaseSensitive(r,"target"),cJSON_GetObjectItemCaseSensitive(reply,"target"))&&cb_id_valid(value(reply,"threadId"))&&(!value(r,"expectedThreadId")[0]||!strcmp(value(r,"expectedThreadId"),value(reply,"threadId")));
 const cJSON *version=cJSON_GetObjectItemCaseSensitive(reply,"organizationVersion");ok=ok&&cJSON_IsNumber(version)&&version->valuedouble>0&&version->valuedouble<=UINT32_MAX&&version->valuedouble==(uint32_t)version->valuedouble;
 const cJSON *expected=cJSON_GetObjectItemCaseSensitive(r,"expectedOrganizationVersion");if(cJSON_IsNumber(expected))ok=ok&&version->valuedouble==expected->valuedouble+1;
 if(ok)ok=cb_media_remove_locked(CB_MEDIA_INTERNAL,path);
 count_locked();xSemaphoreGive(cb_fs_lock);cJSON_Delete(j);return ok;
}
void cb_capture_routing_status(cJSON *out){cJSON *j=cJSON_AddObjectToObject(out,"captureRouting");cJSON_AddNumberToObject(j,"version",1);cJSON_AddNumberToObject(j,"pending",pending);cJSON_AddStringToObject(j,"error",journal_error);cJSON_AddBoolToObject(j,"receiverSupported",supported);}
