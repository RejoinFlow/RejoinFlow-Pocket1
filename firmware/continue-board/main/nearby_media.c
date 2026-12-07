#include "nearby_media.h"
#include "app.h"
#include "book_decoder.h"
#include "books.h"
#include "power_control.h"
#include "mbedtls/base64.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
static const char *str(const cJSON *j,const char *k){const char *s=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,k));return s?s:"";}
static bool integer(const cJSON *j,uint32_t max,uint32_t *out){if(!cJSON_IsNumber(j)||j->valuedouble<0||j->valuedouble>max||floor(j->valuedouble)!=j->valuedouble)return false;*out=(uint32_t)j->valuedouble;return true;}
static bool storage_lock(void){return !cb_record_active&&!cb_power_shutting_down()&&xSemaphoreTake(cb_fs_lock,pdMS_TO_TICKS(100))==pdTRUE;}
void cb_nearby_book_free(cb_nearby_book_t *b){free(b->json);cJSON_Delete(b->root);memset(b,0,sizeof(*b));}
static const cJSON *edition(const cb_nearby_book_t *b){return cJSON_GetObjectItemCaseSensitive(b->root,"manifest");}
bool cb_nearby_page_spec(const cb_nearby_book_t *b,unsigned index,char hash[65],uint32_t *bytes){
 if(index>=b->pages)return false;
 const cJSON *p=cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(edition(b),"pages"),(int)index);const char *s=str(p,"sha256");
 if(!cb_hash_valid(s)||!integer(cJSON_GetObjectItemCaseSensitive(p,"bytes"),CB_NEARBY_PAGE_MAX,bytes)||!*bytes)return false;
 strcpy(hash,s);return true;
}
/* cJSON's generic recursion ceiling is too deep for an embedded task stack. */
static bool bounded_json(const char *raw,size_t n){
 unsigned depth=0;bool string=false,escape=false;
 for(size_t i=0;i<n;i++){unsigned char c=(unsigned char)raw[i];if(!c)return false;
  if(string){if(escape){escape=false;continue;}if(c=='\\'){escape=true;continue;}if(c=='"')string=false;continue;}
  if(c=='"')string=true;else if(c=='{'||c=='['){if(++depth>16)return false;}else if(c=='}'||c==']'){if(!depth)return false;depth--;}
 }return !depth&&!string&&!escape;
}
void cb_nearby_book_title(const cb_nearby_book_t *b,char out[97]){
 const char *title=str(edition(b),"title");size_t n=strlen(title);if(n>96)n=96;
 while(n&&((unsigned char)title[n]&0xc0)==0x80)n--;
 memcpy(out,title,n);out[n]=0;
}
bool cb_nearby_book_title_bitmap(const cb_nearby_book_t *b,uint8_t out[CB_NEARBY_TITLE_BYTES],uint8_t digest[32]){
 const cJSON *j=cJSON_GetObjectItemCaseSensitive(edition(b),"titleBitmap");uint32_t width,height;
 const char *data=str(j,"data"),*hash=str(j,"sha256");size_t n=strlen(data),decoded=0;
 if(!cJSON_IsObject(j)||!integer(cJSON_GetObjectItemCaseSensitive(j,"width"),464,&width)||width!=464||
  !integer(cJSON_GetObjectItemCaseSensitive(j,"height"),32,&height)||height!=32||strcmp(str(j,"encoding"),"mono1-msb")||
  !cb_hash_valid(hash)||n!=2476||data[n-1]!='=')return false;
 for(size_t i=0;i<n-1;i++){unsigned char c=(unsigned char)data[i];if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/'))return false;}
 const char *alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
 const char *last=strchr(alphabet,data[n-2]);if(!last||((last-alphabet)&3))return false;
 uint8_t *bitmap=out?out:malloc(CB_NEARBY_TITLE_BYTES),actual[32];char hex[65];
 bool ok=bitmap&&mbedtls_base64_decode(bitmap,CB_NEARBY_TITLE_BYTES,&decoded,(const unsigned char *)data,n)==0&&decoded==CB_NEARBY_TITLE_BYTES&&cb_nearby_sha(bitmap,decoded,actual);
 if(ok){cb_nearby_hex(actual,32,hex);ok=!strcmp(hex,hash);if(ok&&digest)memcpy(digest,actual,32);}
 if(!out)free(bitmap);
 return ok;
}
static bool validate(cb_nearby_book_t *b){
 const cJSON *m=edition(b),*pages=cJSON_GetObjectItemCaseSensitive(m,"pages");const char *id=str(m,"bookId"),*version=str(m,"version");
 int n=cJSON_GetArraySize(pages);if(!cJSON_IsObject(m)||!cJSON_IsArray(pages)||!cb_id_valid(id)||!cb_hash_valid(version)||n<1||n>1024)return false;b->pages=(unsigned)n;b->total=0;
 for(unsigned i=0;i<b->pages;i++){char hash[65];uint32_t bytes;if(!cb_nearby_page_spec(b,i,hash,&bytes))return false;b->total+=bytes;}
 const char *arrays[]={"chapterStarts","tocPages"};for(unsigned a=0;a<2;a++){const cJSON *indices=cJSON_GetObjectItemCaseSensitive(m,arrays[a]);int count=cJSON_GetArraySize(indices);if(!cJSON_IsArray(indices)||count<1||count>2000)return false;
  for(int i=0;i<count;i++){uint32_t index;if(!integer(cJSON_GetArrayItem(indices,i),b->pages-1,&index))return false;}}
 snprintf(b->file,sizeof(b->file),"books/%s_%.16s.book",id,version);return true;
}
static bool serialise(cb_nearby_book_t *b){b->json=cJSON_PrintUnformatted(b->root);b->bytes=b->json?strlen(b->json):0;return b->bytes>0&&b->bytes<=CB_NEARBY_MANIFEST_MAX&&cb_nearby_sha(b->json,b->bytes,b->digest);}
bool cb_nearby_export(cb_nearby_book_t *b,cb_media_t medium,const char *file,unsigned chapter,bool whole,const char **error){
 memset(b,0,sizeof(*b));b->media=medium;*error="book_unavailable";
 if(!file||strncmp(file,"books/",6)||!storage_lock())return false;
 int64_t n=cb_media_size_locked(medium,file);char *raw=n>64&&n<=CB_NEARBY_MANIFEST_MAX+64?malloc((size_t)n+1):NULL;
 bool ok=raw&&cb_media_read_locked(medium,file,0,raw,(size_t)n);xSemaphoreGive(cb_fs_lock);if(!ok){free(raw);return false;}raw[n]=0;
 uint8_t digest[32];char hex[65];ok=cb_nearby_sha(raw+64,(size_t)n-64,digest);cb_nearby_hex(digest,32,hex);
 if(!ok||memcmp(hex,raw,64)){free(raw);*error="manifest_checksum";return false;}
 b->root=bounded_json(raw+64,(size_t)n-64)?cJSON_ParseWithLength(raw+64,(size_t)n-64):NULL;free(raw);if(!validate(b)){*error="manifest_invalid";goto failed;}
 if(!cb_nearby_book_title_bitmap(b,NULL,NULL)){*error="title_bitmap_required";goto failed;}
 cJSON *m=cJSON_GetObjectItemCaseSensitive(b->root,"manifest");
 if(!whole){cJSON *old=cJSON_GetObjectItemCaseSensitive(m,"pages"),*subset=cJSON_CreateArray();int count=cJSON_GetArraySize(old);
  for(int i=0;i<count;i++){cJSON *page=cJSON_GetArrayItem(old,i);uint32_t ci;if(!strcmp(str(page,"kind"),"text")&&integer(cJSON_GetObjectItemCaseSensitive(page,"chapter"),2000,&ci)&&ci==chapter)cJSON_AddItemToArray(subset,cJSON_Duplicate(page,true));}
  if(!cJSON_GetArraySize(subset)){cJSON_Delete(subset);*error="chapter_unavailable";goto failed;}
  cJSON_ReplaceItemInObjectCaseSensitive(m,"pages",subset);cJSON *starts=cJSON_CreateArray(),*toc=cJSON_CreateArray();cJSON_AddItemToArray(starts,cJSON_CreateNumber(0));cJSON_AddItemToArray(toc,cJSON_CreateNumber(0));
  cJSON_ReplaceItemInObjectCaseSensitive(m,"chapterStarts",starts);cJSON_ReplaceItemInObjectCaseSensitive(m,"tocPages",toc);
 }
 /* Received editions use a separate stable identity; they never replace an original book. */
 cJSON_DeleteItemFromObjectCaseSensitive(m,"version");char *text=cJSON_PrintUnformatted(m);if(!text||!cb_nearby_sha(text,strlen(text),digest)){free(text);goto failed;}free(text);cb_nearby_hex(digest,32,hex);
 char id[48];snprintf(id,sizeof(id),"shared_%.32s",hex);cJSON_DeleteItemFromObjectCaseSensitive(m,"bookId");cJSON_AddStringToObject(m,"bookId",id);cJSON_AddStringToObject(m,"version",hex);
 cJSON *clean=cJSON_CreateObject();cJSON *copy=cJSON_Duplicate(m,true);cJSON_AddItemToObject(clean,"manifest",copy);cJSON_AddNumberToObject(clean,"generation",1);cJSON_Delete(b->root);b->root=clean;
 if(!validate(b))goto failed;
 cJSON_DeleteItemFromObjectCaseSensitive(copy,"totalBytes");cJSON_AddNumberToObject(copy,"totalBytes",b->total);
 if(!serialise(b))goto failed;
 return true;
failed:cb_nearby_book_free(b);return false;
}
bool cb_nearby_import(cb_nearby_book_t *b,cb_media_t medium,const char *raw,size_t n,const uint8_t expected[32],const char **error){
 memset(b,0,sizeof(*b));b->media=medium;*error="manifest_invalid";if(!n||n>CB_NEARBY_MANIFEST_MAX||!bounded_json(raw,n)||!cb_nearby_sha(raw,n,b->digest)||!cb_nearby_equal(b->digest,expected,32))return false;
 b->json=malloc(n+1);if(!b->json)return false;memcpy(b->json,raw,n);b->json[n]=0;b->bytes=n;b->root=cJSON_ParseWithLength(raw,n);
 uint32_t total;
 if(!validate(b)||!integer(cJSON_GetObjectItemCaseSensitive(edition(b),"totalBytes"),CB_NEARBY_PAGE_MAX*1024u,&total)||total!=b->total){cb_nearby_book_free(b);return false;}
 if(!cb_nearby_book_title_bitmap(b,NULL,NULL)){cb_nearby_book_free(b);*error="title_bitmap_required";return false;}
 if(!storage_lock()){cb_nearby_book_free(b);*error="storage_unavailable";return false;}
 bool room=cb_books_can_receive_locked(str(edition(b),"bookId"));xSemaphoreGive(cb_fs_lock);
 if(!room){cb_nearby_book_free(b);*error="bookshelf_full";return false;}
 /* Account for the entire unique-page package before downloading any bytes. */
 char (*seen)[65]=calloc(b->pages,65);unsigned unique=0;uint64_t needed=b->bytes+64+8192;bool capacity=seen!=NULL;
 for(unsigned i=0;capacity&&i<b->pages;i++){
  char hash[65];uint32_t bytes,offset=0;capacity=cb_nearby_page_spec(b,i,hash,&bytes);if(!capacity)break;
  unsigned j=0;while(j<unique&&strcmp(hash,seen[j]))j++;if(j<unique)continue;
  strcpy(seen[unique++],hash);capacity=cb_nearby_page_resume(b,i,&offset,error);if(capacity)needed+=bytes-offset;
 }
 if(capacity){capacity=storage_lock();if(capacity){capacity=cb_media_free_locked(medium)>=needed;xSemaphoreGive(cb_fs_lock);if(!capacity)*error="storage_full";}}
 free(seen);if(!capacity){cb_nearby_book_free(b);return false;}return true;
}
static void paths(const char *hash,char out[160],char partial[160]){snprintf(out,160,"books/%s.ctz",hash);snprintf(partial,160,"tmp/nearby_%s.part",hash);}
static bool verify_page(cb_media_t medium,const char *file,uint32_t bytes,const char *hash){
 if(cb_media_size_locked(medium,file)!=bytes)return false;
 uint8_t *data=malloc(bytes),*frame=malloc(CB_FRAME_WIRE_BYTES);uint8_t digest[32];char hex[65];
 bool ok=data&&frame&&cb_media_read_locked(medium,file,0,data,bytes)&&cb_nearby_sha(data,bytes,digest);if(ok){cb_nearby_hex(digest,32,hex);ok=!strcmp(hex,hash);}
 cb_book_decode_result_t result;if(ok)ok=cb_book_decode(frame,CB_FRAME_WIRE_BYTES,data,bytes,&result)&&!memcmp(frame,"CTF2\1\0\0\0",8);free(data);free(frame);return ok;
}
bool cb_nearby_page_read(const cb_nearby_book_t *b,unsigned index,uint32_t offset,void *out,size_t n){
 char hash[65],path[160],partial[160];uint32_t bytes;if(!cb_nearby_page_spec(b,index,hash,&bytes)||offset>bytes||n>bytes-offset||!storage_lock())return false;paths(hash,path,partial);
 bool ok=cb_media_read_locked(b->media,path,offset,out,n);xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_nearby_page_resume(const cb_nearby_book_t *b,unsigned index,uint32_t *offset,const char **error){
 char hash[65],path[160],partial[160];uint32_t bytes;*error="storage_unavailable";if(!cb_nearby_page_spec(b,index,hash,&bytes)||!storage_lock())return false;paths(hash,path,partial);
 bool ok=cb_media_ready(b->media);if(ok&&verify_page(b->media,path,bytes,hash)){*offset=bytes;xSemaphoreGive(cb_fs_lock);return true;}
 int64_t n=cb_media_size_locked(b->media,partial);if(n<0)n=0;
 if(n>bytes||(n<bytes&&n%CB_NEARBY_CHUNK)){ok=cb_media_remove_locked(b->media,partial);n=0;}
 if(ok&&n==bytes){if(verify_page(b->media,partial,bytes,hash)){cb_media_remove_locked(b->media,path);ok=cb_media_rename_locked(b->media,partial,path);}else{ok=cb_media_remove_locked(b->media,partial);n=0;}}
 if(ok&&n<bytes&&cb_media_free_locked(b->media)<bytes-(uint32_t)n+b->bytes+8192){ok=false;*error="storage_full";}
 *offset=(uint32_t)n;xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_nearby_page_append(const cb_nearby_book_t *b,unsigned index,uint32_t offset,const void *data,size_t n,const uint8_t expected[32],const char **error){
 char hash[65],path[160],partial[160];uint32_t bytes;uint8_t digest[32];*error="chunk_invalid";
 if(!cb_nearby_page_spec(b,index,hash,&bytes)||offset>=bytes||offset%CB_NEARBY_CHUNK||!n||n>CB_NEARBY_CHUNK||n!=((bytes-offset>CB_NEARBY_CHUNK)?CB_NEARBY_CHUNK:bytes-offset)||!cb_nearby_sha(data,n,digest)||!cb_nearby_equal(digest,expected,32)||!storage_lock())return false;
 paths(hash,path,partial);int64_t have=cb_media_size_locked(b->media,partial);if(have<0)have=0;bool ok=have==(int64_t)offset&&cb_media_write_locked(b->media,partial,offset,data,n,offset==0);*error="storage_write_failed";
 if(ok&&offset+n==bytes){ok=verify_page(b->media,partial,bytes,hash);if(ok){cb_media_remove_locked(b->media,path);ok=cb_media_rename_locked(b->media,partial,path);}else{cb_media_remove_locked(b->media,partial);*error="page_checksum";}}
 xSemaphoreGive(cb_fs_lock);return ok;
}
bool cb_nearby_book_commit(const cb_nearby_book_t *b,const char **error){
 *error="commit_failed";
 /* Release the media lock between pages so REC and navigation can preempt. */
 for(unsigned i=0;i<b->pages;i++){
  char hash[65],path[160],partial[160];uint32_t bytes;
  if(!cb_nearby_page_spec(b,i,hash,&bytes)||!storage_lock())return false;
  paths(hash,path,partial);bool verified=verify_page(b->media,path,bytes,hash);xSemaphoreGive(cb_fs_lock);
  if(!verified)return false;
 }
 char *checked=malloc(b->bytes+64),*readback=malloc(b->bytes+64);if(!checked||!readback){free(checked);free(readback);return false;}
 char hex[65];cb_nearby_hex(b->digest,32,hex);memcpy(checked,hex,64);memcpy(checked+64,b->json,b->bytes);
 bool ok=storage_lock();if(ok){
  ok=cb_books_can_receive_locked(str(edition(b),"bookId"));
  /* An identical durable marker makes retries idempotent even on FAT rename. */
  bool exists=cb_media_size_locked(b->media,b->file)==(int64_t)(b->bytes+64)&&cb_media_read_locked(b->media,b->file,0,readback,b->bytes+64)&&!memcmp(checked,readback,b->bytes+64);
  if(ok&&!exists)ok=cb_media_atomic_locked(b->media,b->file,checked,b->bytes+64);
  if(ok)ok=cb_media_size_locked(b->media,b->file)==(int64_t)(b->bytes+64)&&cb_media_read_locked(b->media,b->file,0,readback,b->bytes+64)&&!memcmp(checked,readback,b->bytes+64);
  xSemaphoreGive(cb_fs_lock);
 }
 free(checked);free(readback);return ok;
}
