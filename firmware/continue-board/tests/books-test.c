/* Actual books.c state machine, in-memory media with injected failures and
 * real zlib adapter for the ESP ROM miniz interface. No device I/O. */
#include "app.h"
#include "device_tools.h"
#include "media.h"
#include "mbedtls/sha256.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "action_input.h"
#include "home_dashboard.h"
void cb_action_dictation_cancel(void){}
static bool fail_title_alloc,fail_index_alloc;
static void *books_malloc(size_t n){if(fail_title_alloc&&n==1856)return NULL;return malloc(n);}
static void *books_calloc(size_t count,size_t bytes){return fail_index_alloc?NULL:calloc(count,bytes);}
#define malloc books_malloc
#define calloc books_calloc
bool cb_frame_read(int index,uint8_t *frame){(void)index;(void)frame;return false;}
void cb_record_ui_reading_tab(uint8_t *frame,uint32_t layout,const uint8_t *cached){(void)frame;(void)layout;(void)cached;}
void cb_record_ui_reading_notes(uint8_t *frame,unsigned count){(void)frame;(void)count;}
void cb_settings_record_owner(char out[65]){out[0]=0;}
#ifdef CB_BOARD_V3_NON_TOUCH
/* Include the real hardware recovery scheduler with mocked media and locks. */
#define ESP_PLATFORM 1
#endif
#include "../main/books.c"
#ifdef CB_BOARD_V3_NON_TOUCH
#undef ESP_PLATFORM
#endif
#undef malloc
#undef calloc
#include "connection_feedback.h"
atomic_bool cb_host_workflow=true,cb_home_after_record,cb_reconfiguring;
extern uint64_t host_time;
static bool waking;
atomic_bool cb_record_provisional,cb_record_discard,cb_record_latched;
static unsigned annotation_starts;static cb_record_extra_t annotation_capture;
void cb_record_begin(void){annotation_starts++;memset(&annotation_capture,0,sizeof(annotation_capture));cb_books_frozen_context(&annotation_capture,NULL);}
static cb_nearby_snapshot_t nearby_state;static unsigned nearby_started,nearby_chosen,nearby_confirmed,nearby_cancelled;
static unsigned nearby_select_calls,nearby_confirmation_mask;static bool select_generation_race;
static char candidate_lines[4][32];static unsigned candidate_draws;
void cb_nearby_cancel_request(void){nearby_cancelled++;}
void cb_nearby_snapshot(cb_nearby_snapshot_t *state){*state=nearby_state;}
static bool title_copy_fail;
bool cb_nearby_copy_title(uint32_t generation,uint8_t out[1856]){if(title_copy_fail||!nearby_state.title_ready||generation!=nearby_state.view_generation)return false;memset(out,0xa5,1856);return true;}
static bool nearby_begin(bool sending){
 nearby_started++;nearby_chosen=nearby_confirmed=nearby_select_calls=0;
 nearby_state=(cb_nearby_snapshot_t){.phase=CB_NEARBY_DISCOVERING,.sending=sending,.selected=UINT32_MAX,.view_generation=10};return true;
}
bool cb_nearby_begin_send(cb_media_t media,const char *path,unsigned index,bool whole){(void)media;assert(path[0]);(void)index;(void)whole;return nearby_begin(true);}
bool cb_nearby_begin_receive(cb_media_t media){(void)media;return nearby_begin(false);}
bool cb_nearby_select(unsigned candidate,uint32_t generation){
 nearby_select_calls++;
 /* Radio may replace the same candidate's nonce after the UI snapshot. */
 if(select_generation_race){select_generation_race=false;strcpy(nearby_state.names[1],"Replacement");nearby_state.view_generation++;}
 if(nearby_state.phase!=CB_NEARBY_DISCOVERING||nearby_state.selected!=UINT32_MAX||candidate>=nearby_state.candidates||generation!=nearby_state.view_generation)return false;
 nearby_chosen=candidate+1;nearby_state.selected=candidate;nearby_state.view_generation++;return true;
}
bool cb_nearby_confirm(uint32_t generation){
 if(nearby_state.phase!=CB_NEARBY_CONFIRMING||!nearby_state.title_ready||!nearby_state.code[0]||generation!=nearby_state.view_generation)return false;
 nearby_confirmed=generation;nearby_confirmation_mask|=nearby_state.sending?1u:2u;nearby_state.local_confirmed=true;nearby_state.view_generation++;return true;
}

void cb_capture_routing_tick(void){}
bool cb_capture_routing_key(const char *key,bool held){(void)key;(void)held;return false;}
void cb_pm_activity(void){}
atomic_bool cb_audio_unsaved;
static bool tools_active,shake_allowed=true;static unsigned tools_calls,gesture_activity;
bool cb_tools_controller_active(void){return tools_active;}
bool cb_tools_shake_allowed_locked(void){return shake_allowed&&!cb_display_busy;}
void cb_display_motion_activity_locked(void){gesture_activity++;}
void cb_display_notify(void){}
bool cb_tools_key(const char *key,bool held){(void)key;(void)held;tools_calls++;return tools_active;}
bool cb_display_activity(void){bool result=waking;waking=false;return result;}
static bool cloud_available,lan_available=true;
bool cb_cloud_enabled(void){return cloud_available;}
bool cb_book_source_available(cb_book_source_t source){return cb_book_route(source,cloud_available,lan_available)==source;}
cb_connection_state_t cb_network_connection_state(void){return CB_CONNECTION_WIFI_CONNECTING;}
bool cb_item_request(const cb_item_command_t *command){(void)command;return false;}
void cb_action_request(const cb_page_t *page,const char *operation_id){(void)operation_id;(void)page;assert(!"reading must not open desktop");}
bool cb_record_ui_key_locked(const char *key,bool held){(void)key;(void)held;return false;}
bool cb_record_ui_handoff_locked(cb_page_t *page,char revision[CB_REVISION]){(void)page;(void)revision;return false;}
void cb_record_ui_navigation_intent_locked(void){}
bool cb_record_ui_action_locked(void){return false;}
bool cb_record_ui_oc_locked(void){return false;}
bool cb_display_oc_shown_locked(void){return false;}
void cb_record_ui_oc_menu_locked(const cb_context_t *context){(void)context;assert(!"reading must not open the OC menu");}
cb_record_ui_t cb_record_ui_snapshot_locked(void){return (cb_record_ui_t){0};}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_record_ui_defer_back_locked(void){return false;}
#endif
bool cb_pm_standby(void){return false;}
void cb_pm_work_begin(void){}
void cb_pm_work_end(void){}
bool cb_record_ui_browse_locked(void){return true;}
static char footer_text[32];
#ifdef CB_BOARD_V3_NON_TOUCH
static bool test_books_home_shown,test_primary_sparks;
enum { TEST_HOME_BOOK_TOP=555 };
static char home_book_fraction[24];
static char home_book_author[96];
#endif
void cb_ui_ascii_text(uint8_t *a,const char *b,unsigned c,unsigned d){
 (void)a;
 if(d>=280&&d<=490&&(d-280)%70==0&&nearby_state.phase==CB_NEARBY_DISCOVERING){
  snprintf(candidate_lines[(d-280)/70],32,"%s",b);candidate_draws++;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(d==TEST_HOME_BOOK_TOP+32){
  assert(c==40);
  snprintf(home_book_author,sizeof(home_book_author),"%s",b);
 }
 if(d==TEST_HOME_BOOK_TOP+73){
  assert(c+strlen(b)*16==488);
  snprintf(home_book_fraction,sizeof(home_book_fraction),"%s",b);
 }
 if(d==READER_FOOTER_FRACTION_Y){assert(c+strlen(b)*16==READER_FOOTER_RIGHT);
#else
 if(d==734){assert(c+strlen(b)*16==496);
#endif
  snprintf(footer_text,sizeof(footer_text),"%s",b);
 }
}
static bool split_shelf_volumes,tf_mount_delayed;
bool cb_media_ready(cb_media_t m){return m==CB_MEDIA_INTERNAL||(split_shelf_volumes&&!tf_mount_delayed&&m==CB_MEDIA_TF);}
typedef struct {char name[192];uint8_t *data;size_t bytes;} file_t;
static file_t files[400];static unsigned book_frame_reads,full_marker_reads;static bool inserted=true;static int cut=-1;static uint64_t room=100000000;
static file_t *file(const char *name){for(unsigned i=0;i<400;i++)if(!strcmp(name,files[i].name))return &files[i];return NULL;}
static bool change(void){if(cut<0)return true;if(cut==0)return false;cut--;return true;}
unsigned cb_spi_card_allocation_unit(void){return 32768;}
bool cb_spi_card_ready(void){return inserted;}
uint64_t cb_media_free_locked(cb_media_t medium){(void)medium;return inserted?room:0;}
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned tf_marker_opens,tf_marker_path_stats;
static unsigned tf_legacy_position_opens;
static bool turn_during_legacy_position,fail_indexed_marker_read;
bool cb_media_tf_reader_locked(const char *path,bool (*read)(FILE *,void *),void *context){
 if(read==read_local_page&&fail_indexed_marker_read)return false;
 if(strstr(path,".pos")&&strncmp(path,"books/positions/",16)){
  tf_legacy_position_opens++;
  if(turn_during_legacy_position){turn_during_legacy_position=false;assert(cb_books_key("right",false));}
 }
 file_t *entry=file(path);
 if(!inserted||!entry)return false;
 FILE *stream=tmpfile();
 if(!stream)return false;
 bool marker=strstr(path,".book")!=NULL;
 if(marker)tf_marker_opens++;
 bool ok=fwrite(entry->data,1,entry->bytes,stream)==entry->bytes&&!fseek(stream,0,SEEK_SET)&&read(stream,context)&&!ferror(stream);
 if(marker&&ftell(stream)==(long)entry->bytes)full_marker_reads++;
 return fclose(stream)==0&&ok;
}
#endif
int64_t cb_media_size_locked(cb_media_t m,const char *p){
#ifdef CB_BOARD_V3_NON_TOUCH
 if(m==CB_MEDIA_TF&&strstr(p,".book"))tf_marker_path_stats++;
#endif
 (void)m;file_t *f=file(p);return inserted&&f?(int64_t)f->bytes:-1;
}
bool cb_media_read_locked(cb_media_t m,const char *p,size_t offset,void *out,size_t n){(void)m;if(strstr(p,".ctz"))book_frame_reads++;
 if(strstr(p,".book")&&!offset&&n>64)full_marker_reads++;
 file_t *f=file(p);if(!inserted||!f||offset+n>f->bytes)return false;memcpy(out,f->data+offset,n);return true;}
bool cb_media_write_locked(cb_media_t m,const char *p,size_t offset,const void *data,size_t n,bool truncate){(void)m;if(!inserted||!change())return false;file_t *f=file(p);if(!f)for(unsigned i=0;i<400;i++)if(!files[i].name[0]){f=&files[i];strcpy(f->name,p);break;}assert(f);if(truncate){free(f->data);f->data=NULL;f->bytes=0;}assert(offset==f->bytes);f->data=realloc(f->data,offset+n);memcpy(f->data+offset,data,n);f->bytes=offset+n;return true;}
bool cb_media_rename_locked(cb_media_t m,const char *a,const char *b){(void)m;if(!inserted||!change())return false;file_t *f=file(a);if(!f||file(b))return false;strcpy(f->name,b);return true;}
bool cb_media_remove_locked(cb_media_t m,const char *p){(void)m;if(!inserted||!change())return false;file_t *f=file(p);if(f){free(f->data);memset(f,0,sizeof(*f));}return true;}
bool cb_media_atomic_locked(cb_media_t m,const char *p,const void *data,size_t n){char tmp[192];snprintf(tmp,sizeof(tmp),"%s.tmp",p);return cb_media_write_locked(m,tmp,0,data,n,true)&&cb_media_rename_locked(m,tmp,p);}
bool cb_media_list_locked(cb_media_t m,const char *path,cb_media_visit_t visit,void *context){
 assert(!strcmp(path,"books"));if(!inserted)return false;
 char names[400][192];unsigned n=0;
 for(unsigned i=0;i<400;i++){
  const char *name=files[i].name;
  if(strncmp(name,"books/",6))continue;
  const bool on_tf=!strncmp(name,"books/capacity-tf-",18);
  if(split_shelf_volumes&&((m==CB_MEDIA_TF)!=on_tf))continue;
  strcpy(names[n++],name+6);
 }
 for(unsigned i=0;i<n;i++)if(!visit(names[i],context))break;
 return true;
}

static uint8_t imported_title[1856];
static void set_title(cJSON *document,const uint8_t pixels[1856]){
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(document,"manifest");cJSON_DeleteItemFromObjectCaseSensitive(edition,"titleBitmap");
 cJSON *title=cJSON_AddObjectToObject(edition,"titleBitmap");cJSON_AddNumberToObject(title,"width",464);cJSON_AddNumberToObject(title,"height",32);cJSON_AddStringToObject(title,"encoding","mono1-msb");
 char digest[65];hash(pixels,1856,digest);cJSON_AddStringToObject(title,"sha256",digest);
 unsigned char encoded[2477];size_t bytes;assert(mbedtls_base64_encode(encoded,sizeof(encoded),&bytes,pixels,1856)==0&&bytes==2476);encoded[bytes]=0;cJSON_AddStringToObject(title,"data",(const char *)encoded);
}
static void write_manifest(const char *path,const cJSON *document){
 char *raw=cJSON_PrintUnformatted(document);assert(raw);size_t bytes=strlen(raw);char *checked=malloc(bytes+64);assert(checked);char digest[65];hash(raw,bytes,digest);memcpy(checked,digest,64);memcpy(checked+64,raw,bytes);
 assert(cb_media_write_locked(CB_MEDIA_INTERNAL,path,0,checked,bytes+64,true));free(checked);free(raw);
}
static void check_local_page_lookup(void){
 book_t book={.media=CB_MEDIA_TF,.pages=2,.local_import=true};
 strcpy(book.file,"books/test-local-index.book");
 strcpy(book.id,"tf_test");
 memset(book.version,'a',64);
 cJSON *root=cJSON_Parse("{\"manifest\":{\"chapterStarts\":[0],\"tocPages\":[1],\"pages\":[{\"chapter\":0,\"nested\":{\"label\":\"a}b\"}},{\"chapter\":3}]}}");
 assert(root);
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest");
 cJSON_AddStringToObject(edition,"bookId",book.id);
 cJSON_AddStringToObject(edition,"version",book.version);
 cJSON_AddItemToObject(edition,"chapterTitles",cJSON_Parse("[\"Start\",\"Next\",\"After\",\"Chapter Four\"]"));
 write_manifest(book.file,root);cJSON_Delete(root);
 local_page_index_t shelf_index={0};
 int count=0;size_t raw_bytes;
 char *raw=verified_marker(&book,&raw_bytes);assert(raw);
 root=shelf_manifest_buffer(book.media,raw,raw_bytes,&count);free(raw);
 assert(root&&count==2&&!shelf_index.rows);
 assert(cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetObjectItem(root,"manifest"),"pages"))==0);cJSON_Delete(root);
#ifdef CB_BOARD_V3_NON_TOUCH
 const unsigned open_count=tf_marker_opens;
 assert(!tf_marker_path_stats);
#endif
 unsigned reads=full_marker_reads;
 cJSON *spec=local_page_spec(&book,0,&shelf_index);assert(spec&&num(spec,"chapter")==0);cJSON_Delete(spec);
 local_page_location_t *cached=shelf_index.rows;assert(cached);
 spec=local_page_spec(&book,1,&shelf_index);assert(spec&&num(spec,"chapter")==3&&shelf_index.rows==cached);cJSON_Delete(spec);
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetArrayItem(shelf_index.chapter_titles,3)),"Chapter Four"));
#endif
 assert(full_marker_reads==reads+1);
 local_page_index_t uncached={0};
 spec=local_page_spec(&book,1,&uncached);assert(spec&&num(spec,"chapter")==3);cJSON_Delete(spec);
 assert(full_marker_reads==reads+2);
 clear_local_page_index(&uncached);
 fail_index_alloc=true;
 uncached=(local_page_index_t){0};
 spec=local_page_spec(&book,1,&uncached);
 fail_index_alloc=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(spec&&num(spec,"chapter")==3&&!uncached.rows);cJSON_Delete(spec);
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetArrayItem(uncached.chapter_titles,0)),"Start"));
 assert(full_marker_reads==reads+3&&tf_marker_opens==open_count+4&&!tf_marker_path_stats);
#else
 assert(!spec&&!uncached.rows);
#endif
 root=manifest(&book);
 assert(root&&num(cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(root,"manifest"),"pages"),1),"chapter")==3);
 cJSON_Delete(root);
 file_t *stored=file(book.file);stored->data[cached[1].offset+cached[1].length-2]='4';
 assert(!local_page_spec(&book,1,&shelf_index));
 assert(!local_page_spec(&book,2,&shelf_index));
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(full_marker_reads==reads+4&&tf_marker_opens==open_count+6);
 assert(!local_page_spec(&book,1,&uncached));
 assert(full_marker_reads==reads+5&&tf_marker_opens==open_count+7);
 /* Reordered legacy metadata still uses exactly one verified marker open. */
 root=cJSON_CreateObject();
 edition=cJSON_AddObjectToObject(root,"manifest");
 cJSON_AddStringToObject(edition,"bookId",book.id);
 cJSON_AddStringToObject(edition,"version",book.version);
 cJSON *pages=cJSON_AddArrayToObject(edition,"pages");
 cJSON_AddItemToArray(pages,cJSON_Parse("{\"chapter\":7}"));
 cJSON_AddItemToArray(pages,cJSON_Parse("{\"chapter\":8}"));
 write_manifest(book.file,root);
 spec=local_page_spec(&book,1,&shelf_index);
 assert(spec&&num(spec,"chapter")==8);cJSON_Delete(spec);
 assert(tf_marker_opens==open_count+9&&full_marker_reads==reads+6);
 cJSON_ReplaceItemInObjectCaseSensitive(edition,"version",cJSON_CreateString("wrong-edition"));
 write_manifest(book.file,root);cJSON_Delete(root);
 assert(!local_page_spec(&book,1,&uncached));
 assert(tf_marker_opens==open_count+10&&full_marker_reads==reads+7&&!tf_marker_path_stats);
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
 clear_local_page_index(&shelf_index);
 // Reinstall a marker in the original indexed layout and fail only its short read.
 cJSON *fresh=cJSON_Parse("{\"manifest\":{\"chapterStarts\":[0],\"tocPages\":[1],\"pages\":[{\"chapter\":0},{\"chapter\":3}]}}");
 edition=cJSON_GetObjectItemCaseSensitive(fresh,"manifest");
 cJSON_AddStringToObject(edition,"bookId",book.id);
 cJSON_AddStringToObject(edition,"version",book.version);
 write_manifest(book.file,fresh);cJSON_Delete(fresh);
 spec=local_page_spec(&book,0,&shelf_index);
 assert(spec&&shelf_index.rows);cJSON_Delete(spec);
 fail_indexed_marker_read=true;split_shelf_volumes=true;
 spec=local_page_spec(&book,1,&shelf_index);
 assert(spec&&num(spec,"chapter")==3);cJSON_Delete(spec);
 fail_indexed_marker_read=false;split_shelf_volumes=false;
#endif
 clear_local_page_index(&shelf_index);
 clear_local_page_index(&uncached);
 assert(cb_media_remove_locked(book.media,book.file));
 puts("PASS lazy local page index: first open verifies marker once, subsequent pages use checked slices, tampered row rejected");
}
static void assert_title_pixels(const uint8_t *frame,unsigned top,const uint8_t *title){for(unsigned y=0;y<32;y++)assert(!memcmp(frame+(top+y)*66+4,title+y*58,58));}
static cJSON *assignment;
static const char *text_payload;static bool text_failure;
static uint8_t wire[CB_FRAME_WIRE_BYTES],compressed[60000];static unsigned compressed_size,chunk_requests,last_chunk,progress_calls;static bool fail_progress;static unsigned verified_reports;
static cJSON *fixture_get(const char *path,size_t cap,int *status){(void)cap;*status=200;
 if(strstr(path,"/texts/")){assert(text_payload);if(text_failure){*status=503;return NULL;}size_t bytes=strlen(text_payload),length;unsigned char *encoded=malloc(4*((bytes+2)/3)+1);assert(encoded&&mbedtls_base64_encode(encoded,4*((bytes+2)/3)+1,&length,(const unsigned char *)text_payload,bytes)==0);encoded[length]=0;char hash_value[65];hash(text_payload,bytes,hash_value);cJSON *reply=cJSON_CreateObject();cJSON_AddStringToObject(reply,"sha256",hash_value);cJSON_AddStringToObject(reply,"data",(const char *)encoded);free(encoded);return reply;}
 if(strstr(path,"/catalog")){cJSON *j=cJSON_CreateObject(),*list=cJSON_AddArrayToObject(j,"books");cJSON *a=cJSON_Duplicate(assignment,true);cJSON_DeleteItemFromObjectCaseSensitive(a,"manifest");cJSON_AddItemToArray(list,a);return j;}
 if(strstr(path,"/editions/"))return cJSON_Duplicate(assignment,true);
 const char *part=strstr(path,"/chunks/");assert(part);unsigned index=(unsigned)atoi(part+8);last_chunk=index;chunk_requests++;
 unsigned offset=index*24000,n=compressed_size-offset;if(n>24000)n=24000;
 unsigned char encoded[33000];size_t length=0;assert(!mbedtls_base64_encode(encoded,sizeof(encoded),&length,compressed+offset,n));encoded[length]=0;
 cJSON *j=cJSON_CreateObject();const cJSON *spec=cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(assignment,"manifest"),"pages"),0);
 cJSON_AddStringToObject(j,"sha256",str(spec,"sha256"));cJSON_AddNumberToObject(j,"index",index);cJSON_AddStringToObject(j,"data",(char *)encoded);return j;
}
static cJSON *fixture_post(const char *path,const cJSON *body,int *status){assert(strstr(path,"/progress"));assert(body);progress_calls++;if(!strcmp(str(body,"state"),"verified")){verified_reports++;if(!fail_progress)cJSON_AddStringToObject(assignment,"state","verified");}*status=fail_progress?503:200;return cJSON_CreateObject();}
static cb_book_source_t assigned_source=CB_BOOK_CLOUD;
static unsigned catalog_calls[3];
cJSON *cb_book_request(cb_book_source_t source,const char *path,const cJSON *body,size_t cap,int *status){
 assert(source!=CB_BOOK_UNBOUND&&cb_book_source_available(source));
 if(strstr(path,"/catalog")){
  catalog_calls[source]++;
  assert(cap==16384);
  const char *query=strchr(path,'?');
  if(source==CB_BOOK_CLOUD&&shelf_capacity==CB_BOOK_EXPANDED_CAPACITY)assert(query&&!strcmp(query,"?bookSlots=32"));
  else assert(!query);
  if(source!=assigned_source){*status=404;return NULL;}
 }else assert(source==assigned_source);
 return body?fixture_post(path,body,status):fixture_get(path,cap,status);
}
static void advance(void){host_time+=20000;cb_books_step();}
static void save_position_after_idle(void){
 cb_display_requested=-1;host_time+=800;
 save_position();
}
static void prepare(void){
 uint32_t rng=17;memcpy(wire,"CTF2\1\0\0\0",8);for(unsigned i=8;i<sizeof(wire);i++){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;wire[i]=(uint8_t)rng;}
 uLongf n=sizeof(compressed);assert(compress2(compressed,&n,wire,sizeof(wire),1)==Z_OK);compressed_size=(unsigned)n;assert(compressed_size>48000);
 char sha[65];hash(compressed,n,sha);assignment=cJSON_CreateObject();cJSON_AddStringToObject(assignment,"bookId","0123456789abcdef0123456789abcdef");cJSON_AddStringToObject(assignment,"version","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");cJSON_AddStringToObject(assignment,"storage","internal");cJSON_AddNumberToObject(assignment,"generation",1);cJSON_AddNumberToObject(assignment,"initialPage",1);
 cJSON *m=cJSON_AddObjectToObject(assignment,"manifest");cJSON_AddStringToObject(m,"bookId",str(assignment,"bookId"));cJSON_AddStringToObject(m,"version",str(assignment,"version"));cJSON *pages=cJSON_AddArrayToObject(m,"pages");for(unsigned i=0;i<3;i++){cJSON *p=cJSON_CreateObject();cJSON_AddStringToObject(p,"sha256",sha);cJSON_AddNumberToObject(p,"bytes",n);cJSON_AddNumberToObject(p,"chapter",0);cJSON_AddItemToArray(pages,p);}
 cJSON_AddNumberToObject(m,"totalBytes",3*n);
 for(unsigned i=0;i<sizeof(imported_title);i++)imported_title[i]=(uint8_t)(i*37+11);
 set_title(assignment,imported_title);
 cJSON *toc=cJSON_AddArrayToObject(m,"tocPages");cJSON_AddItemToArray(toc,cJSON_CreateNumber(1));cJSON *starts=cJSON_AddArrayToObject(m,"chapterStarts");cJSON_AddItemToArray(starts,cJSON_CreateNumber(2));
}
static void imported_title_cards(void){
 /* This legacy fixture intentionally orders imported books first. */
 book_t first=shelf[0];shelf[0]=shelf[1];shelf[1]=first;
 assert(shelf_titles&&shelf_titles[1].checked_bitmap);
 shelf_titles[0]=shelf_titles[1];
 uint8_t frame[CB_FRAME_BYTES],generic[CB_FRAME_BYTES],other[1856];cb_page_t page={0};char revision[CB_REVISION];
 unsigned reads=book_frame_reads;selected=0;mode=1;
 assert(cb_books_frame_locked(frame,&page,revision));assert_title_pixels(frame,SHELF_FIRST_ROW+10,imported_title);
 assert(frame[SHELF_FIRST_ROW*66+2]==0&&frame[(SHELF_FIRST_ROW+SHELF_ROW_STEP)*66+2]==255);
 mode=5;assert(cb_books_frame_locked(frame,&page,revision));assert_title_pixels(frame,260,imported_title);
 /* A second checked edition gets its own name on both actual views. */
 cJSON *root=manifest(&shelf[0]);assert(root);cJSON *second=cJSON_Duplicate(root,true);assert(second);
 const char *second_id="fedcba9876543210fedcba9876543210";cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(second,"manifest"),"bookId",cJSON_CreateString(second_id));
 for(unsigned i=0;i<sizeof(other);i++)other[i]=(uint8_t)~imported_title[i];
 set_title(second,other);
 shelf[2]=shelf[1];shelf[1]=shelf[0];strcpy(shelf[1].id,second_id);strcpy(shelf[1].file,"books/second.book");write_manifest(shelf[1].file,second);count=3;mode=1;
 cache_shelf_title(1,second,cJSON_GetObjectItemCaseSensitive(second,"manifest"));
 assert(cb_books_key("right",false)&&selected==1);assert(cb_books_frame_locked(frame,&page,revision));
 assert_title_pixels(frame,SHELF_FIRST_ROW+10,imported_title);
 assert_title_pixels(frame,SHELF_FIRST_ROW+SHELF_ROW_STEP+10,other);
 assert(frame[SHELF_FIRST_ROW*66+2]==255&&frame[(SHELF_FIRST_ROW+SHELF_ROW_STEP)*66+2]==0);
 mode=5;assert(cb_books_frame_locked(frame,&page,revision));assert_title_pixels(frame,260,other);
 mode=1;assert(cb_books_key("right",false)&&shelf[selected].builtin);assert(cb_books_frame_locked(frame,&page,revision));
 assert(!memcmp(frame+(SHELF_FIRST_ROW+2*SHELF_ROW_STEP+10)*66+4,cb_reading_shelf_titles[0],28));
 shelf[3]=shelf[2];shelf[4]=shelf[1];shelf_titles[4]=shelf_titles[1];count=5;selected=3;
 assert(cb_books_key("right",false)&&selected==4);assert(cb_books_frame_locked(frame,&page,revision));
 assert_title_pixels(frame,SHELF_FIRST_ROW+10,other);assert(!strcmp(page.thread_id,second_id));
 assert(frame[(SHELF_FIRST_ROW+SHELF_ROW_STEP)*66+2]==255);
 assert(cb_books_key("right",false)&&selected==0);
 cb_selected=CB_READING;cb_display_requested=-1;cb_books_shelf_changed();assert(cb_display_requested==CB_READING);
 mode=2;cb_display_requested=-1;cb_books_shelf_changed();assert(cb_display_requested==-1);
 assert(cb_media_remove_locked(CB_MEDIA_INTERNAL,"books/second.book"));shelf[1]=shelf[2];count=2;selected=0;cJSON_Delete(second);
 /* Invalid title metadata keeps a fallback; the information page separately
    guards media failures. Shelf rendering never reads any page. */
 for(unsigned fault=0;fault<7;fault++){
  cJSON *broken=cJSON_Duplicate(root,true),*edition=cJSON_GetObjectItemCaseSensitive(broken,"manifest"),*title=cJSON_GetObjectItemCaseSensitive(edition,"titleBitmap");
  if(fault==0)cJSON_DeleteItemFromObjectCaseSensitive(edition,"titleBitmap");
  if(fault==1)cJSON_ReplaceItemInObjectCaseSensitive(title,"sha256",cJSON_CreateString("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
  if(fault==2)cJSON_ReplaceItemInObjectCaseSensitive(title,"data",cJSON_CreateString("AA=="));
  if(fault==3)cJSON_ReplaceItemInObjectCaseSensitive(edition,"bookId",cJSON_CreateString("different_book"));
  write_manifest(shelf[0].file,broken);
  if(fault<=2){cache_shelf_title(0,broken,edition);assert(!shelf_titles[0].checked_bitmap);}
  cJSON_Delete(broken);
  if(fault==4)file(shelf[0].file)->data[0]^=1;
  if(fault==5)inserted=false;
  fail_title_alloc=fault==6;
  mode=1;assert(cb_books_frame_locked(frame,&page,revision)&&!strncmp(page.id,"shelf_",6));
  unsigned y=SHELF_FIRST_ROW+10;
  for(unsigned row=0;row<32;row++)assert(!memcmp(frame+(y+row)*66+4,cb_reading_shelf_titles[1]+row*28,28));
  mode=5;assert(cb_books_frame_locked(frame,&page,revision)&&!strcmp(page.id,"reading_info"));
  assert(paint_template(generic,cb_reading_info_rle,sizeof(cb_reading_info_rle)));assert(!memcmp(frame+260*66,generic+260*66,32*66));
  assert(cb_books_key("back",false)&&mode==4);
  inserted=true;fail_title_alloc=false;
 }
 cJSON *legacy=cJSON_Duplicate(root,true),*edition=cJSON_GetObjectItemCaseSensitive(legacy,"manifest");
 cJSON_DeleteItemFromObjectCaseSensitive(edition,"titleBitmap");cJSON_AddStringToObject(edition,"title","Legacy English title");
 cache_shelf_title(0,legacy,edition);assert(!shelf_titles[0].checked_bitmap&&!strcmp(shelf_titles[0].ascii,"Legacy English title"));
 cJSON_Delete(legacy);
 write_manifest(shelf[0].file,root);cache_shelf_title(0,root,cJSON_GetObjectItemCaseSensitive(root,"manifest"));cJSON_Delete(root);mode=0;cb_selected=CB_BUILTIN_HOME;
 assert(book_frame_reads==reads);
 puts("PASS paged shelf: simultaneous SHA-checked title pixels, visible selection, wrap, legacy title fallback, shelf-only refresh and no page reads");
}
static void home_gesture(void){
 key_state_t key;key_state_init(&key,false,false,true,0,30,550);
 cb_action_input_prepare(&key,true,true);assert(key_state_update(&key,true,10)==KEY_EVENT_NONE);
 assert(key_state_update(&key,true,40)==KEY_EVENT_SHORT);
 cb_action_input_prepare(&key,true,false);assert(key_state_update(&key,true,800)==KEY_EVENT_NONE);
 assert(key_state_update(&key,false,810)==KEY_EVENT_NONE);assert(key_state_update(&key,false,840)==KEY_EVENT_NONE);
 cb_action_input_prepare(&key,true,false);assert(key_state_update(&key,true,850)==KEY_EVENT_NONE);
 assert(key_state_update(&key,true,880)==KEY_EVENT_NONE);assert(key_state_update(&key,false,900)==KEY_EVENT_NONE);
 assert(key_state_update(&key,false,930)==KEY_EVENT_SHORT);
 puts("PASS debounced press-time Action emits once; a later release-time Action still works");
}
static void nearby_draw(uint8_t *frame,cb_page_t *page,char *revision,bool shown){
 candidate_draws=0;memset(candidate_lines,0,sizeof(candidate_lines));
 assert(cb_books_frame_locked(frame,page,revision));
 if(shown)cb_books_shown_locked(page,revision);
}
static void nearby_ui_role(bool sending){
 /* Production books key/frame/shown code drives both endpoint roles. Only the
    radio/discovery/offer transport is faked; selected is never injected. */
 uint8_t frame[CB_FRAME_BYTES];cb_page_t page={0};char revision[CB_REVISION];
 book_t saved=shelf[selected];shelf[selected].builtin=false;strcpy(shelf[selected].file,"books/checked.book");
 mode=4;menu_choice=sending?3:5;menu_shown=UINT32_MAX;unsigned started=nearby_started,cancelled=nearby_cancelled;
 assert(cb_books_key("action",false)&&nearby_started==started);
 nearby_draw(frame,&page,revision,true);assert(cb_books_key("action",false)&&mode==6&&nearby_started==started+1);
 assert(nearby_state.sending==sending&&nearby_state.selected==UINT32_MAX);
 nearby_draw(frame,&page,revision,true);assert(!candidate_draws);assert(cb_books_key("action",false)&&!nearby_chosen&&!nearby_select_calls);
 nearby_state.candidates=2;nearby_state.view_generation++;strcpy(nearby_state.names[0],"First");strcpy(nearby_state.names[1],"Second");
 assert(cb_books_key("action",false)&&!nearby_select_calls);
 nearby_draw(frame,&page,revision,true);assert(candidate_draws==2&&!strcmp(candidate_lines[0],"> First")&&!strcmp(candidate_lines[1],"  Second"));
 assert(cb_books_key("right",false));assert(cb_books_key("action",false)&&!nearby_select_calls);
 nearby_draw(frame,&page,revision,false);assert(!strcmp(candidate_lines[1],"> Second"));assert(cb_books_key("action",false)&&!nearby_select_calls);
 cb_books_shown_locked(&page,revision);cb_display_busy=true;assert(cb_books_key("action",false)&&!nearby_select_calls);cb_display_busy=false;
 /* A third nearby device must not silently authorize an unseen snapshot. */
 nearby_state.candidates=3;strcpy(nearby_state.names[2],"Third");nearby_state.view_generation++;
 assert(cb_books_key("action",false)&&!nearby_select_calls);
 nearby_draw(frame,&page,revision,true);assert(candidate_draws==3&&!strcmp(candidate_lines[1],"> Second"));
 select_generation_race=true;assert(cb_books_key("action",false)&&!nearby_chosen&&nearby_select_calls==1&&nearby_state.selected==UINT32_MAX);
 nearby_draw(frame,&page,revision,true);assert(!strcmp(candidate_lines[1],"> Replacement"));
 assert(cb_books_key("action",false)&&nearby_chosen==2&&nearby_select_calls==2&&nearby_state.selected==1);
 nearby_draw(frame,&page,revision,true);assert(!candidate_draws);assert(cb_books_key("action",false)&&nearby_select_calls==2);
 /* Only a successful selection allows the simulated radio offer to arrive. */
 assert(nearby_state.selected==1);nearby_state.phase=CB_NEARBY_CONFIRMING;nearby_state.view_generation++;strcpy(nearby_state.code,"123456");strcpy(nearby_state.title,"Example");nearby_state.total_bytes=1234;
 assert(cb_books_key("action",false)&&!nearby_confirmed);
 nearby_draw(frame,&page,revision,true);assert(!page.context.monotonic_ms);assert(cb_books_key("action",false)&&!nearby_confirmed);
 nearby_state.title_ready=true;title_copy_fail=true;nearby_draw(frame,&page,revision,true);assert(cb_books_key("action",false)&&!nearby_confirmed);
 title_copy_fail=false;nearby_draw(frame,&page,revision,true);
 for(unsigned y=0;y<32;y++)for(unsigned x=0;x<58;x++)assert(frame[(335+y)*66+4+x]==0xa5);
 nearby_state.view_generation++;assert(cb_books_key("action",false)&&!nearby_confirmed);
 nearby_draw(frame,&page,revision,false);assert(cb_books_key("action",false)&&!nearby_confirmed);
 cb_books_shown_locked(&page,revision);uint32_t shown=nearby_state.view_generation;
 assert(cb_books_key("action",false)&&nearby_confirmed==shown&&nearby_state.local_confirmed);
 assert(cb_books_key("back",false)&&mode==4&&nearby_cancelled==cancelled+1);
 shelf[selected]=saved;
 puts(sending?"PASS sender UI: shown recipient selection, stale/multiple candidates rejected, verified title and SAS confirmation":"PASS receiver UI: shown sender selection, stale/multiple candidates rejected, verified title and SAS confirmation");
}
#include "novel-frames.generated.h"
static void reading_sidecars(void){
 selected=1;mode=2;book_t *book=&shelf[1];cJSON *root=manifest(book),*edition=cJSON_GetObjectItemCaseSensitive(root,"manifest"),*pages=cJSON_GetObjectItemCaseSensitive(edition,"pages"),*spec=cJSON_GetArrayItem(pages,2);assert(root&&spec);
 cJSON_AddStringToObject(spec,"sourceRevision","dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd");cJSON_AddStringToObject(spec,"chapterId","chapter");cJSON_AddNumberToObject(spec,"startOffset",10);cJSON_AddNumberToObject(spec,"endOffset",13);
 cJSON *j=cJSON_CreateObject();cJSON_AddNumberToObject(j,"schema",1);cJSON_AddStringToObject(j,"bookId",book->id);cJSON_AddStringToObject(j,"frameSha256",str(spec,"sha256"));cJSON_AddStringToObject(j,"sourceRevision",str(spec,"sourceRevision"));cJSON_AddStringToObject(j,"chapterId","chapter");cJSON_AddNumberToObject(j,"startOffset",10);cJSON_AddNumberToObject(j,"endOffset",13);cJSON_AddStringToObject(j,"excerpt","A\xf0\x9f\x8c\x8a\xe4\xb8\xad");char *raw=cJSON_PrintUnformatted(j);cJSON_Delete(j);char digest[65];hash(raw,strlen(raw),digest);
 cJSON *text=cJSON_AddObjectToObject(spec,"text");cJSON_AddNumberToObject(text,"schema",1);cJSON_AddNumberToObject(text,"bytes",strlen(raw));cJSON_AddStringToObject(text,"sha256",digest);char path[160];snprintf(path,sizeof(path),"books/%s.txt",digest);assert(cb_media_write_locked(book->media,path,0,raw,strlen(raw),true));write_manifest(book->file,root);
 text_payload=raw;assert(cb_media_remove_locked(book->media,path));text_failure=true;assert(!page_text_receive(book,2,spec)&&!file(path));text_failure=false;assert(page_text_receive(book,2,spec)&&file(path));text_payload=NULL;
 cb_frozen_reading_t *frozen=calloc(1,sizeof(*frozen));uint8_t *frame=malloc(CB_FRAME_BYTES);cb_page_t page={0};char revision[CB_REVISION];cb_record_extra_t extra={0};
 book->page=1;assert(cb_books_frame_locked(frame,&page,revision));cb_books_shown_locked(&page,revision);cb_books_frozen_context(&extra,frozen);assert(extra.book_page==1&&!frozen->book_id[0]);
 book->page=2;assert(cb_books_frame_locked(frame,&page,revision));cb_books_frozen_context(&extra,frozen);assert(extra.book_page==1&&!frozen->book_id[0]); /* drawing is not display */
 cb_books_shown_locked(&page,revision);cb_books_frozen_context(&extra,frozen);assert(extra.book_page==2&&cb_reading_valid(frozen)&&!strcmp(frozen->excerpt,"A\xf0\x9f\x8c\x8a\xe4\xb8\xad"));
 /* Frozen copy stays correct while later media breaks. A freshly shown bitmap
    with a missing/corrupt sidecar cannot inherit the prior valid excerpt. */
 file(path)->data[0]^=1;assert(cb_books_frame_locked(frame,&page,revision));assert(cb_reading_valid(frozen));cb_books_shown_locked(&page,revision);cb_books_frozen_context(&extra,frozen);assert(extra.book_page==2&&!frozen->book_id[0]);
 cJSON_DeleteItemFromObjectCaseSensitive(spec,"text");write_manifest(book->file,root);free(raw);free(frozen);free(frame);cJSON_Delete(root);
 puts("PASS reading sidecars: exact Unicode codepoint slice/hash/page binding, prepared page cannot replace BUSY-confirmed context, frozen copy retained, corrupt/missing source never fabricates excerpt");
}
static void real_sidecar_fixture(const char *path){
 FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>0&&n<1000000);rewind(f);char *data=malloc((size_t)n+1);assert(data&&fread(data,1,(size_t)n,f)==(size_t)n);fclose(f);data[n]=0;cJSON *j=cJSON_Parse(data);assert(j);const char *raw=str(j,"textJson");const cJSON *spec=cJSON_GetObjectItemCaseSensitive(j,"spec");cb_frozen_reading_t *reading=calloc(1,sizeof(*reading));
 assert(raw[0]&&reading&&cb_reading_parse(raw,strlen(raw),str(j,"bookId"),str(j,"bookVersion"),num(j,"page"),spec,reading));assert(cb_reading_valid(reading));
 cJSON *frozen=cb_reading_json(reading,true),*live=cb_reading_json(reading,false);assert(frozen&&live&&!strcmp(str(frozen,"excerpt"),reading->excerpt)&&!strcmp(str(live,"bookVersion"),reading->book_version)&&num(live,"page")==reading->page&&!cJSON_GetObjectItemCaseSensitive(live,"frameSha256"));
 assert(!cb_reading_parse(raw,strlen(raw),"different_book",str(j,"bookVersion"),num(j,"page"),spec,reading));
 size_t length=strlen(raw);char *nul=malloc(length+24);memcpy(nul,raw,length-1);strcpy(nul+length-1,",\"extra\":\"\\u0000\"}");cJSON *nul_spec=cJSON_Duplicate(spec,true),*nul_text=cJSON_GetObjectItem(nul_spec,"text");char nul_hash[65];hash(nul,strlen(nul),nul_hash);cJSON_ReplaceItemInObjectCaseSensitive(nul_text,"sha256",cJSON_CreateString(nul_hash));cJSON_ReplaceItemInObjectCaseSensitive(nul_text,"bytes",cJSON_CreateNumber(strlen(nul)));assert(!cb_reading_parse(nul,strlen(nul),str(j,"bookId"),str(j,"bookVersion"),num(j,"page"),nul_spec,reading));free(nul);cJSON_Delete(nul_spec);
 cJSON *wrong=cJSON_Duplicate(spec,true);cJSON_ReplaceItemInObjectCaseSensitive(wrong,"endOffset",cJSON_CreateNumber(num(wrong,"endOffset")+1));assert(!cb_reading_parse(raw,strlen(raw),str(j,"bookId"),str(j,"bookVersion"),num(j,"page"),wrong,reading));cJSON_Delete(wrong);
 assert(cb_reading_parse(raw,strlen(raw),str(j,"bookId"),str(j,"bookVersion"),num(j,"page"),spec,reading));reading->start_offset=0;reading->end_offset=4000;for(unsigned i=0;i<4000;i++)memcpy(reading->excerpt+i*4,"\xf0\x9f\x8c\x8a",4);reading->excerpt[16000]=0;assert(cb_reading_valid(reading));reading->excerpt[15999]=(char)0xff;assert(!cb_reading_valid(reading));reading->end_offset=4001;assert(!cb_reading_valid(reading));
 printf("PASS actual Edge book-pages sidecar: %zu UTF8 bytes, hash/Unicode offsets/frame/source/book binding; durable and live context serializers\n",strlen(raw));cJSON_Delete(frozen);cJSON_Delete(live);free(reading);cJSON_Delete(j);free(data);
}
static book_t *capacity_book(const char *id){
 for(unsigned i=0;i<count;i++)if(!strcmp(shelf[i].id,id))return &shelf[i];
 return NULL;
}
static void write_capacity_book(unsigned slot,bool tf,unsigned generation,const char *author){
 char id[48],path[128];
 snprintf(id,sizeof(id),"capacity_%02u",slot);
 snprintf(path,sizeof(path),"books/capacity-%s%02u.book",tf?"tf-":"internal-",slot);
 cJSON *marker=cJSON_Duplicate(assignment,true);
 assert(marker);
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(marker,"manifest");
 cJSON_ReplaceItemInObjectCaseSensitive(marker,"bookId",cJSON_CreateString(id));
 cJSON_ReplaceItemInObjectCaseSensitive(edition,"bookId",cJSON_CreateString(id));
 cJSON_ReplaceItemInObjectCaseSensitive(marker,"generation",cJSON_CreateNumber(generation));
 if(author)assert(cJSON_AddStringToObject(edition,"author",author));
 write_manifest(path,marker);
 cJSON_Delete(marker);
}
static void check_legacy_shelf_fallback(void){
 fail_index_alloc=true;
 cb_books_init_locked();
 assert(shelf_capacity==CB_BOOK_LEGACY_CAPACITY&&shelf==legacy_shelf&&count==1&&shelf[0].builtin);
 for(unsigned i=count;i<=CB_BOOK_LEGACY_CAPACITY;i++)snprintf(shelf[i].id,sizeof(shelf[i].id),"legacy_%02u",i);
 count=CB_BOOK_LEGACY_CAPACITY+1;
 assert(!cb_books_can_receive_locked("legacy_09")&&cb_books_can_receive_locked("legacy_01"));
 fail_index_alloc=false;
 shelf_storage_initialized=false; /* Other fixture scenarios start with a fresh boot. */
 count=0;
 puts("PASS PSRAM allocation failure preserves the legacy eight-slot shelf");
}
static void check_expanded_shelf_capacity(void){
 assert(!download&&shelf_capacity==CB_BOOK_EXPANDED_CAPACITY);
 for(unsigned i=0;i<400;i++){free(files[i].data);files[i]=(file_t){0};}
 cJSON_Delete(assignment);prepare();
 inserted=true;cut=-1;room=100000000;
 split_shelf_volumes=true;selected=0;count=0;recent_book[0]=0;
 mode=0;cb_display_requested=-1;cb_selected=CB_BUILTIN_HOME;
 cb_host_workflow=false;cloud_available=true;lan_available=false;assigned_source=CB_BOOK_CLOUD;
 retry_after[CB_BOOK_CLOUD]=0;last_poll=0;
 for(unsigned i=1;i<CB_BOOK_EXPANDED_CAPACITY;i++)write_capacity_book(i,(i%2)==0,1,NULL);
 write_capacity_book(1,true,7,NULL); /* Same id on both volumes occupies a single slot. */
 cb_books_init_locked();
 assert(count==CB_BOOK_EXPANDED_CAPACITY&&shelf[0].builtin&&capacity_book("capacity_09"));
 assert(capacity_book("capacity_01")->media==CB_MEDIA_TF&&capacity_book("capacity_01")->generation==7);
 assert(cb_books_can_receive_locked(str(assignment,"bookId")));
 cJSON *status=cJSON_CreateObject();cb_books_status(status);
 cJSON *reading=cJSON_GetObjectItemCaseSensitive(status,"reading");
 assert(num(reading,"shelfCapacity")==32&&num(reading,"shelfUsed")==31&&num(reading,"books")==32);
 cJSON_Delete(status);
 advance();assert(download&&download_admitted);
 book_t pending=target();
 write_capacity_book(32,true,8,NULL); /* Competing local import after transfer admission. */
 cb_books_init_locked();
 assert(count==CB_BOOK_EXPANDED_CAPACITY+1&&!cb_books_can_receive_locked(pending.id));
 for(unsigned i=0;i<8&&download;i++)advance();
 assert(!download&&!strcmp(transfer_error,"bookshelf_full")&&!file(pending.file));
 assert(cb_books_can_receive_locked("capacity_01")&&capacity_book("capacity_32"));
 mode=1;selected=count-1;
 uint8_t frame[CB_FRAME_BYTES];cb_page_t page;char revision[CB_REVISION];
 assert(cb_books_frame_locked(frame,&page,revision)&&!strcmp(page.thread_id,shelf[count-1].id));
 mode=0;selected=(unsigned)(capacity_book("capacity_01")-shelf);shelf[selected].page=2;
 cJSON_ReplaceItemInObjectCaseSensitive(assignment,"bookId",cJSON_CreateString("capacity_01"));
 cJSON_ReplaceItemInObjectCaseSensitive(assignment,"version",cJSON_CreateString("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));
 cJSON_ReplaceItemInObjectCaseSensitive(assignment,"generation",cJSON_CreateNumber(99));
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(assignment,"manifest");
 cJSON_ReplaceItemInObjectCaseSensitive(edition,"bookId",cJSON_CreateString(str(assignment,"bookId")));
 cJSON_ReplaceItemInObjectCaseSensitive(edition,"version",cJSON_CreateString(str(assignment,"version")));
 advance();
 assert(download&&download_admitted&&capacity_book("capacity_01")->generation==7&&capacity_book("capacity_01")->page==2);
 for(unsigned i=0;i<8&&download;i++)advance();
 assert(!download&&!strcmp(transfer_state,"verified")&&count==CB_BOOK_EXPANDED_CAPACITY+1);
 assert(capacity_book("capacity_01")->generation==99&&capacity_book("capacity_01")->page==1);
 assert(file("books/capacity-tf-01.book"));
 puts("PASS 32 private books across flash/TF, paged shelf, same-id update at capacity, late slot race never publishes a marker");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned shelf_audio_rebuilds,tf_probe_attempts,shelf_media_changes;
static bool insert_card,tf_stream_active,usb_transfer_active,test_standby;
static bool test_display_standby;
bool cb_display_is_standby_locked(void){return test_display_standby;}
bool cb_spi_card_recover(void){tf_probe_attempts++;split_shelf_volumes=insert_card;return insert_card;}
bool cb_media_prepare_tf_locked(void){return split_shelf_volumes;}
bool cb_media_tf_stream_active_locked(void){return tf_stream_active;}
bool cb_card_audio_tf_needs_rebuild_locked(void){return false;}
void cb_card_audio_tf_rebuild_locked(void){shelf_audio_rebuilds++;}
unsigned cb_card_reserved_locked(void){return 0;}
bool cb_usb_tf_books_active(void){return usb_transfer_active;}
bool cb_nearby_active(void){return false;}
void cb_raw_upload_media_changed_locked(void){}
bool cb_pm_standby_pending(void){return test_standby;}
bool cb_network_media_try_lock(void){return true;}
void cb_network_media_unlock(bool changed){shelf_media_changes+=changed;}
static void check_hot_shelf_before_import(void){
 extern bool host_fs_contended;
 cb_lock=(void *)1;cb_fs_lock=(void *)2;cb_hw_lock=(void *)3;
 cb_safe=true;
 cb_books_init_locked();
 assert(count==1&&!cb_media_ready(CB_MEDIA_TF));
 cb_display_requested=-1;
 cJSON *root=cJSON_Parse("{\"manifest\":{\"bookId\":\"hot-cached-book\","
   "\"version\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"pages\":[{}]}}");
 assert(root);
 const char *marker="books/capacity-tf-hot.book";
 write_manifest(marker,root);cJSON_Delete(root);
 assert(tf_recovery_step()&&!tf_probe_attempts);
 const unsigned background_retries[]={5000,5000,10000,20000,30000};
 for(unsigned i=0;i<sizeof(background_retries)/sizeof(*background_retries);i++){
  host_time+=background_retries[i]-1;
  assert(tf_recovery_step()&&tf_probe_attempts==i);
  host_time++;
  assert(tf_recovery_step()&&tf_probe_attempts==i+1);
 }
 mode=1;cb_selected=CB_READING;
 host_time+=4999;
 assert(tf_recovery_step()&&tf_probe_attempts==5);
 mode=0;host_time++;
 assert(tf_recovery_step()&&tf_probe_attempts==5); /* Leaving the shelf preserves idle backoff. */
 mode=1;
 assert(tf_recovery_step()&&tf_probe_attempts==6);
 host_time+=5000;
 insert_card=true;
 cb_rec_pressed=true;assert(tf_recovery_step()&&tf_probe_attempts==6);cb_rec_pressed=false;
 host_fs_contended=true;assert(tf_recovery_step()&&tf_probe_attempts==6);host_fs_contended=false;
 assert(!tf_recovery_step()); /* Mount succeeded, but saved books have yet to load. */
 assert(cb_media_ready(CB_MEDIA_TF)&&tf_probe_attempts==7&&shelf_audio_rebuilds==1&&shelf_media_changes==1&&count==1);
 /* Even if the display retains its ink, this cosmetic request cannot veto
    the catalog work it is reporting. */
 assert(shelf_catalog_loading&&cb_display_requested==CB_READING&&!cb_books_foreground_pending());
 uint8_t frame[CB_FRAME_BYTES];cb_page_t page;char revision[CB_REVISION];
 assert(cb_books_frame_locked(frame,&page,revision)&&!strcmp(page.id,"reading_shelf_loading"));
 cb_books_shown_locked(&page,revision);
 assert(!shown_shelf_valid);
 cb_rec_pressed=true;assert(!tf_recovery_step()&&count==1);cb_rec_pressed=false;
 host_fs_contended=true;assert(!tf_recovery_step()&&count==1);host_fs_contended=false;
 assert(tf_recovery_step());
 assert(!shelf_catalog_loading&&count==2&&shelf[1].media==CB_MEDIA_TF&&!strcmp(shelf[1].id,"hot-cached-book")&&
        cb_display_requested==CB_READING);
 assert(cb_books_key("right",false)&&!shelf_repaint_queued&&cb_books_foreground_pending());
 assert(cb_media_remove_locked(CB_MEDIA_TF,marker));
 puts("PASS V3 shelf probes every 5s while eligible, preserves idle backoff, and publishes installed books before font/import work");
}

static void open_tf_book_from_shelf(uint8_t *frame,cb_page_t *page,char revision[CB_REVISION]){
 extern bool host_fs_contended;extern unsigned host_fs_waits;
 mode=1;selected=1;cb_selected=CB_READING;cb_display_requested=-1;
 assert(cb_books_frame_locked(frame,page,revision));cb_books_shown_locked(page,revision);
 const unsigned waits=host_fs_waits;
 host_fs_contended=true;
 assert(cb_books_key("action",false)&&mode==2&&cb_display_requested==CB_READING);
 assert(host_fs_contended&&host_fs_waits==waits&&text_page_count==shelf[1].pages);
 host_fs_contended=false;cb_display_requested=-1;
}
static void check_tf_page_text_recovery(void){
 extern const char *test_sharp_recovery_text;
 const char *marker="books/capacity-tf-repair-text.book";
 const char *book_id="tf_page_recovery";
 const char *excerpt="\xe5\x8e\x9f\xe6\x96\x87";
 const char *version="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
 char *payload=NULL,frame_sha[65],text_sha[65],image[96],sidecar[96];
 cb_lock=(void *)1;cb_fs_lock=(void *)2;
 split_shelf_volumes=true;inserted=true;
 const char *bitmap="original page asset";
 hash(bitmap,strlen(bitmap),frame_sha);
 snprintf(image,sizeof(image),"books/%s.ctz",frame_sha);
 assert(cb_media_write_locked(CB_MEDIA_TF,image,0,bitmap,strlen(bitmap),true));
 cJSON *root=cJSON_Parse("{\"inboxName\":\"recovery.txt\",\"manifest\":{\"chapterStarts\":[0],\"tocPages\":[],\"pages\":[{\"kind\":\"text\",\"chapter\":0,\"chapterId\":\"chapter\",\"startOffset\":0,\"endOffset\":2}]}}");
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest"),*pages=cJSON_GetObjectItemCaseSensitive(edition,"pages");
 cJSON *spec=cJSON_GetArrayItem(pages,0);
 cJSON_AddStringToObject(edition,"bookId",book_id);
 cJSON_AddStringToObject(edition,"version",version);
 cJSON_AddStringToObject(spec,"sourceRevision",version);
 cJSON_AddStringToObject(spec,"sha256",frame_sha);
 cJSON_AddNumberToObject(spec,"bytes",strlen(bitmap));
 cJSON *j=cJSON_Parse("{\"schema\":1,\"chapterId\":\"chapter\",\"startOffset\":0,\"endOffset\":2}");
 cJSON_AddStringToObject(j,"bookId",book_id);
 cJSON_AddStringToObject(j,"frameSha256",frame_sha);
 cJSON_AddStringToObject(j,"sourceRevision",version);
 cJSON_AddStringToObject(j,"excerpt",excerpt);
 payload=cJSON_PrintUnformatted(j);cJSON_Delete(j);assert(payload);
 hash(payload,strlen(payload),text_sha);
 cJSON *text=cJSON_AddObjectToObject(spec,"text");
 cJSON_AddNumberToObject(text,"schema",1);
 cJSON_AddStringToObject(text,"sha256",text_sha);
 cJSON_AddNumberToObject(text,"bytes",strlen(payload));
 snprintf(sidecar,sizeof(sidecar),"books/%s.txt",text_sha);
 assert(cb_media_write_locked(CB_MEDIA_TF,sidecar,0,payload,strlen(payload),true));
 free(payload);
 write_manifest(marker,root);cJSON_Delete(root);
 mode=0;cb_books_init_locked();
 assert(count==2&&shelf[1].local_import);
 uint8_t frame[CB_FRAME_BYTES];cb_page_t page={0};char revision[CB_REVISION];
 open_tf_book_from_shelf(frame,&page,revision);
 file(image)->data[0]^=1;
 test_sharp_recovery_text=excerpt;
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==0&&!strcmp(page.thread_id,book_id));
 assert(!strcmp(revision,version)&&!strcmp(reader_stage,"page_text_recovered")&&frame[124*66+4]==0);
 cb_books_shown_locked(&page,revision);
 assert(cb_reading_valid(shown_reading)&&!strcmp(shown_reading->excerpt,excerpt));
 assert(cb_media_remove_locked(CB_MEDIA_TF,image));
 assert(cb_books_frame_locked(frame,&page,revision)&&!strcmp(reader_stage,"page_text_recovered"));
 file(sidecar)->data[0]^=1;
 assert(!cb_books_frame_locked(frame,&page,revision)&&!strcmp(reader_error,"page_unavailable"));
 test_sharp_recovery_text=NULL;
 puts("PASS V3 renders the exact TF page with a damaged or missing image only when the text sidecar verifies");
}
static void check_tf_recovery_reader_retry(void){
 extern bool host_fs_contended;
 const char *marker="books/capacity-tf-recover.book";
 const char *replacement="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
 prepare();
 write_manifest(marker,assignment);
 const cJSON *edition=cJSON_GetObjectItemCaseSensitive(assignment,"manifest");
 char asset[160];snprintf(asset,sizeof(asset),"books/%s.ctz",str(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(edition,"pages"),0),"sha256"));
 assert(cb_media_write_locked(CB_MEDIA_TF,asset,0,compressed,compressed_size,true));
 mode=0;cb_books_init_locked();
 assert(count==2&&shelf[1].media==CB_MEDIA_TF);
 uint8_t frame[CB_FRAME_BYTES];cb_page_t page;char revision[CB_REVISION];
 open_tf_book_from_shelf(frame,&page,revision);
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1);
 cb_books_shown_locked(&page,revision);
 assert(cb_books_key("right",false));

 /* Neither transient failure nor rapid page input can veto its own remount. */
 split_shelf_volumes=false;inserted=false;
 assert(!cb_books_frame_locked(frame,&page,revision)&&reader_failed);
 cb_books_error_frame(frame,&page,revision);cb_books_shown_locked(&page,revision);
 inserted=true;host_time+=5000;
 unsigned probes=tf_probe_attempts;
 assert(cb_display_requested==CB_READING&&cb_books_foreground_pending());
 cb_display_busy=true;assert(tf_recovery_step()&&tf_probe_attempts==probes);cb_display_busy=false;
 cb_rec_pressed=true;assert(tf_recovery_step()&&tf_probe_attempts==probes);cb_rec_pressed=false;
 test_standby=true;assert(tf_recovery_step()&&tf_probe_attempts==probes);test_standby=false;
 usb_transfer_active=true;assert(tf_recovery_step()&&tf_probe_attempts==probes);usb_transfer_active=false;
 tf_stream_active=true;assert(tf_recovery_step()&&tf_probe_attempts==probes);tf_stream_active=false;
 host_fs_contended=true;assert(tf_recovery_step()&&tf_probe_attempts==probes);host_fs_contended=false;
 assert(!tf_recovery_step()&&tf_probe_attempts==probes+1&&cb_media_ready(CB_MEDIA_TF));

 /* The old failed frame does not count as shown. Remount retries the exact page. */
 cb_display_requested=-1;
 assert(tf_recovery_step()&&cb_display_requested==CB_READING&&reader_failed);
 cb_display_requested=-1;
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==2&&!reader_failed);
 assert(!strcmp(page.thread_id,str(assignment,"bookId"))&&!strcmp(revision,str(assignment,"version")));
 cb_books_shown_locked(&page,revision);

 /* A different version on a replacement card must not silently open. */
 split_shelf_volumes=false;inserted=false;
 assert(!cb_books_frame_locked(frame,&page,revision)&&reader_failed);
 cb_books_error_frame(frame,&page,revision);cb_books_shown_locked(&page,revision);
 inserted=true;
 cJSON_ReplaceItemInObjectCaseSensitive(assignment,"version",cJSON_CreateString(replacement));
 cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetObjectItemCaseSensitive(assignment,"manifest"),"version",cJSON_CreateString(replacement));
 write_manifest(marker,assignment);
 host_time+=5000;
 assert(!tf_recovery_step()&&tf_probe_attempts==probes+2);
 assert(tf_recovery_step()&&cb_display_requested==-1&&reader_failed&&!strcmp(shelf[selected].version,replacement));
 assert(cb_media_remove_locked(CB_MEDIA_TF,marker));
 cJSON_Delete(assignment);assignment=NULL;
 puts("PASS V3 TF fault: blocked reader permits safe remount, verified edition reopens the pending page, changed edition stays unshown");
}
static void check_tf_position_small_directory(void){
 prepare();
 const char *id="tf_saved_bookmark",*version=str(assignment,"version");
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(assignment,"manifest");
 cJSON_ReplaceItemInObjectCaseSensitive(edition,"bookId",cJSON_CreateString(id));
 cJSON_ReplaceItemInObjectCaseSensitive(assignment,"initialPage",cJSON_CreateNumber(0));
 write_manifest("books/capacity-tf-bookmark.book",assignment);
 char asset[160];snprintf(asset,sizeof(asset),"books/%s.ctz",str(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(edition,"pages"),0),"sha256"));
 assert(cb_media_write_locked(CB_MEDIA_TF,asset,0,compressed,compressed_size,true));
 position_t old={.sequence=3,.page=1};strcpy(old.version,version);
 assert(!mbedtls_sha256((const uint8_t *)&old,offsetof(position_t,hash),old.hash,0));
 const char *flat="books/tf_saved_bookmark.pos1";
 assert(cb_media_write_locked(CB_MEDIA_TF,flat,0,&old,sizeof(old),true));
 position_t corrupt=old;corrupt.sequence=6;corrupt.page=2;
 assert(cb_media_write_locked(CB_MEDIA_TF,"books/tf_saved_bookmark.pos0",0,&corrupt,sizeof(corrupt),true));

 unsigned legacy_opens=tf_legacy_position_opens;
 mode=0;cb_books_init_locked();
 assert(count==2&&shelf[1].legacy_position_pending&&shelf[1].resume_page==0&&tf_legacy_position_opens==legacy_opens);
 uint8_t frame[CB_FRAME_BYTES];cb_page_t page;char revision[CB_REVISION];
 open_tf_book_from_shelf(frame,&page,revision);
 assert(tf_legacy_position_opens==legacy_opens);
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1&&!shelf[1].legacy_position_pending);
 assert(tf_legacy_position_opens==legacy_opens+2&&shelf[1].position_sequence==3&&!shelf[1].position_in_current_journal);
 cb_books_shown_locked(&page,revision);
 const char *modern="books/positions/tf_saved_bookmark.pos0";
 cut=0;save_position_after_idle();cut=-1;
 assert(bookmark_due&&shelf[1].position_sequence==3&&!file(modern));
 save_position_after_idle();assert(bookmark_due); /* Failed writes back off. */
 host_time+=5000;save_position_after_idle();
 assert(!bookmark_due&&file(modern)&&shelf[1].position_sequence==4&&shelf[1].position_in_current_journal);
 assert(file(flat)&&!memcmp(file(flat)->data,&old,sizeof(old)));

 mode=0;cb_books_init_locked();
 assert(shelf[1].resume_page==1&&!shelf[1].legacy_position_pending&&tf_legacy_position_opens==legacy_opens+2);
 open_tf_book_from_shelf(frame,&page,revision);
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1);
 cb_books_shown_locked(&page,revision);
 cut=0;save_position_after_idle();cut=-1;
 assert(!bookmark_due&&shelf[1].position_sequence==4); /* The verified current page needs no rewrite. */

 assert(cb_books_key("right",false));cb_display_requested=-1;
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==2&&tf_legacy_position_opens==legacy_opens+2);
 cb_books_shown_locked(&page,revision);
 save_position_after_idle();
 const char *next="books/positions/tf_saved_bookmark.pos1";
 assert(!bookmark_due&&file(next)&&shelf[1].position_sequence==5);
 mode=0;cb_books_init_locked();
 assert(shelf[1].resume_page==2&&!shelf[1].legacy_position_pending&&tf_legacy_position_opens==legacy_opens+2);

 /* Simulate a fresh open on a card with only the old location. A relative
    turn received during the lazy lookup must still target the next page. */
 assert(cb_media_remove_locked(CB_MEDIA_TF,modern));
 assert(cb_media_remove_locked(CB_MEDIA_TF,next));
 memset(&last_reading,0,sizeof(last_reading));cb_books_init_locked();
 open_tf_book_from_shelf(frame,&page,revision);
 turn_during_legacy_position=true;
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1&&text_requested_page==2);
 assert(prepared_target_generation!=atomic_load(&reading_target_generation)&&cb_display_requested==CB_READING);
 cb_display_requested=-1;
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==2&&tf_legacy_position_opens==legacy_opens+4);
 cJSON_Delete(assignment);assignment=NULL;
 puts("PASS V3 TF bookmark: catalog skips flat lookups, selected edition resumes once, writes small journal and preserves queued turns");
}

static void confirm_reader_frame(uint8_t *frame,cb_page_t *page,char revision[CB_REVISION]){
 cb_display_requested=-1;
 assert(cb_books_frame_locked(frame,page,revision));
 cb_books_shown_locked(page,revision);
}

static void reset_bookmark_reader(void){
 mode=0;count=0;selected=0;bookmark_due=false;recent_book[0]=shown_id[0]=shown_version[0]=0;
 memset(&last_reading,0,sizeof(last_reading));cb_books_hidden_locked();
 cb_selected=CB_BUILTIN_HOME;cb_display_requested=-1;
}

static void check_bookmark_switch_without_idle(void){
 static uint8_t frame[CB_FRAME_BYTES];
 cb_page_t page={0};char revision[CB_REVISION];
 const char *id="tf_saved_bookmark";
 /* Reuse the three-page fixture after retiring both of its old journals. */
 assert(cb_media_remove_locked(CB_MEDIA_TF,"books/tf_saved_bookmark.pos0"));
 assert(cb_media_remove_locked(CB_MEDIA_TF,"books/tf_saved_bookmark.pos1"));
 assert(cb_media_remove_locked(CB_MEDIA_TF,"books/positions/tf_saved_bookmark.pos0"));
 assert(cb_media_remove_locked(CB_MEDIA_TF,"books/positions/tf_saved_bookmark.pos1"));
 reset_bookmark_reader();
 cb_books_init_locked();
 assert(count==2&&shelf[0].builtin&&!strcmp(shelf[1].id,id));
 assert(cb_books_key("read-tab",false)&&mode==1);
 if(!selected)assert(cb_books_key("right",false));
 confirm_reader_frame(frame,&page,revision);
 assert(cb_books_key("action",false)&&mode==2);
 confirm_reader_frame(frame,&page,revision);
 assert(!strcmp(page.thread_id,id)&&page.detail==0);
 assert(cb_books_key("right",false));
 confirm_reader_frame(frame,&page,revision);
 assert(page.detail==1);

 /* Leaving while the next page is only queued keeps the page on glass.
    Opening the other title must not replace that pending bookmark. */
 assert(cb_books_key("right",false));
 assert(cb_books_key("back",false)&&mode==1);
 assert(cb_books_key("left",false));
 confirm_reader_frame(frame,&page,revision);
 assert(cb_books_key("action",false)&&mode==2);
 confirm_reader_frame(frame,&page,revision);
 assert(!strcmp(page.thread_id,"continue_novel")&&page.detail==0);
 assert(cb_books_key("right",false)&&cb_books_key("right",false));
 confirm_reader_frame(frame,&page,revision);
 assert(page.detail==2);

 assert(cb_books_key("back",false)&&mode==1);
 assert(cb_books_key("right",false));
 confirm_reader_frame(frame,&page,revision);
 assert(cb_books_key("action",false)&&mode==2);
 confirm_reader_frame(frame,&page,revision);
 assert(!strcmp(page.thread_id,id)&&page.detail==1);
 save_position_after_idle();

 /* Cold boot can publish the built-in book before the TF catalog mounts. */
 reset_bookmark_reader();
 tf_mount_delayed=true;
 cb_books_init_locked();
 assert(count==1&&shelf[0].resume_page==2);
 tf_mount_delayed=false;
 cb_books_init_locked();
 assert(count==2&&shelf[1].resume_page==1);
 open_tf_book_from_shelf(frame,&page,revision);
 confirm_reader_frame(frame,&page,revision);
 assert(!strcmp(page.thread_id,id)&&page.detail==1);
 puts("PASS V3 quick title switching saves only shown pages and restores them when the TF card mounts after reboot");
}
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
static bool footer_ink(const uint8_t *frame,unsigned x,unsigned y){
 return !(frame[y*66+x/8]&(0x80u>>(x%8)));
}
static void check_reading_footer(void){
 static uint8_t frame[CB_FRAME_BYTES],label[32*58];
 memset(frame,0xff,sizeof(frame));memset(label,0xff,sizeof(label));
 for(unsigned y=0;y<20;y++)for(unsigned x=0;x<400;x+=24)label[y*58+x/8]=0;
 reading_footer_bitmap(frame,label,58,false);
 reading_footer_bitmap(frame,label,58,true);
 for(unsigned y=READER_FOOTER_LABEL_Y;y<792;y++)
  for(unsigned x=READER_FOOTER_LEFT+READER_FOOTER_LABEL_WIDTH;
      x<READER_FOOTER_RIGHT-READER_FOOTER_LABEL_WIDTH;x++)assert(!footer_ink(frame,x,y));
 assert(footer_ink(frame,READER_FOOTER_LEFT,READER_FOOTER_LABEL_Y));
 assert(footer_ink(frame,READER_FOOTER_RIGHT-READER_FOOTER_LABEL_WIDTH,READER_FOOTER_LABEL_Y));
 assert(!footer_ink(frame,READER_FOOTER_LEFT-1,769)&&!footer_ink(frame,READER_FOOTER_RIGHT,769));
 const book_t demo={.pages=70,.builtin=true};
 reading_progress(frame,&demo,34,"Long verified chapter title",2);
 assert(!strcmp(footer_text,"35 / 70"));
 assert(footer_ink(frame,READER_FOOTER_LEFT+129,READER_FOOTER_PROGRESS_Y-1));
 assert(!footer_ink(frame,READER_FOOTER_LEFT+130,READER_FOOTER_PROGRESS_Y-1));
 assert(footer_ink(frame,READER_FOOTER_LEFT+259,READER_FOOTER_PROGRESS_Y));
 assert(!footer_ink(frame,READER_FOOTER_LEFT+260,READER_FOOTER_PROGRESS_Y));
 puts("PASS V3 reader footer uses a short progress track and three bounded label columns");
}
static void check_cached_reading_heading(void){
 static uint8_t frame[CB_FRAME_BYTES];
 prepare();
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(assignment,"manifest");
 cJSON *pages=cJSON_GetObjectItemCaseSensitive(edition,"pages");
 cJSON *cover=cJSON_GetArrayItem(pages,0);
 cJSON_AddStringToObject(cover,"kind","cover");
 cJSON_AddStringToObject(cJSON_GetArrayItem(pages,1),"kind","text");
 book_t *book=&shelf[0];
 *book=(book_t){.media=CB_MEDIA_INTERNAL,.pages=3,.page=1};
 strcpy(book->file,"books/reader-heading-fixture.book");
 strcpy(book->id,str(edition,"bookId"));strcpy(book->version,str(edition,"version"));
 char path[160];snprintf(path,sizeof(path),"books/%s.ctz",str(cover,"sha256"));
 assert(cb_media_write_locked(book->media,path,0,compressed,compressed_size,true));
 count=1;selected=0;mode=2;text_page_count=0;
 cb_page_t page={0};char revision[CB_REVISION];
 write_manifest(book->file,assignment);
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1);
 for(unsigned i=104*66;i<162*66;i++)assert(frame[i]==255);
 assert(!memcmp(frame+162*66,wire+8+162*66,(700-162)*66));

 cJSON_AddBoolToObject(edition,"legacyImageOnly",true);
 write_manifest(book->file,assignment);
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1);
 assert(!memcmp(frame,wire+8,700*66));

 cJSON_DeleteItemFromObjectCaseSensitive(edition,"legacyImageOnly");
 cJSON_ReplaceItemInObjectCaseSensitive(cover,"kind",cJSON_CreateString("text"));
 book->media=CB_MEDIA_TF;book->local_import=true;
 write_manifest(book->file,assignment);
 indexed_shelf_entry=UINT32_MAX;
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1);
 assert(!memcmp(frame,wire+8,700*66));
 clear_local_page_index(&active_local_pages);indexed_shelf_entry=UINT32_MAX;
 cJSON_Delete(assignment);assignment=NULL;
 mode=0;
 puts("PASS V3 cached reading removes a known running heading and preserves remote body, native TF body and legacy image pixels");
}
static void check_reading_note_mark(void){
 static uint8_t original[CB_FRAME_BYTES],frame[CB_FRAME_BYTES];
 cb_page_t page={0};char revision[CB_REVISION];
 shelf[0]=(book_t){.builtin=true,.pages=CB_SAMPLE_PAGES,.id="mark-fixture"};
 memset(shelf[0].version,'a',64);
 count=1;selected=0;mode=2;text_page_count=0;inserted=true;
 assert(cb_books_frame_locked(original,&page,revision)&&page.detail==0&&!prepared_notes);
 cb_record_extra_t note={0};
 strcpy(note.book_id,page.thread_id);strcpy(note.book_version,revision);
 cb_books_note_saved(&(cb_record_t){.id="page-mark-fixture"},&note);
 for(unsigned fullscreen=0;fullscreen<=1;fullscreen++){
  reader_fullscreen=fullscreen;
  assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==0&&prepared_notes==1);
  assert((original[108*66+1]&0xf0)==0xf0&&frame[108*66+1]==0);
  assert(frame[131*66+1]==(original[131*66+1]&0x0f));
  assert(frame[132*66+1]==original[132*66+1]);
 }
 shelf[0].page=1;
 assert(paint_sample(original,1));
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==1&&!prepared_notes);
 assert(frame[108*66+1]==original[108*66+1]);
 reader_fullscreen=false;mode=0;
 puts("PASS V3 exact local page annotation marker is visible in normal and full screen");
}
static void check_reading_tab_during_page(void){
 static uint8_t frame[CB_FRAME_BYTES];
 cb_page_t page={0};char revision[CB_REVISION];
 cb_lock=(void *)1;cb_fs_lock=(void *)2;
 shelf[0]=(book_t){.builtin=true,.pages=CB_SAMPLE_PAGES,.id="continue_novel"};
 strcpy(shelf[0].version,CB_SAMPLE_VERSION);
 count=1;selected=0;mode=2;cb_selected=CB_READING;cb_bundle.count=0;
 text_page_count=CB_SAMPLE_PAGES;text_requested_page=0;cb_display_requested=-1;
 cb_books_hidden_locked();
 cb_display_busy=true;
 cb_key("left",true);
 assert(mode==2&&cb_selected==CB_READING&&!reading_visible);
 cb_display_busy=false;
 assert(cb_books_frame_locked(frame,&page,revision)&&page.detail==0);
 cb_books_shown_locked(&page,revision);
 assert(last_reading.book_page==0&&reading_visible);

 cb_display_busy=true;
 cb_key("right",false);cb_key("right",false);
 assert(text_requested_page==2&&cb_books_user_page_pending_locked());
 cb_key("left",true);
 assert(mode==0&&cb_selected==CB_BUILTIN_OC&&cb_display_requested==CB_BUILTIN_OC);
 assert(!reading_visible&&!cb_books_reading_text()&&!cb_books_user_page_pending_locked());
 assert(last_reading.book_page==0);
 cb_display_busy=false;
 puts("PASS V3 reader uses latest tab intent during a pending turn and keeps the last confirmed book position");

 cb_bundle.count=2;strcpy(cb_bundle.home_id,"home");
 cb_bundle.pages[0]=(cb_page_t){.id="home",.page=CB_HOME,.detail=-1};
 cb_bundle.pages[1]=(cb_page_t){.id="cloud-cached-sparks",.page=CB_INSPIRATION,.detail=-1};
 mode=1;cb_selected=CB_READING;test_primary_sparks=true;
 cb_key("right",true);
 assert(mode==0&&cb_selected==CB_LOCAL_SPARK_LIST&&cb_display_requested==CB_LOCAL_SPARK_LIST);
 mode=1;cb_selected=CB_READING;test_primary_sparks=false;
 cb_key("right",true);
 assert(mode==0&&cb_selected==1&&cb_display_requested==1);
 cb_bundle.count=0;cb_bundle.home_id[0]=0;cb_selected=CB_BUILTIN_HOME;cb_display_requested=-1;
 puts("PASS Reading exits into local Sparks before requesting cached Sparks, with an offline cached fallback");
}
static void check_sharp_atlas_publication(void){
 extern unsigned test_sharp_fonts_ready;
 cb_page_t page={.detail=38,.organization_version=1};
 const char *revision="verified-edition";
 strcpy(page.id,"book_poetry_38");strcpy(page.thread_id,"poetry");
 strcpy(prepared_id,page.id);strcpy(prepared_version,revision);
 mode=2;cb_selected=CB_READING;cb_display_requested=-1;
 prepared_target_generation=atomic_load(&reading_target_generation);
 prepared_target_selection=atomic_load(&selected);
 prepared_sharp_awaiting=2;prepared_sharp=0;
 cb_books_shown_locked(&page,revision);
 assert(shown_sharp_awaiting==2&&cb_display_requested==-1);
 test_sharp_fonts_ready=1;cb_books_sharp_atlas_published();
 assert(cb_display_requested==-1);
 test_sharp_fonts_ready=3;test_display_standby=true;cb_books_sharp_atlas_published();
 assert(cb_display_requested==-1&&shown_sharp_awaiting==2);
 test_display_standby=false;cb_rec_pressed=true;cb_books_sharp_atlas_published();
 assert(cb_display_requested==-1&&shown_sharp_awaiting==2);
 cb_rec_pressed=false;cb_books_sharp_atlas_published();
 assert(cb_display_requested==CB_READING&&!shown_sharp_awaiting&&last_reading.book_page==38);
 atomic_store(&last_reader_input,0);
 assert(!cb_books_foreground_pending());
 user_page_target=1;assert(cb_books_foreground_pending());user_page_target=0;
 cb_display_requested=-1;cb_books_sharp_atlas_published();assert(cb_display_requested==-1);

 /* A publication during the panel update is picked up by the shown receipt. */
 cb_display_busy=true;cb_books_sharp_atlas_published();assert(cb_display_requested==-1);
 cb_books_shown_locked(&page,revision);
 assert(cb_display_requested==CB_READING&&!shown_sharp_awaiting);cb_display_busy=false;
 cb_display_requested=-1;test_sharp_fonts_ready=0;cb_books_shown_locked(&page,revision);
 atomic_fetch_add(&reading_target_generation,1);
 test_sharp_fonts_ready=3;cb_books_sharp_atlas_published();assert(cb_display_requested==-1);
 test_sharp_fonts_ready=0;mode=0;cb_books_hidden_locked();bookmark_due=false;
 puts("PASS V3 verified font re-renders only the same visible reading target once; standby and REC keep their screen");
}

static void check_shelf_cover(void){
 cb_lock=(void *)1;cb_fs_lock=(void *)2;
 for(unsigned i=0;i<400;i++){free(files[i].data);files[i]=(file_t){0};}
 cJSON_Delete(assignment);prepare();inserted=true;
 const char *path="books/cover.book";
 cJSON *edition=cJSON_GetObjectItemCaseSensitive(assignment,"manifest");
 uint8_t cover[64*6],encoded[513],frame[CB_FRAME_BYTES],baseline[CB_FRAME_BYTES];
 for(unsigned i=0;i<sizeof(cover);i++)cover[i]=(uint8_t)(i*31);
 size_t length;
 assert(!mbedtls_base64_encode(encoded,sizeof(encoded),&length,cover,sizeof(cover))&&length==512);
 encoded[length]=0;
 for(unsigned scenario=0;scenario<4;scenario++){
  cJSON_DeleteItemFromObjectCaseSensitive(edition,"shelfCover");
  if(scenario==1||scenario==2){
   if(scenario==2)encoded[0]='!';
   cJSON_AddStringToObject(edition,"shelfCover",(const char *)encoded);
  }else if(scenario==3)cJSON_AddStringToObject(edition,"shelfCover","AAAA");
  write_manifest(path,assignment);cb_books_init_locked();
  book_t *book=capacity_book(str(edition,"bookId"));assert(book);
  unsigned index=(unsigned)(book-shelf);
  assert(shelf_titles[index].has_cover==(scenario==1));
  memset(frame,0xff,sizeof(frame));shelf_row(frame,index,220,true);
  if(scenario==0)memcpy(baseline,frame,sizeof(frame));
  if(scenario==1){
   for(unsigned row=0;row<64;row++)assert(!memcmp(frame+(230+row)*66+4,cover+row*6,6));
   for(unsigned row=0;row<32;row++)assert(!memcmp(frame+(230+row)*66+12,baseline+(230+row)*66+4,50));
  }
  if(scenario>1)assert(!memcmp(baseline,frame,sizeof(frame)));
 }
 puts("PASS V3 exact 48x64 bookshelf cover from verified marker; missing, corrupt and wrong-size covers restore the original row");
}
static void check_home_recent_book(void){
 extern bool host_fs_contended;
 extern unsigned host_fs_waits;
 cb_lock=(void *)1;
 cb_fs_lock=(void *)2;
 for(unsigned i=0;i<400;i++){free(files[i].data);files[i]=(file_t){0};}
 inserted=true;
 split_shelf_volumes=false;
 host_fs_contended=false;
 mode=0;
 count=0;
 selected=0;
 recent_book[0]=0;
 memset(&last_reading,0,sizeof(last_reading));
 cb_bundle.count=0;
 cb_selected=CB_BUILTIN_HOME;
 cb_display_requested=-1;
 cb_display_busy=false;
 cb_books_init_locked();

 uint8_t frame[CB_FRAME_BYTES];
 cb_page_t page;
 char id[CB_ID],version[CB_REVISION];
 char replacement[65];
 memset(replacement,'c',64);
 replacement[64]=0;
 test_books_home_shown=true;
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
 assert(!cb_books_home_frame_locked(frame,TEST_HOME_BOOK_TOP,id,version)&&!id[0]&&!version[0]);
 xSemaphoreGive(cb_fs_lock);
 assert(cb_books_home_open(id,version)&&mode==1&&cb_selected==CB_READING);

 /* Establish and persist a real painted bookmark, then restore from media. */
 assert(cb_books_key("back",false)&&mode==0);
 mode=2;
 cb_selected=CB_READING;
 cb_display_requested=-1;
 text_requested_page=4;
 text_page_count=CB_SAMPLE_PAGES;
 assert(cb_books_frame_locked(frame,&page,version)&&page.detail==4);
 cb_books_shown_locked(&page,version);
 save_position_after_idle();
 assert(!bookmark_due&&file("books/recent"));
 mode=0;
 count=0;
 recent_book[0]=0;
 memset(&last_reading,0,sizeof(last_reading));
 cb_books_hidden_locked();
 cb_selected=CB_BUILTIN_HOME;
 cb_books_init_locked();

 memset(frame,0xff,sizeof(frame));
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
 assert(cb_books_home_frame_locked(frame,TEST_HOME_BOOK_TOP,id,version));
 xSemaphoreGive(cb_fs_lock);
 assert(!strcmp(id,"continue_novel")&&!strcmp(version,CB_SAMPLE_VERSION));
 assert(!strcmp(home_book_fraction,"5 / 36"));
 assert(!home_book_author[0]);
 for(unsigned row=0;row<32;row++)
  assert(!memcmp(frame+(TEST_HOME_BOOK_TOP+row)*66+5,cb_reading_shelf_titles[0]+row*28,28));
 assert(frame[(TEST_HOME_BOOK_TOP+85)*66+5]==0);
 assert(frame[(TEST_HOME_BOOK_TOP+85)*66+15]==0xff);
 assert(frame[(TEST_HOME_BOOK_TOP+86)*66+15]==0);
 assert(!cb_books_home_open(id,replacement)&&mode==0);

 /* The key uses the painted bookmark without waiting for TF/FS or a newer page request. */
 shelf[0].resume_page=8;
 const unsigned waits=host_fs_waits;
 host_fs_contended=true;
 cb_display_busy=true; /* A repaint of the same already confirmed Home. */
 assert(cb_books_home_open(id,version)&&mode==2&&text_requested_page==4);
 assert(host_fs_waits==waits&&host_fs_contended);
 cb_display_busy=false;
 host_fs_contended=false;
 assert(cb_books_frame_locked(frame,&page,version)&&page.detail==4);

 /* Removal of a TF-backed title invalidates an already painted choice. */
 mode=0;
 cb_selected=CB_BUILTIN_HOME;
 cb_display_requested=-1;
 memset(&last_reading,0,sizeof(last_reading));
 cJSON_Delete(assignment);
 prepare();
 write_capacity_book(23,true,7,"Exact Author");
 split_shelf_volumes=true;
 cb_books_init_locked();
 const book_t *tf=capacity_book("capacity_23");
 assert(tf&&tf->media==CB_MEDIA_TF);
 strcpy(last_reading.book_id,tf->id);
 strcpy(last_reading.book_version,tf->version);
 last_reading.book_page=1;
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
 assert(cb_books_home_frame_locked(frame,TEST_HOME_BOOK_TOP,id,version)&&!strcmp(id,tf->id));
 xSemaphoreGive(cb_fs_lock);
 assert(!strcmp(home_book_author,"Exact Author"));
 split_shelf_volumes=false;
 assert(!cb_books_home_open(id,version)&&mode==0&&cb_selected==CB_BUILTIN_HOME);
 test_books_home_shown=false;
 puts("PASS V3 Home shows exact recent book author, restores its bookmark, and rejects unavailable editions");
}
#endif
int main(int argc,char **argv){
 check_local_page_lookup();
#ifdef CB_BOARD_V3_NON_TOUCH
 if(argc==2&&!strcmp(argv[1],"marker-open")){
  check_hot_shelf_before_import();
  check_tf_recovery_reader_retry();
  check_tf_position_small_directory();
  check_bookmark_switch_without_idle();
  check_sharp_atlas_publication();
  check_reading_footer();
  check_cached_reading_heading();
  check_reading_note_mark();
  check_reading_tab_during_page();
  check_home_recent_book();
  check_shelf_cover();
  return 0;
 }
 if(argc==2&&!strcmp(argv[1],"home-book")){check_home_recent_book();return 0;}
 if(argc==2&&!strcmp(argv[1],"page-text-recovery")){check_tf_page_text_recovery();return 0;}
#endif
 check_legacy_shelf_fallback();
 if(argc>1)real_sidecar_fixture(argv[1]);
 uint8_t novel_frame[CB_FRAME_BYTES];char novel_hash[65];
 for(unsigned i=0;i<CB_SAMPLE_PAGES;i++){assert(paint_sample(novel_frame,i));hash(novel_frame,sizeof(novel_frame),novel_hash);assert(!strcmp(novel_hash,novel_frame_sha[i]));}
 puts("PASS all 36 novel pages: production glyph decode and placement exactly match reference pixels");
 home_gesture();
 cb_lock=(void *)1;cb_fs_lock=(void *)2;
 atomic_store(&reader_keys_waiting,1);
 host_time+=5000;
 assert(cb_books_foreground_pending());
 atomic_store(&reader_keys_waiting,0);
 cb_display_requested=CB_READING;
 assert(cb_books_foreground_pending());
 cb_display_requested=-1;
 assert(!cb_books_foreground_pending());
 puts("PASS reader foreground admission protects waiting keys and queued frames beyond the debounce grace period");
 strcpy(cb_hardware_id,"board");prepare();
 /* Exercise the transport selector used by network.c. Never send a private
    upload to a LAN receiver if the paired cloud has become unavailable. */
 assert(cb_book_route(CB_BOOK_CLOUD,true,true)==CB_BOOK_CLOUD);
 assert(cb_book_route(CB_BOOK_CLOUD,false,true)==CB_BOOK_UNBOUND);
 assert(cb_book_route(CB_BOOK_LAN,true,true)==CB_BOOK_LAN);
 assert(cb_book_route(CB_BOOK_LAN,true,false)==CB_BOOK_UNBOUND);
 cloud_available=true;cb_host_workflow=false;assigned_source=CB_BOOK_LAN;
 advance();assert(catalog_calls[CB_BOOK_CLOUD]==1&&!catalog_calls[CB_BOOK_LAN]);
 cJSON_ReplaceItemInObject(assignment,"storage",cJSON_CreateString("tf"));advance();
 assert(catalog_calls[CB_BOOK_LAN]==1&&!download&&!strcmp(transfer_error,"storage_unavailable"));
 /* LAN's independent retry and the cloud's earlier 404 must not affect the
    rest of a valid cloud install after the endpoint is deployed. */
 assigned_source=CB_BOOK_CLOUD;lan_available=false;host_time+=3600000;
 /* A transmission pinned to an absent card cannot consume any internal
    storage. A book whose future pages/sidecars cannot fit never starts. */
 cJSON_ReplaceItemInObject(assignment,"storage",cJSON_CreateString("tf"));advance();
 assert(!download&&!chunk_requests&&!strcmp(transfer_error,"storage_unavailable"));
 cJSON_ReplaceItemInObject(assignment,"storage",cJSON_CreateString("internal"));
 cJSON *test_pages=cJSON_GetObjectItem(cJSON_GetObjectItem(assignment,"manifest"),"pages");
 cJSON *future=cJSON_GetArrayItem(test_pages,2),*future_text=cJSON_AddObjectToObject(future,"text");
 cJSON_AddNumberToObject(future_text,"schema",1);cJSON_AddNumberToObject(future_text,"bytes",16000);
 cJSON_AddStringToObject(future_text,"sha256","bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
 /* The unique frame and edition marker fit, but the required text does not. */
 room=262144+8192+4096+4096+13*4096;
 advance();assert(!download&&!chunk_requests&&!strcmp(transfer_error,"storage_full"));
 cJSON_DeleteItemFromObject(future,"text");
 advance();assert(chunk_requests==1&&count==0);
 room=100000000;
 puts("PASS no-TF internal admission: explicit device volume, whole-edition block budget, text and identical frame reuse, no partial write on rejection");
 /* Simulated restart retains only the completed 24000-byte chunk. */
 cJSON_Delete(download);download=NULL;last_poll=0;advance();assert(last_chunk==1&&count==0);
 fail_progress=true;for(unsigned i=0;i<5&&count==0;i++){advance();}
 assert(count==2&&chunk_requests==3);unsigned reports=verified_reports;fail_progress=false;advance();assert(verified_reports==reports+1&&chunk_requests==3);puts("PASS reading: interrupted download resumes at checked chunk, only complete edition appears, duplicate pages reuse SHA");
 assert(shelf[1].source==CB_BOOK_CLOUD);
 puts("PASS cloud-first dual catalogs: independent LAN 404/retry, pinned manifest/chunks/progress and persisted cloud marker without legacy workflow");
 imported_title_cards();
 cb_bundle.count=1;cb_bundle.pages[0]=(cb_page_t){.page=CB_HOME};strcpy(cb_bundle.pages[0].thread_id,"home-owned-original");cb_selected=0;assert(cb_books_key("books",false)&&mode==1&&cb_selected==CB_READING);assert(cb_books_key("back",false)&&mode==0);cb_bundle.count=0;
 cb_selected=CB_BUILTIN_HOME;assert(!cb_books_key("action",false)&&!mode);assert(cb_books_key("books",false)&&mode==1);assert(cb_books_key("action",false)&&mode==2);
 assert(shelf[0].page==1); /* mapped initial page before a local bookmark exists */
 shelf[0].page=2;uint8_t frame[CB_FRAME_BYTES];cb_page_t page={0};char revision[CB_REVISION];assert(cb_books_frame_locked(frame,&page,revision)&&!memcmp(frame,wire+8,700*66));
 for(unsigned x=32;x<496;x++)assert(!(frame[790*66+x/8]&(0x80u>>(x%8)))); /* final page = full-book progress */
 cb_books_shown_locked(&page,revision);assert(bookmark_due);save_position();assert(bookmark_due);
 save_position_after_idle();assert(!bookmark_due);count=0;selected=0;cb_books_init_locked();assert(count==2&&shelf[0].builtin&&shelf[1].page==2);selected=1;
 cb_record_t page_note={.id="note-one"};
 memset(page_note.owner,'a',64);
 cb_record_extra_t annotation_page={.book_page=2};
 strcpy(annotation_page.book_id,shelf[1].id);strcpy(annotation_page.book_version,shelf[1].version);
 char tally_path[81],other_page_path[81];
 assert(notes_path(tally_path,page_note.owner,annotation_page.book_id,annotation_page.book_version,2));
 assert(notes_path(other_page_path,page_note.owner,annotation_page.book_id,annotation_page.book_version,1));
 cb_books_note_saved(&page_note,&annotation_page);cb_books_note_saved(&page_note,&annotation_page);
 assert(note_count(tally_path)==1&&!note_count(other_page_path));
 strcpy(page_note.id,"note-two");cb_books_note_saved(&page_note,&annotation_page);
 strcpy(page_note.id,"note-one");cb_books_note_saved(&page_note,&annotation_page);
 assert(note_count(tally_path)==2);
 fail_progress=true;advance();assert(progress_due);fail_progress=false;advance();assert(!progress_due);puts("PASS reading: actual compressed frame verification, persisted position and failed position report retried");
 cb_books_suspend();cb_record_extra_t extra={0};cb_books_context_locked(&extra);assert(extra.book_page==2&&!strcmp(extra.book_id,str(assignment,"bookId")));assert(cb_books_key("back",false)&&mode==2);
 cb_books_suspend();assert(!cb_books_key("right",true)&&mode==0&&return_reading);assert(cb_books_key("back",false)&&mode==2&&!return_reading);
 puts("PASS reading capture then long column navigation preserves Back to the original reader");
 assert(cb_books_key("left",false));assert(cb_books_frame_locked(frame,&page,revision));cb_books_shown_locked(&page,revision);cut=1;save_position_after_idle();assert(bookmark_due);cut=-1;count=0;cb_books_init_locked();selected=1;assert(shelf[1].page==2);save_position_after_idle();count=0;cb_books_init_locked();selected=1;assert(shelf[1].page==1);puts("PASS reading: recording retains book context, Back restores reading, failed bookmark write preserves prior slot");
 shelf[1].page=2;mode=0;cb_selected=CB_BUILTIN_HOME;
 assert(cb_books_key("read-tab",false)&&mode==1&&selected==1);
 assert(cb_books_key("action",false)&&mode==2&&shelf[selected].page==1);
 puts("PASS shelf Action reopens the last confirmed position, even with an unshown page request");
 reading_sidecars();
 char path[160];const char *sha=str(cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(assignment,"manifest"),"pages"),0),"sha256");snprintf(path,sizeof(path),"books/%s.ctz",sha);file(path)->data[0]^=1;assert(!cb_books_frame_locked(frame,&page,revision));room=0;count=0;cb_books_init_locked();selected=1;assert(count==2);puts("PASS reading: corrupt frame rejected without exposing an unchecked replacement");
 cb_books_error_frame(frame,&page,revision);assert(!strcmp(page.id,"reading_error")&&page.detail==-1);
 cb_books_key("back",false);assert(mode==1);assert(cb_books_frame_locked(frame,&page,revision)&&!strncmp(page.id,"shelf_",6));
 assert(cb_books_key("right",false));assert(shelf[selected].builtin);
 assert(cb_books_frame_locked(frame,&page,revision));
 puts("PASS bad book shows independent error and remains escapable to shelf and bundled story");
 // Built-in story survives absent storage and cannot report itself to a receiver.
 inserted=false;count=0;cb_books_init_locked();assert(count==1&&shelf[0].builtin);selected=0;mode=2;
 unsigned posts=progress_calls;
 for(unsigned i=0;i<CB_SAMPLE_PAGES;i++){shelf[0].page=i;assert(cb_books_frame_locked(frame,&page,revision));assert(!strcmp(revision,CB_SAMPLE_VERSION));assert(page.detail==(int)i);
#ifdef CB_BOARD_V3_NON_TOUCH
  if(i==1)assert(!strcmp(footer_text,"2 / 36"));
#else
  if(i==1)assert(!strcmp(footer_text,"2 / 36   5%"));
#endif
  if(i==1&&getenv("CB_BOOK_PREVIEW")){FILE *f=fopen(getenv("CB_BOOK_PREVIEW"),"wb");assert(f);fprintf(f,"P5\n528 792\n255\n");for(unsigned k=0;k<528*792;k++)fputc(frame[k/8]&(0x80u>>(k%8))?255:0,f);fclose(f);}}
 cb_books_shown_locked(&page,revision);save_position_after_idle();assert(progress_calls==posts);
 cb_books_suspend();assert(cb_books_key("back",false)&&mode==2);assert(cb_books_key("action",false)&&mode==4);assert(cb_books_key("action",false)&&mode==4);assert(cb_books_frame_locked(frame,&page,revision));cb_books_shown_locked(&page,revision);assert(cb_books_key("action",false)&&mode==3);assert(cb_books_frame_locked(frame,&page,revision));
 puts("PASS bundled original novel: 36 complete offline pages, TOC, record/Back, no receiver upload, no card needed");

 // Every action is tied to the selection and SAS that really reached the screen.
 mode=4;menu_choice=1;menu_shown=UINT32_MAX;assert(cb_books_key("action",false)&&annotation_starts==0);
 assert(cb_books_frame_locked(frame,&page,revision));cb_books_shown_locked(&page,revision);assert(cb_books_key("action",false)&&annotation_starts==1&&cb_record_latched);
 assert(!strcmp(annotation_capture.book_id,"continue_novel"));cb_record_extra_t annotation={0};cb_books_context_locked(&annotation);assert(!annotation.book_id[0]&&!annotation_requested);
 nearby_ui_role(false);nearby_ui_role(true);assert(nearby_confirmation_mask==3);
 puts("PASS both physical UI roles reach peer selection and their own shown-generation confirmation; Back cancels into reading menu");
 extern bool host_fs_contended;extern unsigned host_fs_waits;
 mode=0;return_reading=false;reading_visible=false;cb_bundle.count=0;cb_selected=-1;waking=true;host_fs_contended=true;
 assert(!cb_books_key("right",true)&&!cb_books_key("left",true)&&!cb_books_key("action",false)&&host_fs_contended&&host_fs_waits==0);
 cb_books_suspend();assert(!cb_books_key("right",true)&&!capture_suspended&&host_fs_contended&&host_fs_waits==0);
 puts("PASS ordinary record navigation bypasses unrelated FS contention; explicit books entry still waits safely");
 cb_key("action",false);assert(mode==0);
 cb_key("left",true);assert(mode==1&&cb_selected==CB_READING&&host_fs_waits==1);
 cb_key("right",true);assert(mode==0&&cb_selected==CB_BUILTIN_INSPIRATION);
 cb_key("left",true);assert(mode==1&&cb_selected==CB_READING);
 cb_key("action",false);assert(mode==2);
 cb_key("left",true);assert(mode==2&&cb_selected==CB_READING);
 assert(cb_books_frame_locked(frame,&page,revision));cb_books_shown_locked(&page,revision);
 unsigned visible_page=(unsigned)page.detail;
 cb_key("left",true);assert(mode==0&&cb_selected==CB_BUILTIN_OC&&!reading_visible);
 cb_key("right",true);assert(mode==1&&cb_selected==CB_READING);
 cb_key("action",false);assert(mode==2&&shelf[selected].page==visible_page);
 cb_key("back",false);assert(mode==1);cb_key("back",false);assert(mode==0&&cb_selected==CB_BUILTIN_HOME);
 puts("PASS Reading is a peer; Home Action remains separate, shelf and shown body can switch columns, and reopening preserves the page");
 unsigned calls_before=tools_calls;cb_key_remote("action",false);assert(mode==0&&tools_calls==calls_before);
 tools_active=true;cb_key_remote("action",false);assert(mode==0&&tools_calls==calls_before);cb_key("action",false);assert(tools_calls==calls_before+1&&mode==0);tools_active=false;
 cb_audio_unsaved=true;cb_key_remote("action",false);assert(mode==0);cb_audio_unsaved=false;
 puts("PASS remote navigation never becomes physical controller input, including a lease starting after queue admission");
 mode=2;selected=0;shelf[0].page=0;cb_selected=CB_READING;cb_display_requested=-1;
 assert(cb_books_frame_locked(frame,&page,revision));cb_books_shown_locked(&page,revision);
 const unsigned shown=cb_books_gesture_page();assert(shown);
 assert(!cb_books_gesture_turn(shown,-1)&&!gesture_activity);
 mode=1;assert(!cb_books_gesture_turn(shown,1)&&!cb_books_gesture_page()&&selected==0);
 mode=2;shake_allowed=false;assert(!cb_books_gesture_turn(shown,1)&&!cb_books_gesture_page());
 shake_allowed=true;cb_display_requested=CB_READING;
 assert(!cb_books_gesture_turn(shown,1)&&!cb_books_gesture_page());
 cb_display_requested=-1;assert(cb_books_gesture_turn(shown,1)&&shelf[0].page==1&&gesture_activity==1);
 assert(!cb_books_gesture_turn(shown,1)&&cb_display_requested==CB_READING);
 assert(cb_books_frame_locked(frame,&page,revision));cb_books_shown_locked(&page,revision);cb_display_requested=-1;
 assert(cb_books_gesture_page()!=shown&&!cb_books_gesture_turn(shown,1)&&shelf[0].page==1);
 puts("PASS shake advances only the confirmed book page and cannot enter shelf or fall through to keys");
 check_expanded_shelf_capacity();
 cJSON_Delete(assignment);for(unsigned i=0;i<400;i++)free(files[i].data);return 0;
}

void cb_tools_exit(void){}
void cb_pm_cover(void){}
void cb_display_standby(void){}
bool cb_display_is_standby(void){return false;}

void cb_panel_cancel(void){}
bool cb_panel_active(void){return false;}
void cb_panel_input_status_locked(cJSON *out){(void)out;}
bool cb_panel_key(const char *key,bool held,bool remote){(void)key;(void)held;(void)remote;return false;}
void cb_panel_handoff(const cb_page_t *page,const char *rev){(void)page;(void)rev;}

bool cb_live_choice_key(const char *key,bool held){(void)key;(void)held;return false;}
bool cb_live_preview_key(const char *key,bool held){(void)key;(void)held;return false;}

bool cb_record_ui_completion_locked(const cb_page_t *p,const char *r){(void)p;(void)r;return false;}

bool cb_display_home_shown_locked(void){
#ifdef CB_BOARD_V3_NON_TOUCH
 return test_books_home_shown&&!cb_display_busy&&cb_display_requested==-1;
#else
 return false;
#endif
}
/* Reading has no updater; OTA dispatch is covered by its own fixture. */
bool cb_ota_key(const char *key,bool held,bool remote){(void)key;(void)held;(void)remote;return false;}
int cb_display_local_home_focus_locked(int direction){(void)direction;return -1;}

#ifdef CB_BOARD_V3_NON_TOUCH
#include "nvs.h"

/* This suite owns storage and navigation; the real panel suite covers the UI. */
void cb_live_prepare_sparks(void){}
void cb_panel_focus_open(void){}
bool cb_display_explore_shown_locked(void){return false;}
bool cb_display_kanshan_retained_locked(void){return false;}
bool cb_display_kanshan_shown_locked(void){return false;}
void cb_network_kanshan_open_locked(const char *thread){(void)thread;}
bool cb_record_ui_zhihu_current_locked(const char *question){(void)question;return false;}
unsigned cb_zhihu_explore_snapshot_count(void){return 0;}
const char *cb_zhihu_explore_snapshot_id(unsigned row){(void)row;return "";}

/* The reader fixture has no cloud Explore pin store. */
int nvs_open(const char *name,int mode,nvs_handle_t *handle){
 (void)name;(void)mode;(void)handle;
 return ESP_ERR_NVS_NOT_FOUND;
}
int nvs_get_blob(nvs_handle_t handle,const char *key,void *out,size_t *size){
 (void)handle;(void)key;(void)out;(void)size;
 return ESP_FAIL;
}
int nvs_set_blob(nvs_handle_t handle,const char *key,const void *input,size_t size){
 (void)handle;(void)key;(void)input;(void)size;
 return ESP_FAIL;
}
int nvs_commit(nvs_handle_t handle){(void)handle;return ESP_FAIL;}
void nvs_close(nvs_handle_t handle){(void)handle;}

bool cb_record_ui_reading_continue_locked(void){return false;}
bool cb_record_ui_reading_wait_locked(void){return false;}
const char *cb_record_ui_reading_available_locked(void){return NULL;}
bool cb_record_ui_reading_preview_locked(const char *id){(void)id;return false;}
void cb_record_ui_reading_review_shown_locked(const cb_record_ui_t *drawn,bool split,bool text_shown){(void)drawn;(void)split;(void)text_shown;}
bool cb_display_update_back_locked(void){return false;}
bool cb_haptic_sampling(void){return false;}
bool cb_display_home_navigation_locked(void){return false;}
bool cb_display_retained_home_locked(void){return false;}
bool cb_display_default_home_navigation_locked(void){return test_books_home_shown;}
bool cb_display_home_move_locked(int direction){(void)direction;return false;}
bool cb_display_home_choice_locked(cb_home_choice_t *choice){(void)choice;return false;}
void cb_display_home_reset_locked(void){}
char cb_local_spark_selection[CB_ID];
void cb_local_spark_home_open(const char *id){(void)id;}
bool cb_local_spark_list_target_locked(int index){
 return index==CB_BUILTIN_INSPIRATION||(index>=0&&(unsigned)index<cb_bundle.count&&
   cb_bundle.pages[index].page==CB_INSPIRATION&&cb_bundle.pages[index].detail<0);
}
bool cb_local_spark_select_primary_locked(int index,const char owner[65]){
 (void)owner;
 if(!test_primary_sparks||!cb_local_spark_list_target_locked(index))return false;
 cb_selected=cb_display_requested=CB_LOCAL_SPARK_LIST;return true;
}
bool cb_display_top_key_activity(void){return false;}
bool cb_display_key_activity(void){return false;}
bool cb_local_spark_navigate(const char *key,bool held){(void)key;(void)held;return false;}
#endif
