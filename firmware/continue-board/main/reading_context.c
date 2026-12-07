#include "reading_context.h"
#include "mbedtls/sha256.h"
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <math.h>
#define READING_MAGIC 0x31524343u
_Static_assert(sizeof(cb_reading_blob_t)<CB_READING_TAIL_BYTES,"Reading context exceeds reserved tail");
static const char *str(const cJSON *j,const char *key){const char *s=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,key));return s?s:"";}
static bool integer(const cJSON *j,const char *key,uint32_t *out){double n=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j,key));if(!isfinite(n)||n<0||n>UINT32_MAX||n!=(uint32_t)n)return false;*out=(uint32_t)n;return true;}
static unsigned codepoints(const char *s){
 const unsigned char *p=(const unsigned char *)s;unsigned n=0;
 while(*p){unsigned bytes;uint32_t cp;
  if(*p<0x80){bytes=1;cp=*p;}else if(*p>=0xc2&&*p<=0xdf){bytes=2;cp=*p&31;}else if(*p>=0xe0&&*p<=0xef){bytes=3;cp=*p&15;}else if(*p>=0xf0&&*p<=0xf4){bytes=4;cp=*p&7;}else return UINT32_MAX;
  for(unsigned i=1;i<bytes;i++){if((p[i]&0xc0)!=0x80)return UINT32_MAX;cp=(cp<<6)|(p[i]&63);}
  if((bytes==3&&cp<0x800)||(bytes==4&&cp<0x10000)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return UINT32_MAX;
  p+=bytes;if(++n>4000)return UINT32_MAX;
 }return n;
}
bool cb_reading_valid(const cb_frozen_reading_t *r){
 return r&&memchr(r->book_id,0,sizeof(r->book_id))&&memchr(r->book_version,0,sizeof(r->book_version))&&memchr(r->frame_hash,0,sizeof(r->frame_hash))&&memchr(r->source_revision,0,sizeof(r->source_revision))&&memchr(r->chapter_id,0,sizeof(r->chapter_id))&&memchr(r->excerpt,0,sizeof(r->excerpt))&&cb_id_valid(r->book_id)&&cb_id_valid(r->chapter_id)&&cb_hash_valid(r->book_version)&&cb_hash_valid(r->frame_hash)&&cb_hash_valid(r->source_revision)&&r->page<1024&&r->end_offset>r->start_offset&&r->end_offset-r->start_offset<=4000&&codepoints(r->excerpt)==r->end_offset-r->start_offset;
}
static bool json_no_nul(const unsigned char *data,size_t n){
 for(size_t i=0;i<n;i++){if(!data[i])return false;if(data[i]=='\\'&&i+1<n){if(i+5<n&&data[i+1]=='u'&&!memcmp(data+i+2,"0000",4))return false;i++;}}return true;
}
bool cb_reading_parse(const void *data,size_t bytes,const char *book,const char *version,unsigned page,const cJSON *spec,cb_frozen_reading_t *out){
 memset(out,0,sizeof(*out));const cJSON *text=cJSON_GetObjectItemCaseSensitive(spec,"text");uint32_t count=0,schema=0;uint8_t digest[32];char hash[65];
 if(!bytes||bytes>CB_READING_SIDECAR_BYTES||!json_no_nul(data,bytes)||!integer(text,"schema",&schema)||schema!=1||!integer(text,"bytes",&count)||count!=bytes||!cb_hash_valid(str(text,"sha256"))||mbedtls_sha256(data,bytes,digest,0))return false;
 for(unsigned i=0;i<32;i++)snprintf(hash+2*i,3,"%02x",digest[i]);
 if(strcmp(hash,str(text,"sha256")))return false;
 cJSON *j=cJSON_ParseWithLength(data,bytes);if(!j)return false;
 uint32_t start=0,end=0,expected_start=0,expected_end=0;
 bool ok=integer(j,"schema",&schema)&&schema==1&&cb_id_valid(book)&&cb_hash_valid(version)&&page<1024&&
 cb_hash_valid(str(j,"frameSha256"))&&cb_hash_valid(str(j,"sourceRevision"))&&cb_id_valid(str(j,"chapterId"))&&!strcmp(str(j,"bookId"),book)&&!strcmp(str(j,"frameSha256"),str(spec,"sha256"))&&!strcmp(str(j,"sourceRevision"),str(spec,"sourceRevision"))&&!strcmp(str(j,"chapterId"),str(spec,"chapterId"))&&integer(j,"startOffset",&start)&&integer(j,"endOffset",&end)&&integer(spec,"startOffset",&expected_start)&&integer(spec,"endOffset",&expected_end)&&start==expected_start&&end==expected_end&&strlen(str(j,"excerpt"))<=CB_READING_TEXT_BYTES;
 if(ok){snprintf(out->book_id,sizeof(out->book_id),"%s",book);snprintf(out->book_version,sizeof(out->book_version),"%s",version);snprintf(out->frame_hash,sizeof(out->frame_hash),"%s",str(j,"frameSha256"));snprintf(out->source_revision,sizeof(out->source_revision),"%s",str(j,"sourceRevision"));snprintf(out->chapter_id,sizeof(out->chapter_id),"%s",str(j,"chapterId"));out->page=page;out->start_offset=start;out->end_offset=end;strcpy(out->excerpt,str(j,"excerpt"));ok=cb_reading_valid(out);}
 cJSON_Delete(j);if(!ok)memset(out,0,sizeof(*out));return ok;
}
cJSON *cb_reading_json(const cb_frozen_reading_t *r,bool frozen){
 if(!cb_reading_valid(r))return NULL;
 cJSON *j=cJSON_CreateObject();
 cJSON_AddStringToObject(j,"bookId",r->book_id);cJSON_AddStringToObject(j,"sourceRevision",r->source_revision);cJSON_AddStringToObject(j,"chapterId",r->chapter_id);cJSON_AddNumberToObject(j,"startOffset",r->start_offset);cJSON_AddNumberToObject(j,"endOffset",r->end_offset);cJSON_AddStringToObject(j,"excerpt",r->excerpt);
 cJSON_AddStringToObject(j,"bookVersion",r->book_version);cJSON_AddNumberToObject(j,"page",r->page);
 if(frozen)cJSON_AddStringToObject(j,"frameSha256",r->frame_hash);
 return j;
}
bool cb_reading_blob_make(cb_reading_blob_t *b,const cb_record_t *record,const cb_frozen_reading_t *r){
 if(!cb_reading_valid(r)||!cb_id_valid(record->id)||!cb_hash_valid(record->hash))return false;
 memset(b,0,sizeof(*b));b->magic=READING_MAGIC;strcpy(b->record_id,record->id);strcpy(b->pcm_hash,record->hash);strcpy(b->owner,record->owner);b->reading=*r;
 return mbedtls_sha256((const uint8_t *)b,offsetof(cb_reading_blob_t,checksum),b->checksum,0)==0;
}
bool cb_reading_blob_valid(const cb_reading_blob_t *b,const cb_record_t *record,const uint8_t expected[32]){
 uint8_t hash[32];return b->magic==READING_MAGIC&&!memcmp(b->record_id,record->id,sizeof(b->record_id))&&!memcmp(b->pcm_hash,record->hash,sizeof(b->pcm_hash))&&!memcmp(b->owner,record->owner,sizeof(b->owner))&&cb_reading_valid(&b->reading)&&mbedtls_sha256((const uint8_t *)b,offsetof(cb_reading_blob_t,checksum),hash,0)==0&&!memcmp(hash,b->checksum,32)&&!memcmp(hash,expected,32);
}
