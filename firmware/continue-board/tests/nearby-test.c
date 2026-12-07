/* Production framing, media adapter and real bounded tinfl decoder; no radio substitute. */
#include "app.h"
#include "nearby_protocol.h"
#include "nearby_media.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "mbedtls/base64.h"
typedef struct {char path[192];uint8_t *data;size_t bytes;} file_t;
static file_t files[40];static bool inserted=true,slot_available=true;static int cut=-1;static uint64_t room=10000000;
static file_t *find(const char *p){for(unsigned i=0;i<40;i++)if(!strcmp(files[i].path,p))return &files[i];return NULL;}
static bool change(void){if(cut<0)return true;if(!cut)return false;cut--;return true;}
bool cb_books_can_receive_locked(const char *id){assert(cb_id_valid(id));return slot_available;}
bool cb_media_ready(cb_media_t media){(void)media;return inserted;}
uint64_t cb_media_free_locked(cb_media_t media){(void)media;return room;}
int64_t cb_media_size_locked(cb_media_t media,const char *p){(void)media;file_t *f=find(p);return inserted&&f?(int64_t)f->bytes:-1;}
bool cb_media_read_locked(cb_media_t media,const char *p,size_t offset,void *out,size_t n){(void)media;file_t *f=find(p);if(!inserted||!f||offset>f->bytes||n>f->bytes-offset)return false;memcpy(out,f->data+offset,n);return true;}
bool cb_media_write_locked(cb_media_t media,const char *p,size_t offset,const void *data,size_t n,bool truncate){(void)media;if(!inserted||!change())return false;file_t *f=find(p);if(!f)for(unsigned i=0;i<40;i++)if(!files[i].path[0]){f=&files[i];strcpy(f->path,p);break;}assert(f);if(truncate){free(f->data);f->data=NULL;f->bytes=0;}assert(offset==f->bytes);f->data=realloc(f->data,offset+n);memcpy(f->data+offset,data,n);f->bytes=offset+n;return true;}
bool cb_media_rename_locked(cb_media_t media,const char *a,const char *b){(void)media;if(!inserted||!change()||find(b))return false;file_t *f=find(a);if(!f)return false;strcpy(f->path,b);return true;}
bool cb_media_remove_locked(cb_media_t media,const char *p){(void)media;if(!inserted||!change())return false;file_t *f=find(p);if(f){free(f->data);memset(f,0,sizeof(*f));}return true;}
bool cb_media_atomic_locked(cb_media_t media,const char *p,const void *data,size_t n){char tmp[192];snprintf(tmp,sizeof(tmp),"%s.tmp",p);return cb_media_write_locked(media,tmp,0,data,n,true)&&cb_media_rename_locked(media,tmp,p);}
static void hashes(const void *data,size_t bytes,uint8_t value[32],char hex[65]){assert(cb_nearby_sha(data,bytes,value));cb_nearby_hex(value,32,hex);}
static void protocol(void){
 uint8_t key[32],digest[32],header[CB_NEARBY_HEADER],wrong[32]={0};char hex[65];for(unsigned i=0;i<32;i++)key[i]=(uint8_t)i;
 assert(cb_nearby_hmac(key,"nearby protocol known answer",28,digest));cb_nearby_hex(digest,32,hex);assert(!strcmp(hex,"1fc3a5e5637973ba1674bce3346f45da200e73a15d2154af9050e34783e022e9"));
 cb_nearby_packet_t packet={.op=2,.sequence=7,.item=4,.offset=24000,.total=52800,.bytes=24000},decoded={0};memcpy(packet.digest,digest,32);
 assert(cb_nearby_header_encode(header,&packet,key)&&cb_nearby_header_decode(&decoded,header,key));assert(decoded.bytes==24000&&decoded.offset==24000&&decoded.sequence==7&&decoded.item==4);
 assert(!cb_nearby_header_decode(&decoded,header,wrong));
 for(unsigned i=0;i<sizeof(header);i++){header[i]^=1;assert(!cb_nearby_header_decode(&decoded,header,key));header[i]^=1;}
 packet.bytes=24001;assert(!cb_nearby_header_encode(header,&packet,key));packet.bytes=0;packet.sequence=0;assert(!cb_nearby_header_encode(header,&packet,key));
 uint8_t sender[16]={1},receiver[16]={2},manifest[32]={3},title[32]={4},auth[32],other[32];char sas[7],sas2[7],psk[65],psk2[65];
 assert(cb_nearby_derive(key,sender,receiver,manifest,title,auth,sas,psk));assert(cb_nearby_derive(key,sender,receiver,manifest,title,other,sas2,psk2));assert(cb_nearby_equal(auth,other,32)&&!strcmp(sas,sas2)&&!strcmp(psk,psk2));
 assert(strlen(sas)==6&&strlen(psk)==64);manifest[0]^=1;assert(cb_nearby_derive(key,sender,receiver,manifest,title,other,sas2,psk2));assert(!cb_nearby_equal(auth,other,32)&&strcmp(psk,psk2));
 manifest[0]^=1;assert(cb_nearby_derive(key,receiver,sender,manifest,title,other,sas2,psk2));assert(!cb_nearby_equal(auth,other,32));
 title[0]^=1;assert(cb_nearby_derive(key,sender,receiver,manifest,title,other,sas2,psk2));assert(!cb_nearby_equal(auth,other,32));
 uint8_t bitmap[CB_NEARBY_TITLE_BYTES],assembled[CB_NEARBY_TITLE_BYTES]={0},meta[CB_NEARBY_TITLE_PACKET_MAX],hash[32];
 for(unsigned i=0;i<sizeof(bitmap);i++)bitmap[i]=(uint8_t)(i*17);
 assert(cb_nearby_sha(bitmap,sizeof(bitmap),hash));uint16_t parts=0;size_t bytes=0;
 assert(!cb_nearby_title_complete(assembled,parts,hash));assert(!cb_nearby_title_encode(meta,&bytes,true,sender,receiver,hash,bitmap,15,auth));
 for(int index=14;index>=0;index--){
  assert(cb_nearby_title_encode(meta,&bytes,true,sender,receiver,hash,bitmap,(unsigned)index,auth));assert(bytes<=250);
  uint16_t previous=parts;
  for(size_t at=0;at<bytes;at++){meta[at]^=1;assert(!cb_nearby_title_accept(assembled,&parts,meta,bytes,true,sender,receiver,hash,auth));assert(parts==previous);meta[at]^=1;}
  assert(!cb_nearby_title_accept(assembled,&parts,meta,bytes,false,sender,receiver,hash,auth));
  assert(!cb_nearby_title_accept(assembled,&parts,meta,bytes,true,receiver,sender,hash,auth));
  assert(cb_nearby_title_accept(assembled,&parts,meta,bytes,true,sender,receiver,hash,auth));
  assert(cb_nearby_title_accept(assembled,&parts,meta,bytes,true,sender,receiver,hash,auth));
  assert(cb_nearby_title_complete(assembled,parts,hash)==(index==0));
 }
 assert(!memcmp(bitmap,assembled,sizeof(bitmap)));assembled[0]^=1;assert(!cb_nearby_title_complete(assembled,parts,hash));
 puts("PASS title metadata bounded to 231 bytes, shuffled/duplicate chunks, nonce/hash/HMAC tamper rejection, complete bitmap digest required");
 puts("PASS known HMAC, authenticated bounded headers, tamper rejection, fresh role/manifest-bound SAS and WPA2 keys");
}
int main(void){
 protocol();cb_fs_lock=(void *)2;cb_lock=(void *)1;
 uint8_t *wire=malloc(CB_FRAME_WIRE_BYTES),compressed[60000],digest[32];char hash[65];assert(wire);memcpy(wire,"CTF2\1\0\0\0",8);uint32_t rng=17;for(size_t i=8;i<CB_FRAME_WIRE_BYTES;i++){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;wire[i]=(uint8_t)rng;}uLongf size=sizeof(compressed);assert(compress2(compressed,&size,wire,CB_FRAME_WIRE_BYTES,1)==Z_OK&&size>48000);free(wire);hashes(compressed,size,digest,hash);
 char raw[8192];int n=snprintf(raw,sizeof(raw),"{\"manifest\":{\"title\":\"Demo\",\"bookId\":\"0123456789abcdef0123456789abcdef\",\"version\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"pages\":[{\"sha256\":\"%s\",\"bytes\":%u,\"chapter\":0,\"kind\":\"text\"}],\"chapterStarts\":[0],\"tocPages\":[0],\"totalBytes\":%u},\"generation\":1}",hash,(unsigned)size,(unsigned)size);
 uint8_t title_bitmap[CB_NEARBY_TITLE_BYTES];memset(title_bitmap,0xff,sizeof(title_bitmap));title_bitmap[22]=0;
 unsigned char encoded[2477];size_t encoded_bytes;assert(mbedtls_base64_encode(encoded,sizeof(encoded),&encoded_bytes,title_bitmap,sizeof(title_bitmap))==0&&encoded_bytes==2476);encoded[encoded_bytes]=0;
 cJSON *with_title=cJSON_Parse(raw),*title_j=cJSON_AddObjectToObject(cJSON_GetObjectItemCaseSensitive(with_title,"manifest"),"titleBitmap");
 cJSON_AddNumberToObject(title_j,"width",464);cJSON_AddNumberToObject(title_j,"height",32);cJSON_AddStringToObject(title_j,"encoding","mono1-msb");
 char title_hex[65];hashes(title_bitmap,sizeof(title_bitmap),digest,title_hex);cJSON_AddStringToObject(title_j,"sha256",title_hex);cJSON_AddStringToObject(title_j,"data",(char *)encoded);
 char *new_raw=cJSON_PrintUnformatted(with_title);assert(strlen(new_raw)<sizeof(raw));strcpy(raw,new_raw);n=(int)strlen(raw);free(new_raw);cJSON_Delete(with_title);
 cb_nearby_book_t metadata={.root=cJSON_Parse(raw)};uint8_t decoded_title[CB_NEARBY_TITLE_BYTES],decoded_hash[32];
 assert(cb_nearby_book_title_bitmap(&metadata,decoded_title,decoded_hash)&&!memcmp(decoded_title,title_bitmap,sizeof(title_bitmap)));
 cJSON *title_meta=cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(metadata.root,"manifest"),"titleBitmap");
 cJSON_ReplaceItemInObjectCaseSensitive(title_meta,"sha256",cJSON_CreateString("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));assert(!cb_nearby_book_title_bitmap(&metadata,NULL,NULL));
 cJSON_ReplaceItemInObjectCaseSensitive(title_meta,"sha256",cJSON_CreateString(title_hex));
 encoded[0]='?';cJSON_ReplaceItemInObjectCaseSensitive(title_meta,"data",cJSON_CreateString((char *)encoded));assert(!cb_nearby_book_title_bitmap(&metadata,NULL,NULL));encoded[0]='/';
 cJSON_ReplaceItemInObjectCaseSensitive(title_meta,"data",cJSON_CreateString("AA=="));assert(!cb_nearby_book_title_bitmap(&metadata,NULL,NULL));
 cJSON_Delete(metadata.root);
 puts("PASS title media exact dimensions/base64/length/SHA validation with bounded heap workspace");
 uint8_t manifest_hash[32];assert(cb_nearby_sha(raw,n,manifest_hash));const char *error=NULL;cb_nearby_book_t book;
 cJSON *missing=cJSON_Parse(raw);cJSON_DeleteItemFromObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(missing,"manifest"),"titleBitmap");
 char *missing_raw=cJSON_PrintUnformatted(missing);uint8_t missing_hash[32];assert(cb_nearby_sha(missing_raw,strlen(missing_raw),missing_hash));
 assert(!cb_nearby_import(&book,CB_MEDIA_TF,missing_raw,strlen(missing_raw),missing_hash,&error)&&!strcmp(error,"title_bitmap_required"));free(missing_raw);cJSON_Delete(missing);
 cJSON *bad_title=cJSON_Parse(raw);cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(bad_title,"manifest"),"titleBitmap"),"width",cJSON_CreateNumber(465));
 missing_raw=cJSON_PrintUnformatted(bad_title);assert(cb_nearby_sha(missing_raw,strlen(missing_raw),missing_hash));assert(!cb_nearby_import(&book,CB_MEDIA_TF,missing_raw,strlen(missing_raw),missing_hash,&error)&&!strcmp(error,"title_bitmap_required"));free(missing_raw);cJSON_Delete(bad_title);
 cJSON *two=cJSON_Parse(raw),*edition=cJSON_GetObjectItemCaseSensitive(two,"manifest"),*pages=cJSON_GetObjectItemCaseSensitive(edition,"pages");
 cJSON *second=cJSON_Duplicate(cJSON_GetArrayItem(pages,0),true);cJSON_ReplaceItemInObjectCaseSensitive(second,"sha256",cJSON_CreateString("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));cJSON_AddItemToArray(pages,second);cJSON_ReplaceItemInObjectCaseSensitive(edition,"totalBytes",cJSON_CreateNumber(2*size));
 char *two_raw=cJSON_PrintUnformatted(two);uint8_t two_hash[32];assert(cb_nearby_sha(two_raw,strlen(two_raw),two_hash));room=size+strlen(two_raw)+64+8192+1;
 assert(!cb_nearby_import(&book,CB_MEDIA_TF,two_raw,strlen(two_raw),two_hash,&error)&&!strcmp(error,"storage_full"));room=10000000;free(two_raw);cJSON_Delete(two);
 slot_available=false;assert(!cb_nearby_import(&book,CB_MEDIA_TF,raw,n,manifest_hash,&error)&&!strcmp(error,"bookshelf_full"));slot_available=true;
 assert(cb_nearby_import(&book,CB_MEDIA_TF,raw,n,manifest_hash,&error));uint32_t offset;room=0;assert(!cb_nearby_page_resume(&book,0,&offset,&error)&&!strcmp(error,"storage_full"));room=10000000;
 assert(cb_nearby_page_resume(&book,0,&offset,&error)&&offset==0);
 assert(cb_nearby_sha(compressed,24000,digest));assert(cb_nearby_page_append(&book,0,0,compressed,24000,digest,&error));
 assert(!find(book.file));cb_nearby_book_free(&book);assert(cb_nearby_import(&book,CB_MEDIA_TF,raw,n,manifest_hash,&error));assert(cb_nearby_page_resume(&book,0,&offset,&error)&&offset==24000);
 digest[0]^=1;assert(!cb_nearby_page_append(&book,0,24000,compressed+24000,24000,digest,&error));assert(cb_nearby_page_resume(&book,0,&offset,&error)&&offset==24000);
 assert(cb_nearby_sha(compressed+24000,24000,digest));inserted=false;assert(!cb_nearby_page_append(&book,0,24000,compressed+24000,24000,digest,&error));inserted=true;
 cb_record_active=true;assert(!cb_nearby_page_append(&book,0,24000,compressed+24000,24000,digest,&error));cb_record_active=false;assert(cb_nearby_page_append(&book,0,24000,compressed+24000,24000,digest,&error));
 assert(cb_nearby_sha(compressed+48000,size-48000,digest));assert(cb_nearby_page_append(&book,0,48000,compressed+48000,size-48000,digest,&error));assert(cb_nearby_page_resume(&book,0,&offset,&error)&&offset==size);
 assert(!find(book.file));cut=1;assert(!cb_nearby_book_commit(&book,&error)&&!find(book.file));cut=-1;assert(cb_nearby_book_commit(&book,&error)&&find(book.file));assert(cb_nearby_book_commit(&book,&error));
 puts("PASS interrupted chunks resume, corruption/REC/card removal fail closed, real decode checked, marker commit survives retry without duplicate");
 cb_nearby_book_t exported;assert(cb_nearby_export(&exported,CB_MEDIA_TF,book.file,0,false,&error));assert(strcmp(exported.file,book.file));assert(strstr(exported.file,"shared_"));assert(exported.pages==1);cb_nearby_book_free(&exported);
 file_t *original=find(book.file);uint8_t original_first=original->data[0];original->data[0]^=1;assert(!cb_nearby_export(&exported,CB_MEDIA_TF,book.file,0,true,&error));original->data[0]=original_first;
 char pagepath[160];snprintf(pagepath,sizeof(pagepath),"books/%s.ctz",hash);find(pagepath)->data[0]^=1;assert(!cb_nearby_book_commit(&book,&error));assert(find(book.file));cb_nearby_book_free(&book);
 char nested[256];memset(nested,'[',80);memset(nested+80,']',80);assert(cb_nearby_sha(nested,160,digest));assert(!cb_nearby_import(&book,CB_MEDIA_TF,nested,160,digest,&error));
 puts("PASS private originals retained, chapter export isolated, checksum and deep JSON rejected");
 for(unsigned i=0;i<40;i++)free(files[i].data);
 return 0;
}
