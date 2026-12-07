#include "books.h"
#include "raw_books.h"
#include "cloud_ui.h"
#include "reader_typography.h"
#include "esp_heap_caps.h"
#include "capture_routing.h"
#include "nearby.h"
#include "nearby_media.h"
#include "media.h"
#include "../cmake/tf-disk-status.h"
#include "shared_spi.h"
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
#include "card_audio.h"
#include "usb_tf_books.h"
#endif
#include "record_ui.h"
#include "connection_feedback.h"
#include "power_control.h"
#include "power_idle.h"
#include "device_settings.h"
#include "device_tools.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "device_panel.h"
#include "display_landscape.h"
#include "local_spark_view.h"
#endif
#include <reading.generated.h>
#include <reading_context_notice.generated.h>
#include "sample_book.generated.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"
#include "book_decoder.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#ifdef CB_BOARD_V3_NON_TOUCH
#include <sys/stat.h>
#endif
#include "freertos/task.h"

typedef struct {
 char id[81],version[65],file[160];cb_media_t media;cb_book_source_t source;
 uint64_t generation;unsigned page,resume_page,pages,position_sequence;bool builtin,local_import;
#ifdef CB_BOARD_V3_NON_TOUCH
 bool legacy_position_pending,position_in_current_journal;
#endif
} book_t;
typedef struct {uint8_t bitmap[CB_NEARBY_TITLE_BYTES];char ascii[30];bool checked_bitmap;
#ifdef CB_BOARD_V3_NON_TOUCH
 char local_title[96],author[96];bool native_attempted;
 uint8_t cover[64*6];bool has_cover;
#endif
} shelf_title_t;
enum { CB_BOOK_LEGACY_CAPACITY=8, CB_BOOK_EXPANDED_CAPACITY=32 };
typedef struct {
 book_t books[CB_BOOK_EXPANDED_CAPACITY+1];
 shelf_title_t titles[CB_BOOK_EXPANDED_CAPACITY+1];
} expanded_shelf_t;
static shelf_title_t *shelf_titles;
static uint8_t *shelf_strip;
static char strip_revision[CB_REVISION];
static unsigned strip_layout;
#ifdef CB_BOARD_V3_NON_TOUCH
const uint8_t *cb_books_workspace_tabs_locked(uint8_t *scratch){
#else
static const uint8_t *cb_books_workspace_tabs_locked(uint8_t *scratch){
#endif
 if(!cb_has_sections(&cb_bundle)||!cb_bundle.revision[0])return NULL;
 if(shelf_strip&&strip_layout==cb_bundle.version&&!strcmp(strip_revision,cb_bundle.revision))return shelf_strip;
 if(!scratch)return NULL;
 cb_page_kind_t first=(cb_page_kind_t)(cb_bundle.version&15u);
 for(unsigned i=0;first&&i<cb_bundle.count;i++){
  if(cb_bundle.pages[i].page!=first||cb_bundle.pages[i].detail>=0)continue;
  if(!cb_frame_read((int)i,scratch))break;
  if(!shelf_strip)shelf_strip=heap_caps_malloc(56*66,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if(!shelf_strip)break;
  memcpy(shelf_strip,scratch+98*66,56*66);
  strcpy(strip_revision,cb_bundle.revision);strip_layout=cb_bundle.version;return shelf_strip;
 }
 return NULL;
}
static char recent_book[CB_ID];
static book_t legacy_shelf[CB_BOOK_LEGACY_CAPACITY+1];
static book_t *shelf=legacy_shelf;
static unsigned shelf_capacity=CB_BOOK_LEGACY_CAPACITY;
static bool shelf_storage_initialized;
static unsigned count,chapter;static atomic_uint selected;
static atomic_int mode; /* 0 records, 1 shelf, 2 text, 3 TOC, 4 menu, 5 info, 6 nearby */
#ifdef CB_BOARD_V3_NON_TOUCH
static atomic_uint shelf_generation;
static atomic_uint reading_target_generation;
static unsigned user_page_target;
#ifdef CB_TF_DMA_RESERVE
/* Protected by cb_fs_lock, including publication by the display worker. */
static struct {
 unsigned target,selection,attempts;
 uint64_t due_ms;
} tf_reader_retry;
#endif
static unsigned sharp_redraw_target;
static bool sharp_redraw_queued;
static unsigned prepared_target_generation,prepared_catalog_generation,prepared_target_selection;
static unsigned shown_target_generation,shown_target_selection;
static bool reading_split_shown;
static uint8_t *cached_shelf_frame;
static cb_page_t cached_shelf_page;
static char cached_shelf_revision[CB_REVISION];
typedef struct {
 unsigned generation,selection,layout;
 unsigned pages,start_page;
 char bundle_revision[CB_REVISION];
} shelf_view_t;
/* cb_lock protects published shelf navigation and rendered/physical receipts.
   The files, catalog entries and titles remain under cb_fs_lock. */
static unsigned shelf_navigation_count,shelf_movement;
static unsigned text_requested_page,text_page_count;
static struct {
 char id[CB_ID],version[65];
 unsigned generation,index,page,pages;
 cb_media_t media;
} home_recent;
static shelf_view_t cached_shelf_view,prepared_shelf_view,shown_shelf_view;
static bool cached_shelf_valid,shown_shelf_valid,shelf_refresh_pending,shelf_repaint_queued;
static atomic_bool shelf_catalog_loading;
#endif
static unsigned menu_choice,menu_shown=UINT32_MAX,nearby_cursor,nearby_cursor_shown=UINT32_MAX;
static char menu_review_id[CB_ID];
#ifdef CB_BOARD_V3_NON_TOUCH
enum { READER_IMMERSIVE_DELAY_MS=8000, READER_INPUT_SETTLE_MS=400 };
static atomic_bool reader_fullscreen;
static uint64_t reader_immersive_at; /* cb_lock */
bool cb_books_chrome_drawing;
#endif
static uint32_t nearby_shown_generation;
static atomic_bool annotation_requested,nearby_rescan;
static const char *nearby_ui_error="";
static bool return_reading;static atomic_bool capture_suspended;static atomic_bool bookmark_due;static atomic_bool progress_due;static book_t position_report;static unsigned position_page;
static char shown_id[CB_ID],shown_version[CB_REVISION];
static cb_record_extra_t last_reading;
static cb_frozen_reading_t *prepared_reading,*shown_reading;
static char prepared_id[CB_ID],prepared_version[CB_REVISION];
static const char *reader_error="",*reader_stage="idle",*last_action_result="none";
static size_t reader_input,reader_output;
static uint64_t last_action_ms;
static atomic_uint last_reader_input;
static atomic_uint reader_keys_waiting;
bool cb_books_foreground_pending(void){
 unsigned last=atomic_load(&last_reader_input);
 if(cb_display_busy||atomic_load(&reader_keys_waiting)||(last&&(unsigned)cb_now()-last<800))return true;
 if(xSemaphoreTake(cb_lock,0)!=pdTRUE)return true;
 bool pending=cb_display_requested==CB_READING;
#ifdef CB_BOARD_V3_NON_TOUCH
 /* A font-only repaint held by standby must not pause the font scanner. */
 if(sharp_redraw_queued&&pending&&mode==2&&!user_page_target&&
    sharp_redraw_target==atomic_load(&reading_target_generation))pending=false;
 else sharp_redraw_queued=false;
 /* A progress-only shelf repaint may wait behind retained ink as well. */
 if(pending&&shelf_repaint_queued&&mode==1)pending=false;
#endif
 xSemaphoreGive(cb_lock);
 return pending;
}
static unsigned shown_sequence,prepared_notes,shown_notes;
static bool reader_failed,reading_visible,last_anchor_valid;
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned prepared_sharp,shown_sharp;
static unsigned prepared_sharp_awaiting,shown_sharp_awaiting;
static unsigned prepared_typography,shown_typography;
static atomic_uint sharp_visible,typography_visible;
static atomic_uint key_wait_ms,page_load_ms,glyph_ms;
static atomic_uint manifest_ms,page_asset_ms,sidecar_ms;
#endif
static unsigned upload_choice_shown;
static void decode_result(const cb_book_decode_result_t *r){reader_stage=r->stage;reader_input=r->input_bytes;reader_output=r->output_bytes;}
static bool decode_page(void *out,size_t expected,const void *in,size_t n){
 cb_book_decode_result_t r;bool ok=cb_book_decode(out,expected,in,n,&r);decode_result(&r);return ok;
}
static bool paint_sample(uint8_t *frame,unsigned index){
 if(index>=CB_SAMPLE_PAGES)return false;
 size_t n=cb_sample_command_sizes[index];if(!n||n%7||n>8192)return false;
 uint8_t *commands=malloc(n);if(!commands)return false;
 bool ok=decode_page(commands,n,cb_sample_pages[index],cb_sample_sizes[index]);
 memset(frame,255,CB_FRAME_BYTES);uint8_t glyph[128];unsigned last=UINT32_MAX;
 for(size_t p=0;ok&&p<n;p+=7){unsigned g=commands[p]|commands[p+1]<<8,x=commands[p+2]|commands[p+3]<<8,y=commands[p+4]|commands[p+5]<<8,scale=commands[p+6];
  if(g>=CB_GLYPH_COUNT||!scale||scale>2||x>=528||y>=792){ok=false;break;}
  if(last!=g){ok=decode_page(glyph,sizeof(glyph),cb_glyphs[g],cb_glyph_sizes[g]);last=g;}if(!ok)break;
  for(unsigned yy=0;yy<32;yy++)for(unsigned xx=0;xx<32;xx++)if(!(glyph[yy*4+xx/8]&(0x80>>(xx%8))))
   for(unsigned dy=0;dy<scale;dy++)for(unsigned dx=0;dx<scale;dx++){unsigned px=x+xx*scale+dx,py=y+yy*scale+dy;if(px<528&&py<792)frame[py*66+px/8]&=(uint8_t)~(0x80>>(px%8));}
 }
 free(commands);return ok;
}

#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned sample_coordinate(const uint8_t *command){
 return command[0]|(unsigned)command[1]<<8;
}

/* The built-in edition shares glyphs and immutable page boundaries across
 * orientations. Generated runs relocate its original commands, in order. */
bool cb_books_sample_landscape_locked(uint8_t *frame,const cb_page_t *page,
                                     const char *revision,cb_orientation_t orientation){
 if(page->detail<=0||page->detail>=CB_SAMPLE_PAGES||
    strcmp(page->thread_id,"continue_novel")||strcmp(revision,CB_SAMPLE_VERSION))return false;
 const unsigned index=(unsigned)page->detail;
 const size_t bytes=cb_sample_command_sizes[index];
 uint8_t *commands=malloc(bytes);
 if(!commands)return false;
 cb_book_decode_result_t decoded;
 bool ok=cb_book_decode(commands,bytes,cb_sample_pages[index],cb_sample_sizes[index],&decoded);
 unsigned row=20,last=UINT32_MAX;
 uint8_t glyph[128];
 size_t position=0;
 while(ok&&position<bytes&&sample_coordinate(commands+position+4)<175)position+=7;
 memset(frame,0xff,CB_FRAME_BYTES);
 for(unsigned i=cb_sample_landscape_run_offsets[index];ok&&i<cb_sample_landscape_run_offsets[index+1];i++){
  const unsigned run=cb_sample_landscape_runs[i],count=run&31;
  if(run&0x8000)row+=30;
  if(!count)continue;
  if(position+7*count>bytes||row+32>444){ok=false;break;}
  const unsigned left=(run>>5)&1023,source_x=sample_coordinate(commands+position+2);
  for(unsigned j=0;ok&&j<count;j++,position+=7){
   const uint8_t *command=commands+position;
   const unsigned id=sample_coordinate(command),x=left+sample_coordinate(command+2)-source_x;
   if(id>=CB_GLYPH_COUNT||x>=768||sample_coordinate(command+4)>=735){ok=false;break;}
   if(last!=id){
    ok=cb_book_decode(glyph,sizeof(glyph),cb_glyphs[id],cb_glyph_sizes[id],&decoded);
    last=id;
   }
   if(!ok)break;
   for(unsigned dy=0;dy<32;dy++)for(unsigned dx=0;dx<32&&x+dx<768;dx++)
    if(!(glyph[dy*4+dx/8]&(0x80u>>(dx%8))))cb_landscape_dot(frame,orientation,x+dx,row+dy);
  }
 }
 if(ok&&position<bytes&&sample_coordinate(commands+position+4)<735)ok=false;
 free(commands);
 return ok;
}
#endif

static bool paint_bitmap(uint8_t *frame,size_t frame_bytes,const unsigned char *rle,size_t bytes){
 size_t out=0;
 for(size_t i=0;i<bytes;){
  unsigned tag=rle[i++];size_t n=(tag&127)+1;
  if(n>frame_bytes-out)return false;
  if(tag&128){if(i==bytes)return false;memset(frame+out,rle[i++],n);}
  else{if(n>bytes-i)return false;memcpy(frame+out,rle+i,n);i+=n;}
  out+=n;
 }
 return out==frame_bytes;
}
static bool paint_template(uint8_t *frame,const unsigned char *rle,size_t bytes){return paint_bitmap(frame,CB_FRAME_BYTES,rle,bytes);}
static void reader_failure(const char *reason){reader_failed=true;reader_error=reason;}

static cJSON *download;static unsigned download_page,received;static uint64_t last_poll,last_progress,retry_after[3];
static cb_book_source_t next_catalog=CB_BOOK_CLOUD,download_source;
static bool download_admitted;
static unsigned assignment_cursor[3];
static const char *transfer_state="idle",*transfer_error="";
static const char *str(const cJSON *j,const char *key){const char *v=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,key));return v?v:"";}
static unsigned num(const cJSON *j,const char *key){const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,key);return cJSON_IsNumber(v)&&v->valuedouble>=0?(unsigned)v->valuedouble:0;}
static void hash(const void *data,size_t n,char out[65]){uint8_t value[32];mbedtls_sha256(data,n,value,0);for(unsigned i=0;i<32;i++)snprintf(out+2*i,3,"%02x",value[i]);}
enum { BOOK_MARKER_SHA_BYTES=64, BOOK_MARKER_MAX_BYTES=196608+BOOK_MARKER_SHA_BYTES };
#ifdef CB_BOARD_V3_NON_TOUCH
typedef struct {char *raw;size_t bytes;} marker_read_t;
static bool read_tf_marker(FILE *file,void *context){
 marker_read_t *marker=context;
 struct stat info;
 /* A path stat would repeat the long-name FAT directory walk. */
 if(fstat(fileno(file),&info)||info.st_size<=BOOK_MARKER_SHA_BYTES||info.st_size>BOOK_MARKER_MAX_BYTES)return false;
 marker->bytes=(size_t)info.st_size;
 marker->raw=malloc(marker->bytes+1);
 return marker->raw&&fread(marker->raw,1,marker->bytes,file)==marker->bytes&&fgetc(file)==EOF;
}
#endif
static char *verified_marker(const book_t *book,size_t *bytes){
 size_t n;
 char *raw;
 bool loaded;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(book->media==CB_MEDIA_TF){
  marker_read_t marker={0};
  loaded=cb_media_tf_reader_locked(book->file,read_tf_marker,&marker);
  n=marker.bytes;raw=marker.raw;
 }else
#endif
 {
  int64_t size=cb_media_size_locked(book->media,book->file);
  if(size<=BOOK_MARKER_SHA_BYTES||size>BOOK_MARKER_MAX_BYTES)return NULL;
  n=(size_t)size;
  raw=malloc(n+1);
  loaded=raw&&cb_media_read_locked(book->media,book->file,0,raw,n);
 }
 if(loaded){
  char digest[65];hash(raw+BOOK_MARKER_SHA_BYTES,n-BOOK_MARKER_SHA_BYTES,digest);
  if(!memcmp(digest,raw,BOOK_MARKER_SHA_BYTES)){
   raw[n]=0;*bytes=n;return raw;
  }
 }
 free(raw);return NULL;
}
static cJSON *manifest(const book_t *book){
 if(book->builtin)return cJSON_Parse("{\"manifest\":{\"chapterStarts\":[0],\"tocPages\":[0]}}");
 size_t n;char *raw=verified_marker(book,&n);if(!raw)return NULL;
 cJSON *j=cJSON_ParseWithLength(raw+64,n-64);
 free(raw);return j;
}
/* The TF importer writes two numeric arrays before its pages. Index only that
 * known layout. Other edition producers keep the general manifest reader. */
typedef struct {uint32_t offset,length;uint8_t sha[32];} local_page_location_t;
typedef struct {
 char digest[64];unsigned count;local_page_location_t *rows;
#ifdef CB_BOARD_V3_NON_TOUCH
 cJSON *chapter_titles;
#endif
} local_page_index_t;
static void clear_local_page_index(local_page_index_t *index){
 free(index->rows);
#ifdef CB_BOARD_V3_NON_TOUCH
 cJSON_Delete(index->chapter_titles);
#endif
 *index=(local_page_index_t){0};
}
/* Retain page offsets for the active local book only. Up to 1024 offsets per
 * entry would otherwise grow the shelf's persistent PSRAM use with book size. */
static local_page_index_t active_local_pages;
static unsigned indexed_shelf_entry=UINT32_MAX;
static const char *numeric_array_end(const char *p,const char *prefix){
 size_t n=strlen(prefix);if(strncmp(p,prefix,n))return NULL;
 p+=n;p+=strspn(p,"0123456789,");return *p==']'?p+1:NULL;
}
static const char *local_pages_start(const char *json){
 const char *p=numeric_array_end(json,"{\"manifest\":{\"chapterStarts\":[");
 if(p)p=numeric_array_end(p,",\"tocPages\":[");
 const char prefix[]=",\"pages\":[";
 return p&&!strncmp(p,prefix,sizeof(prefix)-1)?p+sizeof(prefix)-1:NULL;
}
static const char *page_object_end(const char *p){
 if(*p!='{')return NULL;
 unsigned depth=0;bool quoted=false;
 for(;*p;p++){
  if(quoted){if(*p=='\\'&&p[1])p++;else if(*p=='"')quoted=false;continue;}
  if(*p=='"')quoted=true;
  else if(*p=='{')depth++;
  else if(*p=='}'&&!--depth)return p+1;
 }
 return NULL;
}
static bool index_local_pages(local_page_index_t *index,const char *raw,const char *p,unsigned count){
 if(!p||!count||count>1024)return false;
 local_page_location_t *rows=heap_caps_calloc(count,sizeof(*rows),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!rows)return false;
 bool ok=true;
 for(unsigned i=0;i<count&&ok;i++){
  const char *end=page_object_end(p);
  ok=end&&(size_t)(end-p)<=8192&&*end==(i+1==count?']':',');
  if(ok){
   rows[i].offset=(uint32_t)(p-raw);rows[i].length=(uint32_t)(end-p);
   ok=!mbedtls_sha256((const uint8_t *)p,rows[i].length,rows[i].sha,0);p=end+1;
  }
 }
 if(!ok){free(rows);return false;}
 free(index->rows);
 index->rows=rows;index->count=count;memcpy(index->digest,raw,64);
 return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
typedef struct {
 const local_page_index_t *index;
 const local_page_location_t *row;
 char *data;
 bool changed;
} local_page_read_t;
static bool read_local_page(FILE *file,void *context){
 local_page_read_t *read=context;
 char digest[64];
 if(fread(digest,1,sizeof(digest),file)!=sizeof(digest))return false;
 read->changed=memcmp(digest,read->index->digest,sizeof(digest))!=0;
 return !read->changed&&!fseek(file,(long)read->row->offset,SEEK_SET)&&
        fread(read->data,1,read->row->length,file)==read->row->length;
}
static bool local_edition_matches(const book_t *book,const cJSON *edition){
 return !strcmp(str(edition,"bookId"),book->id)&&!strcmp(str(edition,"version"),book->version);
}
#endif
static cJSON *local_page_spec(const book_t *book,unsigned page,local_page_index_t *index){
 if(!book->local_import||page>=book->pages)return NULL;
 if(index->rows&&index->count==book->pages){
  const local_page_location_t *row=&index->rows[page];
  char *data=malloc(row->length);if(!data)return NULL;
  uint8_t sha[32];
#ifdef CB_BOARD_V3_NON_TOUCH
  local_page_read_t read={.index=index,.row=row,.data=data};
  bool ok=cb_media_tf_reader_locked(book->file,read_local_page,&read);
  bool changed=read.changed;
#else
  char digest[64];
  bool header=cb_media_read_locked(book->media,book->file,0,digest,sizeof(digest));
  bool changed=header&&memcmp(digest,index->digest,sizeof(digest));
  bool ok=header&&!changed&&cb_media_read_locked(book->media,book->file,row->offset,data,row->length);
#endif
  cJSON *spec=NULL;
  if(ok&&!mbedtls_sha256((const uint8_t *)data,row->length,sha,0)&&!memcmp(sha,row->sha,sizeof(sha)))
   spec=cJSON_ParseWithLength(data,row->length);
  free(data);
#ifdef CB_BOARD_V3_NON_TOUCH
  /* A short indexed read can fail even while the checked full marker can
     still be read. A digest or parse failure must still fail closed. */
  if(!changed&&(ok||!cb_media_ready(book->media)))return spec;
#else
  if(!changed)return spec;
#endif
 }
 size_t bytes;
 char *raw=verified_marker(book,&bytes);if(!raw)return NULL;
 cJSON *spec=NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(memchr(raw+BOOK_MARKER_SHA_BYTES,0,bytes-BOOK_MARKER_SHA_BYTES)){free(raw);return NULL;}
 if(index_local_pages(index,raw,local_pages_start(raw+BOOK_MARKER_SHA_BYTES),book->pages)){
  const local_page_location_t *row=&index->rows[page],*last=&index->rows[index->count-1];
  spec=cJSON_ParseWithLength(raw+row->offset,row->length);
  /* Keep the validated offsets. Parse the same marker's metadata after
     temporarily removing the page array contents from the scratch copy. */
  size_t first=index->rows[0].offset,end=last->offset+last->length;
  memmove(raw+first,raw+end,bytes-end+1);
  cJSON *root=cJSON_ParseWithLength(raw+BOOK_MARKER_SHA_BYTES,bytes-(end-first)-BOOK_MARKER_SHA_BYTES);
  if(!root||!local_edition_matches(book,cJSON_GetObjectItemCaseSensitive(root,"manifest"))){
   cJSON_Delete(spec);spec=NULL;
   clear_local_page_index(index);
  }else{
   cJSON_Delete(index->chapter_titles);
   index->chapter_titles=cJSON_DetachItemFromObjectCaseSensitive(
       cJSON_GetObjectItemCaseSensitive(root,"manifest"),"chapterTitles");
  }
  cJSON_Delete(root);
 }else{
  clear_local_page_index(index);
  cJSON *root=cJSON_ParseWithLength(raw+BOOK_MARKER_SHA_BYTES,bytes-BOOK_MARKER_SHA_BYTES);
  cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest");
  cJSON *pages=cJSON_GetObjectItemCaseSensitive(edition,"pages");
  if(local_edition_matches(book,edition)&&cJSON_GetArraySize(pages)==(int)book->pages){
   spec=cJSON_DetachItemFromArray(pages,(int)page);
   index->chapter_titles=cJSON_DetachItemFromObjectCaseSensitive(edition,"chapterTitles");
  }
  cJSON_Delete(root);
 }
#else
 if(index_local_pages(index,raw,local_pages_start(raw+64),book->pages)){
  const local_page_location_t *row=&index->rows[page];
  spec=cJSON_ParseWithLength(raw+row->offset,row->length);
 }
#endif
 free(raw);
 return spec;
}
/* Imported titles are checked metadata, never a decoded first-page preview.
   Keep the bitmap off the display task stack and leave the generic card intact
   when an old edition, corrupt media or allocation failure has no usable title. */
static void paint_book_title(uint8_t *frame,const book_t *book,unsigned y,unsigned clear_height){
 if(book->builtin)return;
 cJSON *root=manifest(book);const cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest");
 if(root&&!strcmp(str(edition,"bookId"),book->id)&&!strcmp(str(edition,"version"),book->version)){
  uint8_t *title=malloc(CB_NEARBY_TITLE_BYTES);cb_nearby_book_t metadata={.root=root};
  if(title&&cb_nearby_book_title_bitmap(&metadata,title,NULL)){
   for(unsigned row=0;row<clear_height;row++)memset(frame+(y+row)*66+4,0xff,58);
   for(unsigned row=0;row<32;row++)memcpy(frame+(y+row)*66+4,title+row*58,58);
  }
  free(title);
 }
 cJSON_Delete(root);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void cache_shelf_author(unsigned index,const cJSON *edition){
 if(!shelf_titles)return;
 const char *author=str(edition,"author");
 author+=strspn(author," \t\r\n");
 const size_t capacity=sizeof(shelf_titles[index].author);
 size_t bytes=strlen(author);
 if(bytes>=capacity){
  bytes=capacity-1;
  while(bytes&&((unsigned char)author[bytes]&0xc0)==0x80)bytes--;
 }
 while(bytes&&author[bytes-1]==' ')bytes--;
 if(!bytes||strcspn(author,"\r\n\t")<bytes)return;
 memcpy(shelf_titles[index].author,author,bytes);
 shelf_titles[index].author[bytes]=0;
}
#endif
static void cache_shelf_title(unsigned index,cJSON *root,const cJSON *edition){
 if(!shelf_titles)return;
 shelf_title_t *title=&shelf_titles[index];
 cb_nearby_book_t metadata={.root=root};
 title->checked_bitmap=cb_nearby_book_title_bitmap(&metadata,title->bitmap,NULL);
 title->ascii[0]=0;
#ifdef CB_BOARD_V3_NON_TOUCH
 title->native_attempted=false;title->local_title[0]=title->author[0]=0;
 const char *cover=str(edition,"shelfCover");
 size_t decoded=0;
 title->has_cover=strlen(cover)==512&&
    mbedtls_base64_decode(title->cover,sizeof(title->cover),&decoded,(const unsigned char *)cover,512)==0&&
    decoded==sizeof(title->cover);
 cache_shelf_author(index,edition);
 if(shelf[index].local_import)
  snprintf(title->local_title,sizeof(title->local_title),"%.95s",str(edition,"title"));
#endif
 if(title->checked_bitmap)return;
 const char *text=str(edition,"title");
 if(text[strspn(text," ")]==0)return;
 for(const unsigned char *c=(const unsigned char *)text;*c;c++)if(*c<32||*c>126)return;
 snprintf(title->ascii,sizeof(title->ascii),"%.29s",text);
}
typedef struct {uint32_t sequence,page;char version[65];uint8_t hash[32];} position_t;
static void position_path(const book_t *book,unsigned slot,bool legacy,char out[160]){
 const char *folder="books";
#ifdef CB_BOARD_V3_NON_TOUCH
 if(book->media==CB_MEDIA_TF&&!legacy)folder="books/positions";
#else
 (void)legacy;
#endif
 snprintf(out,160,"%s/%s.pos%u",folder,book->id,slot);
}
static bool position_valid(const position_t *p,const book_t *b){uint8_t digest[32];return p->sequence&&p->page<b->pages&&!memcmp(p->version,b->version,65)&&mbedtls_sha256((const uint8_t *)p,offsetof(position_t,hash),digest,0)==0&&!memcmp(digest,p->hash,32);}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool read_tf_position(FILE *file,void *context){
 struct stat info;
 return !fstat(fileno(file),&info)&&info.st_size==(off_t)sizeof(position_t)&&
        fread(context,1,sizeof(position_t),file)==sizeof(position_t);
}
#endif
static void position_load_slots(book_t *book,bool legacy){
 for(unsigned i=0;i<2;i++){char path[160];position_t value;position_path(book,i,legacy,path);
  bool read;
#ifdef CB_BOARD_V3_NON_TOUCH
  if(book->media==CB_MEDIA_TF)read=cb_media_tf_reader_locked(path,read_tf_position,&value);
  else
#endif
   read=cb_media_size_locked(book->media,path)==sizeof(value)&&cb_media_read_locked(book->media,path,0,&value,sizeof(value));
  if(read&&position_valid(&value,book)&&value.sequence>book->position_sequence){book->resume_page=value.page;book->position_sequence=value.sequence;}
 }
}
static void position_load(book_t *book){
 position_load_slots(book,false);book->page=book->resume_page;
#ifdef CB_BOARD_V3_NON_TOUCH
 book->position_in_current_journal=book->media==CB_MEDIA_TF&&book->position_sequence;
 book->legacy_position_pending=book->media==CB_MEDIA_TF&&!book->position_sequence;
#endif
}
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned position_relative_page(const book_t *book,unsigned from,unsigned requested){
 int page=(int)book->resume_page+(int)requested-(int)from;
 return page<0?0:(unsigned)page<book->pages?(unsigned)page:book->pages-1;
}
static unsigned position_restore_legacy(book_t *book,unsigned selection,unsigned requested){
 if(!book->legacy_position_pending||!cb_media_ready(CB_MEDIA_TF))return requested;
 unsigned from=book->resume_page;
 position_load_slots(book,true);
 if(!cb_media_ready(CB_MEDIA_TF))return requested;
 book->legacy_position_pending=false;
 if(book->resume_page==from)return requested;

 /* Keep a page already shown for this edition. For a new open, retain the
    relative side-key moves that may have arrived during the card read. */
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool shown=!strcmp(last_reading.book_id,book->id)&&!strcmp(last_reading.book_version,book->version)&&
            last_reading.book_page<book->pages;
 if(!shown){
  requested=position_relative_page(book,from,requested);
  if(mode==2&&selected==selection&&text_page_count==book->pages)
   text_requested_page=position_relative_page(book,from,text_requested_page);
 }
 xSemaphoreGive(cb_lock);
 return requested;
}
#endif
static cJSON *shelf_manifest_buffer(cb_media_t medium,char *raw,size_t bytes,int *pages){
 *pages=0;
 const char *first=medium==CB_MEDIA_TF?local_pages_start(raw+64):NULL;
 const char *p=first;
 int count=0;
 /* The shelf needs the title metadata and count. Validate each page object
    separately to keep the live allocation small, even at cold boot. */
 while(p&&*p=='{'&&count<1024){
  const char *end=page_object_end(p),*parsed=NULL;
  if(!end||(*end!=','&&*end!=']'))break;
  cJSON *page=cJSON_ParseWithLengthOpts(p,(size_t)(end-p),&parsed,0);
  bool valid=page&&parsed==end;cJSON_Delete(page);
  if(!valid)break;
  count++;
  if(*end==']'){
   memmove(raw+(first-raw),end,(size_t)(raw+bytes-end)+1);
   bytes-=(size_t)(end-first);*pages=count;break;
  }
  p=end+1;
 }
 cJSON *root=cJSON_ParseWithLength(raw+64,bytes-64);
 if(root&&!*pages)*pages=cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root,"manifest"),"pages"));
 return root;
}
static bool admit_shelf(book_t *candidate,cJSON *root,int pages){
 const cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest");
 const char *id=str(edition,"bookId"),*version=str(edition,"version");
 if(!cb_id_valid(id)||!cb_hash_valid(version)||pages<=0||pages>1024)return false;
 strcpy(candidate->id,id);strcpy(candidate->version,version);candidate->pages=(unsigned)pages;
 const char *origin=str(root,"installedFrom");
 candidate->source=!strcmp(origin,"cloud")?CB_BOOK_CLOUD:!strcmp(origin,"lan")?CB_BOOK_LAN:CB_BOOK_UNBOUND;
 candidate->local_import=candidate->media==CB_MEDIA_TF&&str(root,"inboxName")[0]&&!strncmp(id,"tf_",3);
 const cJSON *initial=cJSON_GetObjectItemCaseSensitive(root,"initialPage");
 if(cJSON_IsNumber(initial)&&initial->valuedouble>=0&&initial->valuedouble<pages&&initial->valuedouble==(unsigned)initial->valuedouble)
  candidate->page=candidate->resume_page=(unsigned)initial->valuedouble;
 const cJSON *generation=cJSON_GetObjectItemCaseSensitive(root,"generation");
 candidate->generation=cJSON_IsNumber(generation)?(uint64_t)generation->valuedouble:0;
 unsigned index=0;while(index<count&&strcmp(shelf[index].id,id))index++;
 if(index==count){if(count>shelf_capacity)return false;count++;}
 else if(shelf[index].builtin||candidate->generation<=shelf[index].generation)return false;
 position_load(candidate);shelf[index]=*candidate;cache_shelf_title(index,root,edition);
 return true;
}
static bool scan(const char *file,void *context){
 size_t n=strlen(file);if(n<6||strcmp(file+n-5,".book"))return true;
 book_t candidate={.media=*(cb_media_t *)context};snprintf(candidate.file,sizeof(candidate.file),"books/%.150s",file);
 size_t bytes;char *raw=verified_marker(&candidate,&bytes);if(!raw)return true;
 int pages;cJSON *root=shelf_manifest_buffer(candidate.media,raw,bytes,&pages);free(raw);
 if(root)admit_shelf(&candidate,root,pages);
 cJSON_Delete(root);return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void text_target_locked(const book_t *book){
 text_requested_page=book->page;
 text_page_count=book->pages;
}
static void shelf_publish_locked(unsigned selection,unsigned movement,bool same_book){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(mode==1&&shelf_movement!=movement)selection=selected;
 shelf_navigation_count=count;
 selected=count?selection%count:0;
 if(mode==2){
  book_t *book=&shelf[selected];
  if(same_book&&text_requested_page<book->pages)book->page=text_requested_page;
  if(!same_book)atomic_fetch_add(&reading_target_generation,1);
  text_target_locked(book);
 }
 xSemaphoreGive(cb_lock);
}
static bool shelf_view_current_locked(const shelf_view_t *view){
 return view->generation==atomic_load(&shelf_generation)&&view->selection==atomic_load(&selected)&&
        view->layout==cb_bundle.version&&!strcmp(view->bundle_revision,cb_bundle.revision);
}
static bool shelf_action_confirmed_locked(void){
 return shown_shelf_valid&&shelf_view_current_locked(&shown_shelf_view)&&
        !cb_display_busy&&cb_display_requested==-1;
}
cJSON *cb_books_parse_verified_local(char *raw,size_t bytes,int *pages){
 *pages=0;
 if(bytes<=64||bytes>196608+64||memchr(raw+64,0,bytes-64))return NULL;
 raw[bytes]=0;
 return shelf_manifest_buffer(CB_MEDIA_TF,raw,bytes,pages);
}
bool cb_books_add_verified_local_locked(const char *marker,const char *id,cJSON *root,int pages){
 const cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest");
 const char *version=str(edition,"version");
 if(strncmp(id,"tf_",3)||!cb_id_valid(id)||strcmp(str(edition,"bookId"),id)||!cb_hash_valid(version)||
    pages<=0||pages>1024||!str(root,"inboxName")[0])return false;
 book_t candidate={.media=CB_MEDIA_TF};
 snprintf(candidate.file,sizeof(candidate.file),"books/%s_%.16s.book",id,version);
 if(strcmp(marker,candidate.file))return false;
 for(unsigned i=0;i<count;i++)if(!strcmp(shelf[i].id,id)){
  if(!strcmp(shelf[i].version,version))cache_shelf_author(i,edition);
  return true;
 }
 atomic_fetch_add(&shelf_generation,1);
 if(!admit_shelf(&candidate,root,pages))return false;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 shelf_navigation_count=count;
 xSemaphoreGive(cb_lock);
 cb_books_shelf_changed();
 return true;
}
#endif
bool cb_books_add_local_locked(const char *marker,const char *id){
 cb_media_t medium=CB_MEDIA_TF;
 if(strncmp(marker,"books/",6))return false;
 for(unsigned i=0;i<count;i++)if(!strcmp(shelf[i].id,id))return true;
#ifdef CB_BOARD_V3_NON_TOUCH
 atomic_fetch_add(&shelf_generation,1);
#endif
 scan(marker+6,&medium);
 for(unsigned i=0;i<count;i++)if(!strcmp(shelf[i].id,id)){
#ifdef CB_BOARD_V3_NON_TOUCH
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  shelf_navigation_count=count;
  xSemaphoreGive(cb_lock);
  cb_books_shelf_changed();
#endif
  return true;
 }
 return false;
}
void cb_books_init_locked(void){
#ifdef CB_BOARD_V3_NON_TOUCH
 atomic_fetch_add(&shelf_generation,1);
#endif
 (void)cb_book_decoder_init();
 if(!prepared_reading)prepared_reading=heap_caps_calloc(1,sizeof(*prepared_reading),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!shown_reading)shown_reading=heap_caps_calloc(1,sizeof(*shown_reading),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 unsigned prior_selection;
#ifdef CB_BOARD_V3_NON_TOUCH
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 const unsigned movement=shelf_movement;
 prior_selection=selected;
 xSemaphoreGive(cb_lock);
#else
 prior_selection=selected;
#endif
 book_t prior={0};bool had=prior_selection<count;if(had)prior=shelf[prior_selection];
 if(!shelf_storage_initialized){
  expanded_shelf_t *expanded=heap_caps_calloc(1,sizeof(*expanded),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if(expanded){shelf=expanded->books;shelf_titles=expanded->titles;shelf_capacity=CB_BOOK_EXPANDED_CAPACITY;}
  shelf_storage_initialized=true;
 }
 if(!shelf_titles)shelf_titles=heap_caps_calloc(CB_BOOK_LEGACY_CAPACITY+1,sizeof(*shelf_titles),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 clear_local_page_index(&active_local_pages);
 indexed_shelf_entry=UINT32_MAX;
 unsigned restored_selection=0;
 count=0;
 book_t demo={.builtin=true,.pages=CB_SAMPLE_PAGES,.media=CB_MEDIA_INTERNAL};
 strcpy(demo.id,"continue_novel");strcpy(demo.version,CB_SAMPLE_VERSION);position_load(&demo);shelf[count++]=demo;
 for(cb_media_t media=CB_MEDIA_INTERNAL;media<=CB_MEDIA_TF;media++)if(cb_media_ready(media))cb_media_list_locked(media,"books",scan,&media);
 bool same_book=false;
 if(had)for(unsigned i=0;i<count;i++)if(!strcmp(shelf[i].id,prior.id)){
  restored_selection=i;
  same_book=!strcmp(shelf[i].version,prior.version);
  if(same_book)shelf[i].page=prior.page;
  break;
 }
 if(!recent_book[0]){
  char saved[CB_ID]={0};
  if(cb_media_size_locked(CB_MEDIA_INTERNAL,"books/recent")==sizeof(saved)&&
     cb_media_read_locked(CB_MEDIA_INTERNAL,"books/recent",0,saved,sizeof(saved))&&
     memchr(saved,0,sizeof(saved))&&cb_id_valid(saved))strcpy(recent_book,saved);
 }
 if(!had&&recent_book[0])
  for(unsigned i=0;i<count;i++)if(!strcmp(shelf[i].id,recent_book)){restored_selection=i;break;}
#ifdef CB_BOARD_V3_NON_TOUCH
 shelf_publish_locked(restored_selection,movement,same_book);
#else
 selected=restored_selection;
#endif
}
static void shelf_redraw(void){
 if(mode!=1||cb_record_active)return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool redraw=mode==1&&cb_selected==CB_READING&&!cb_record_active;
 if(redraw){
#ifdef CB_BOARD_V3_NON_TOUCH
  if(cb_display_requested==-1)shelf_repaint_queued=true;
#endif
  cb_display_requested=CB_READING;
 }
 xSemaphoreGive(cb_lock);
 if(redraw)cb_display_notify();
}
void cb_books_shelf_changed(void){
#ifdef CB_BOARD_V3_NON_TOUCH
 atomic_fetch_add(&shelf_generation,1);
#endif
 shelf_redraw();
}
#ifdef CB_BOARD_V3_NON_TOUCH
/* Old editions keep their checked title bitmap. Refresh the display copy
   when a native atlas is ready, outside the navigation path. */
static void prepare_shelf_title(void){
 static bool repaint;
 if(!shelf_titles||!cb_raw_sharp_font_ready()||cb_books_foreground_pending()||
    cb_record_active||cb_rec_pressed||cb_power_shutting_down()||xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
 if(cb_books_foreground_pending()){xSemaphoreGive(cb_fs_lock);return;}
 bool processed=false;
 for(unsigned i=0;i<count;i++){
  shelf_title_t *title=&shelf_titles[i];
  if(!title->local_title[0]||title->native_attempted)continue;
  bool changed=cb_raw_native_title_locked(title->bitmap,title->local_title);
  if(changed)title->checked_bitmap=true;
  title->native_attempted=changed||(!cb_rec_pressed&&!cb_record_active);
  processed=true;repaint|=changed;
  break;
 }
 xSemaphoreGive(cb_fs_lock);
 if(!processed&&repaint){repaint=false;cb_books_shelf_changed();}
}
#endif
static bool verified(cb_media_t medium,const char *path,unsigned bytes,const char *expected){
 if(cb_media_size_locked(medium,path)!=bytes)return false;
 uint8_t *data=malloc(bytes);if(!data)return false;char digest[65];bool ok=cb_media_read_locked(medium,path,0,data,bytes);
 if(ok){hash(data,bytes,digest);ok=!strcmp(digest,expected);}free(data);return ok;
}
/* LittleFS uses part of each data block for its CTZ index. FAT reports its
   actual allocation unit. Missing files must fit alongside the old edition. */
static uint64_t book_blocks(size_t bytes,unsigned block,bool internal){
 const unsigned payload=internal?block-16:block;
 return ((uint64_t)bytes+payload-1)/payload*block;
}
typedef struct {const char *hash;unsigned bytes;bool text;} book_asset_t;
static const char *admit_edition(const book_t *book,const cJSON *pages,unsigned total){
 const bool internal=book->media==CB_MEDIA_INTERNAL;
 if(!cb_media_ready(book->media))return "storage_unavailable";
 unsigned block=internal?4096:cb_spi_card_allocation_unit();
 if(!block)return "storage_unavailable";
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
 bool shelf_room=cb_books_can_receive_locked(book->id);
 xSemaphoreGive(cb_fs_lock);
 if(!shelf_room)return "bookshelf_full";

 char *marker=cJSON_PrintUnformatted(download);
 if(!marker)return "transfer_failed";
 size_t marker_bytes=strlen(marker)+64;
 cJSON_free(marker);
 if(marker_bytes>196608+64)return "manifest_invalid";
 uint64_t needed=book_blocks(marker_bytes,block,internal)+(internal?262144u:0u)+2u*block;
 unsigned unique=0,missing=1;
 book_asset_t *assets=calloc(total*2,sizeof(*assets));
 if(!assets)return "transfer_failed";
 const char *error=NULL;
 const cJSON *spec;
 cJSON_ArrayForEach(spec,pages){
  for(unsigned kind=0;kind<2;kind++){
   const cJSON *object=kind?cJSON_GetObjectItemCaseSensitive(spec,"text"):spec;
   if(kind&&(!object||cJSON_IsNull(object)))continue;
   double length=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(object,"bytes"));
   const char *sha=str(object,"sha256");
   if(!(length>=1&&length<=(kind?CB_READING_SIDECAR_BYTES:60000))||length!=(unsigned)length||
      !cb_hash_valid(sha)||(kind&&cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(object,"schema"))!=1)){error="manifest_invalid";break;}
   unsigned size=(unsigned)length,index=0;
   while(index<unique&&(assets[index].text!=(kind!=0)||strcmp(assets[index].hash,sha)))index++;
   if(index<unique){
    if(assets[index].bytes!=size){error="manifest_invalid";break;}
    continue;
   }
   assets[unique++]=(book_asset_t){sha,size,kind!=0};
   char path[96];snprintf(path,sizeof(path),"books/%s.%s",sha,kind?"txt":"ctz");
   xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
   if(!verified(book->media,path,size,sha)){
    uint64_t partial_blocks=0;
    if(!kind){
     snprintf(path,sizeof(path),"tmp/%s.part",sha);
     int64_t offset=cb_media_size_locked(book->media,path);
     if(offset>0&&offset<=size&&(offset==size||offset%24000==0))
      partial_blocks=book_blocks((size_t)offset,block,internal);
    }
    needed+=book_blocks(size,block,internal)-partial_blocks;
    missing++;
   }
   xSemaphoreGive(cb_fs_lock);
   if(cb_record_active||cb_power_shutting_down()){error="deferred";break;}
  }
  if(error)break;
 }
 free(assets);
 if(error)return error;
 /* Directory entries and commit bookkeeping also consume filesystem blocks. */
 needed+=book_blocks(missing*192u,block,internal);
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
 bool available=cb_media_ready(book->media);
 uint64_t free_bytes=cb_media_free_locked(book->media);
 xSemaphoreGive(cb_fs_lock);
 if(!available)return "storage_unavailable";
 return free_bytes<needed?"storage_full":NULL;
}
#ifdef CB_BOARD_V3_NON_TOUCH
typedef struct {void *data;size_t bytes;} page_text_read_t;
static bool read_page_text(FILE *file,void *context){
 const page_text_read_t *text=context;
 return fread(text->data,1,text->bytes,file)==text->bytes&&fgetc(file)==EOF;
}
#endif
static bool page_text_locked(const book_t *book,unsigned index,const cJSON *spec,cb_frozen_reading_t *out){
 if(out)memset(out,0,sizeof(*out));
 const cJSON *text=cJSON_GetObjectItemCaseSensitive(spec,"text");unsigned bytes=num(text,"bytes");const char *sha=str(text,"sha256");
 if(!out||num(text,"schema")!=1||!cb_hash_valid(sha)||!bytes||bytes>CB_READING_SIDECAR_BYTES)return false;
 char path[160];snprintf(path,sizeof(path),"books/%s.txt",sha);char *raw=malloc(bytes);
 if(!raw)return false;
 bool loaded;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(book->media==CB_MEDIA_TF){
  page_text_read_t text={.data=raw,.bytes=bytes};
  loaded=cb_media_tf_reader_locked(path,read_page_text,&text);
 }else
#endif
  loaded=cb_media_size_locked(book->media,path)==bytes&&cb_media_read_locked(book->media,path,0,raw,bytes);
 bool ok=loaded&&cb_reading_parse(raw,bytes,book->id,book->version,index,spec,out);free(raw);return ok;
}
static bool page_text_receive(const book_t *book,unsigned index,const cJSON *spec){
 const cJSON *text=cJSON_GetObjectItemCaseSensitive(spec,"text");if(!text||cJSON_IsNull(text))return true;
 unsigned bytes=num(text,"bytes");const char *sha=str(text,"sha256");if(num(text,"schema")!=1||!cb_hash_valid(sha)||!bytes||bytes>CB_READING_SIDECAR_BYTES)return false;
 cb_frozen_reading_t *value=heap_caps_malloc(sizeof(*value),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!value)return false;
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);bool ready=page_text_locked(book,index,spec,value);bool space=cb_media_free_locked(book->media)>=bytes+8192+(book->media==CB_MEDIA_INTERNAL?262144:0);xSemaphoreGive(cb_fs_lock);
 if(ready){free(value);return true;}if(!space){transfer_error=cb_media_ready(book->media)?"storage_full":"storage_unavailable";free(value);return false;}
 char url[240],path[160];snprintf(url,sizeof(url),"/v1/books/device/%s/texts/%s",cb_hardware_id,sha);snprintf(path,sizeof(path),"books/%s.txt",sha);
 int status;cJSON *reply=cb_book_request(book->source,url,NULL,24576,&status);const char *encoded=str(reply,"data");uint8_t *raw=malloc(bytes);size_t n=0;
 bool ok=status==200&&!strcmp(str(reply,"sha256"),sha)&&raw&&strlen(encoded)==4*((bytes+2)/3)&&mbedtls_base64_decode(raw,bytes,&n,(const unsigned char *)encoded,strlen(encoded))==0&&n==bytes&&cb_reading_parse(raw,n,book->id,book->version,index,spec,value);
 if(ok){xSemaphoreTake(cb_fs_lock,portMAX_DELAY);ok=cb_media_remove_locked(book->media,path)&&cb_media_atomic_locked(book->media,path,raw,n)&&page_text_locked(book,index,spec,value);xSemaphoreGive(cb_fs_lock);}
 free(raw);free(value);cJSON_Delete(reply);return ok;
}
static bool progress(const book_t *book,const char *state,unsigned bytes,unsigned page,const char *error){
 char path[160];snprintf(path,sizeof(path),"/v1/books/device/%s/progress",cb_hardware_id);cJSON *body=cJSON_CreateObject();
 cJSON_AddStringToObject(body,"bookId",book->id);cJSON_AddStringToObject(body,"version",book->version);cJSON_AddStringToObject(body,"storage",book->media==CB_MEDIA_TF?"tf":"internal");
 cJSON_AddStringToObject(body,"state",state);cJSON_AddNumberToObject(body,"receivedBytes",bytes);cJSON_AddNumberToObject(body,"page",page);cJSON_AddStringToObject(body,"error",error);
 int status;cJSON *reply=cb_book_request(book->source,path,body,4096,&status);cJSON_Delete(body);cJSON_Delete(reply);return status==200;
}
static book_t target(void){
 const cJSON *edition=cJSON_GetObjectItemCaseSensitive(download,"manifest");book_t book={.media=!strcmp(str(download,"storage"),"tf")?CB_MEDIA_TF:CB_MEDIA_INTERNAL,.source=download_source};
 snprintf(book.id,sizeof(book.id),"%s",str(edition,"bookId"));snprintf(book.version,sizeof(book.version),"%s",str(edition,"version"));
 snprintf(book.file,sizeof(book.file),"books/%s_%.16s.book",book.id,book.version);return book;
}
static void save_position_locked(bool flush){
#ifdef CB_BOARD_V3_NON_TOUCH
 static uint64_t tf_retry_at;
#else
 (void)flush;
#endif
 if(!atomic_load(&bookmark_due))return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 const unsigned sequence=shown_sequence,page=last_reading.book_page;
 book_t *book=NULL;
 for(unsigned i=0;i<count;i++)if(page<shelf[i].pages&&!strcmp(last_reading.book_id,shelf[i].id)&&
     !strcmp(last_reading.book_version,shelf[i].version)){book=&shelf[i];break;}
 xSemaphoreGive(cb_lock);
 if(!book||!cb_media_ready(book->media))return;
 bool saved=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 const bool tf=book->media==CB_MEDIA_TF;
 if(tf&&!flush&&cb_now()<tf_retry_at)return;
 saved=tf&&book->position_in_current_journal&&page==book->resume_page;
#endif
 if(!saved){
  position_t p={.sequence=book->position_sequence+1,.page=page};strcpy(p.version,book->version);mbedtls_sha256((uint8_t *)&p,offsetof(position_t,hash),p.hash,0);
  char path[160];position_path(book,p.sequence%2,false,path);position_t got;
  // Only replace the inactive journal slot; the previous checked position survives a power loss.
  saved=cb_media_remove_locked(book->media,path)&&cb_media_atomic_locked(book->media,path,&p,sizeof(p))&&cb_media_read_locked(book->media,path,0,&got,sizeof(got))&&!memcmp(&got,&p,sizeof(p));
  if(saved){book->position_sequence=p.sequence;book->resume_page=page;}
#ifdef CB_BOARD_V3_NON_TOUCH
  if(tf){
   if(saved)book->position_in_current_journal=true;
   tf_retry_at=saved?0:cb_now()+5000;
  }
#endif
 }
 if(!saved)return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(sequence==shown_sequence)bookmark_due=false;
 xSemaphoreGive(cb_lock);
 if(strcmp(recent_book,book->id)){
  char bookmark[CB_ID]={0};strcpy(bookmark,book->id);
  (void)cb_media_atomic_locked(CB_MEDIA_INTERNAL,"books/recent",bookmark,sizeof(bookmark));
  strcpy(recent_book,book->id);
 }
 if(!book->builtin){position_report=*book;position_page=page;progress_due=true;}
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_books_flush_position_locked(void){save_position_locked(true);}
#endif
static void save_position(void){
 if(cb_record_active||cb_power_shutting_down()||!atomic_load(&bookmark_due)||
    xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
 if(!cb_books_foreground_pending())save_position_locked(false);
 xSemaphoreGive(cb_fs_lock);
}
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
static bool storage_idle(bool waiting_reader){
 /* Retained PCM is owned by the writer in RAM. The hardware and filesystem
  * locks below let media recovery restore a destination for that same buffer. */
 return cb_safe&&!cb_record_active&&!cb_rec_pressed&&!cb_reconfiguring&&
        !cb_power_shutting_down()&&!cb_pm_standby_pending()&&!cb_nearby_active()&&!cb_usb_tf_books_active()&&
        !cb_display_busy&&(waiting_reader||!cb_books_foreground_pending());
}
/* Caller holds cb_fs_lock and cb_lock. */
static const book_t *active_tf_book_locked(void){
 const unsigned index=selected;
 return mode==2&&cb_selected==CB_READING&&!capture_suspended&&index<count&&shelf[index].media==CB_MEDIA_TF
        ?&shelf[index]:NULL;
}
#ifdef CB_TF_DMA_RESERVE
static void retry_tf_reader_low_memory(void){
 if(!storage_idle(false)||xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
 bool retry=false;
 if(tf_reader_retry.due_ms&&cb_now()>=tf_reader_retry.due_ms&&xSemaphoreTake(cb_lock,0)==pdTRUE){
  bool current=reader_failed&&active_tf_book_locked()&&cb_media_ready(CB_MEDIA_TF)&&
        tf_reader_retry.target==atomic_load(&reading_target_generation)&&
        tf_reader_retry.selection==atomic_load(&selected);
  retry=current&&cb_display_requested==-1&&!cb_display_busy&&!cb_rec_pressed&&!cb_record_active;
  if(!current||retry)tf_reader_retry.due_ms=0;
  if(retry)cb_display_requested=CB_READING;
  xSemaphoreGive(cb_lock);
 }
 xSemaphoreGive(cb_fs_lock);
 if(retry)cb_display_notify();
}
#endif
static bool tf_reader_waiting_locked(void){
 if(xSemaphoreTake(cb_lock,0)!=pdTRUE)return false;
 bool waiting=cb_display_requested==CB_READING&&active_tf_book_locked();
 xSemaphoreGive(cb_lock);
 return waiting;
}
static bool tf_refresh_shelf_locked(void){
 char id[sizeof(shelf[0].id)]={0},version[sizeof(shelf[0].version)];
 if(xSemaphoreTake(cb_lock,0)==pdTRUE){
  const book_t *book=reader_failed?active_tf_book_locked():NULL;
  if(book){strcpy(id,book->id);strcpy(version,book->version);}
  xSemaphoreGive(cb_lock);
 }
 cb_books_init_locked();
 if(!id[0]||!cb_media_ready(CB_MEDIA_TF)||!storage_idle(true)||xSemaphoreTake(cb_lock,0)!=pdTRUE)return false;
 const book_t *book=active_tf_book_locked();
 bool retry=book&&reader_failed&&cb_display_requested==-1&&!strcmp(book->id,id)&&!strcmp(book->version,version);
 if(retry)cb_display_requested=CB_READING;
 xSemaphoreGive(cb_lock);
 return retry;
}
static bool tf_recovery_step(void){
 enum {FIRST_RETRY_MS=5000,MAX_RETRY_MS=30000};
 static uint64_t next,next_shelf;
 static unsigned backoff=FIRST_RETRY_MS;
 static bool shelf_rescan;
 if(shelf_rescan&&storage_idle(false)&&xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
  bool retry=false;
  if(storage_idle(false)){retry=tf_refresh_shelf_locked();shelf_rescan=false;shelf_catalog_loading=false;}
  xSemaphoreGive(cb_fs_lock);
  if(!shelf_rescan){cb_books_shelf_changed();if(retry)cb_display_notify();}
 }
 uint64_t now=cb_now();
 if(!next){next=next_shelf=now+FIRST_RETRY_MS;return !shelf_rescan;}
 /* Without a card-detect signal, probe sooner while waiting on the shelf. */
 bool waiting=now<next&&(now<next_shelf||mode!=1||cb_media_ready(CB_MEDIA_TF));
 /* A queued page whose card is unhealthy needs a remount before it can load.
    Recheck the exact foreground wait while holding the filesystem lock. */
 bool reader_may_need_remount=mode==2&&!cb_media_ready(CB_MEDIA_TF);
 if(waiting||!storage_idle(reader_may_need_remount)||!cb_network_media_try_lock())return !shelf_rescan;
 bool changed=false,mounted_shelf=false;
 if(xSemaphoreTake(cb_hw_lock,0)==pdTRUE){
  if(xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
   bool mount=!cb_media_ready(CB_MEDIA_TF);
   bool rebuild=cb_card_audio_tf_needs_rebuild_locked();
   if(storage_idle(mount&&tf_reader_waiting_locked())&&!cb_card_reserved_locked()&&!cb_media_tf_stream_active_locked()){
    if(mount||rebuild){
     cb_pm_work_begin();
     bool mounted=mount&&cb_spi_card_recover()&&cb_media_prepare_tf_locked();
     if(mounted||rebuild){cb_card_audio_tf_rebuild_locked();changed=true;}
     if(mounted){
      if(download&&!strcmp(str(download,"storage"),"tf")){download_page=received=0;download_admitted=false;}
      cb_raw_upload_media_changed_locked();
      cb_raw_sharp_font_invalidate_locked();
      shelf_rescan=true;
      shelf_catalog_loading=mounted_shelf=true;
     }
     cb_pm_work_end();
     bool needs_retry=!cb_media_ready(CB_MEDIA_TF)||cb_card_audio_tf_needs_rebuild_locked();
     uint64_t completed=cb_now();
     next_shelf=completed+FIRST_RETRY_MS;
     next=needs_retry?completed+backoff:next_shelf;
     backoff=needs_retry?(backoff>MAX_RETRY_MS/2?MAX_RETRY_MS:backoff*2):FIRST_RETRY_MS;
    }else next=next_shelf=now+FIRST_RETRY_MS;
   }
   xSemaphoreGive(cb_fs_lock);
  }
  xSemaphoreGive(cb_hw_lock);
 }
 cb_network_media_unlock(changed);
 if(mounted_shelf)shelf_redraw();
 return !shelf_rescan;
}
#endif
void cb_books_local_task(void *unused){
 (void)unused;
 for(;;){
  cb_capture_routing_tick();
  if(atomic_load(&bookmark_due)&&!cb_books_foreground_pending()){cb_pm_work_begin();save_position();cb_pm_work_end();}
  /* Publish installed books before the importer can spend time on fonts. */
  bool shelf_ready=true;
#if defined(ESP_PLATFORM) && defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
  shelf_ready=tf_recovery_step();
#endif
#ifdef CB_TF_DMA_RESERVE
  if(shelf_ready)retry_tf_reader_low_memory();
#endif
  if(shelf_ready&&!cb_pm_standby())cb_raw_local_step();
#ifdef CB_BOARD_V3_NON_TOUCH
  if(!cb_pm_standby())prepare_shelf_title();
#endif
  vTaskDelay(pdMS_TO_TICKS(cb_pm_standby()?2000:500));
 }
}
static void step(void){
 if(cb_record_active||cb_power_shutting_down()||(!cb_host_workflow&&!cb_book_source_available(CB_BOOK_CLOUD)))return;
 if(atomic_exchange(&progress_due,false)){
  book_t book;unsigned page;xSemaphoreTake(cb_fs_lock,portMAX_DELAY);book=position_report;page=position_page;xSemaphoreGive(cb_fs_lock);
  if(book.local_import){
   cb_frozen_reading_t *snapshot=malloc(sizeof(*snapshot));
   if(snapshot){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool exact=shown_reading&&shown_reading->page==page&&!strcmp(shown_reading->book_id,book.id)&&!strcmp(shown_reading->book_version,book.version);
    if(exact)*snapshot=*shown_reading;
    xSemaphoreGive(cb_lock);
    if(exact&&!cb_raw_position(snapshot))progress_due=true;
    free(snapshot);
   }
  }else if(book.source!=CB_BOOK_UNBOUND&&!progress(&book,"reading",0,page,""))progress_due=true;
 }
 if(!download){
  if(cb_now()-last_poll<5000)return;
  cb_book_source_t source=next_catalog;
  for(unsigned attempt=0;attempt<2;attempt++){
   next_catalog=source==CB_BOOK_CLOUD?CB_BOOK_LAN:CB_BOOK_CLOUD;
   if(cb_book_source_available(source)&&cb_now()>=retry_after[source])break;
   if(attempt==1)return;
   source=next_catalog;
  }
  last_poll=cb_now();char path[160];
  if(source==CB_BOOK_CLOUD&&shelf_capacity>CB_BOOK_LEGACY_CAPACITY)
   snprintf(path,sizeof(path),"/v1/books/device/%s/catalog?bookSlots=%u",cb_hardware_id,shelf_capacity);
  else snprintf(path,sizeof(path),"/v1/books/device/%s/catalog",cb_hardware_id);
  int status;cJSON *reply=cb_book_request(source,path,NULL,16384,&status);
  /* Some device gateways do not offer a book catalog. Let speech and
     settings use their connection between capability probes. */
  if(status==404)retry_after[source]=cb_now()+3600000;
  if(status==200&&reply){const cJSON *books=cJSON_GetObjectItemCaseSensitive(reply,"books"),*item;
   unsigned size=(unsigned)cJSON_GetArraySize(books);
   for(unsigned n=0;n<size;n++){unsigned at=(assignment_cursor[source]+n)%size;item=cJSON_GetArrayItem(books,(int)at);const char *id=str(item,"bookId"),*version=str(item,"version");bool installed=false;
    const char *medium=str(item,"storage");
    if(!cb_id_valid(id)||!cb_hash_valid(version)||(strcmp(medium,"internal")&&strcmp(medium,"tf")))continue;
    book_t saved={0};unsigned saved_bytes=0;
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
    for(unsigned i=0;i<count;i++)if(!strcmp(id,shelf[i].id)&&!strcmp(version,shelf[i].version)&&shelf[i].media==(!strcmp(str(item,"storage"),"tf")?CB_MEDIA_TF:CB_MEDIA_INTERNAL)){
     /* Older markers gain an origin only from a matching authenticated catalog. */
     if(shelf[i].source==CB_BOOK_UNBOUND&&!shelf[i].local_import)shelf[i].source=source;
     installed=true;saved=shelf[i];saved.source=source;
     if(strcmp(str(item,"state"),"verified")&&strcmp(str(item,"state"),"reading")){cJSON *local=manifest(&saved);saved_bytes=num(cJSON_GetObjectItemCaseSensitive(local,"manifest"),"totalBytes");cJSON_Delete(local);}
    }
    xSemaphoreGive(cb_fs_lock);
    // A lost completion receipt must recover after a reconnect or reboot without downloading again.
    if(installed&&saved_bytes)progress(&saved,"verified",saved_bytes,saved.page,"");
    if(!installed){assignment_cursor[source]=at+1;
     char url[256];snprintf(url,sizeof(url),"/v1/books/device/%s/editions/%s/%s",cb_hardware_id,id,version);
     int result;download=cb_book_request(source,url,NULL,196608,&result);
     if(result!=200||strcmp(str(download,"bookId"),id)||strcmp(str(download,"version"),version)||strcmp(str(download,"storage"),medium)){
      cJSON_Delete(download);download=NULL;continue;
     }
     cJSON_DeleteItemFromObjectCaseSensitive(download,"installedFrom");
     cJSON_AddStringToObject(download,"installedFrom",source==CB_BOOK_CLOUD?"cloud":"lan");
     download_source=source;download_page=received=0;download_admitted=false;transfer_state="downloading";transfer_error="";break;}
   }
  }cJSON_Delete(reply);if(!download)return;
 }
 book_t book=target();const cJSON *edition=cJSON_GetObjectItemCaseSensitive(download,"manifest"),*pages=cJSON_GetObjectItemCaseSensitive(edition,"pages");int total=cJSON_GetArraySize(pages);
 if(!cb_id_valid(book.id)||!cb_hash_valid(book.version)||strcmp(book.id,str(download,"bookId"))||strcmp(book.version,str(download,"version"))||total<1||total>1024){cJSON_Delete(download);download=NULL;return;}
 if(!download_admitted){
  const char *error=admit_edition(&book,pages,(unsigned)total);
  if(error){
   if(!strcmp(error,"deferred"))return;
   transfer_state="failed";transfer_error=error;retry_after[book.source]=cb_now()+15000;
   progress(&book,"failed",received,0,error);cJSON_Delete(download);download=NULL;return;
  }
  download_admitted=true;
 }
 bool ok=true;
 if(download_page<(unsigned)total){
  const cJSON *spec=cJSON_GetArrayItem(pages,(int)download_page);const char *sha=str(spec,"sha256");unsigned bytes=num(spec,"bytes");
  if(!cb_hash_valid(sha)||!bytes||bytes>60000){cJSON_Delete(download);download=NULL;return;}
  char path[160],partial[160];snprintf(path,sizeof(path),"books/%s.ctz",sha);snprintf(partial,sizeof(partial),"tmp/%s.part",sha);
  xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
  bool ready=verified(book.media,path,bytes,sha);int64_t offset=cb_media_size_locked(book.media,partial);
  if(offset<0)offset=0;
  if(offset>bytes||(offset<bytes&&offset%24000)){cb_media_remove_locked(book.media,partial);offset=0;}
  ok=cb_media_ready(book.media)&&(ready||cb_media_free_locked(book.media)>=bytes-(unsigned)offset+8192+(book.media==CB_MEDIA_INTERNAL?262144:0));
  if(!ok)transfer_error=cb_media_ready(book.media)?"storage_full":"storage_unavailable";
  xSemaphoreGive(cb_fs_lock);
  if(ok&&!ready&&offset<bytes){
   char url[240];snprintf(url,sizeof(url),"/v1/books/device/%s/pages/%s/chunks/%u",cb_hardware_id,sha,(unsigned)offset/24000);
   int status;cJSON *reply=cb_book_request(book.source,url,NULL,33000,&status);const char *encoded=str(reply,"data");uint8_t *data=malloc(24000);size_t n=0;
   size_t expected=bytes-(unsigned)offset;if(expected>24000)expected=24000;
   ok=status==200&&!strcmp(str(reply,"sha256"),sha)&&num(reply,"index")==offset/24000&&data&&mbedtls_base64_decode(data,24000,&n,(const unsigned char *)encoded,strlen(encoded))==0&&n==expected;
   if(ok){xSemaphoreTake(cb_fs_lock,portMAX_DELAY);ok=cb_media_write_locked(book.media,partial,(size_t)offset,data,n,offset==0);xSemaphoreGive(cb_fs_lock);offset+=(int64_t)n;}
   free(data);cJSON_Delete(reply);
  }
  if(ok&&!ready&&offset==bytes){
   xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
   ok=verified(book.media,partial,bytes,sha);
   if(ok){cb_media_remove_locked(book.media,path);ok=cb_media_rename_locked(book.media,partial,path);}
   else cb_media_remove_locked(book.media,partial);
   xSemaphoreGive(cb_fs_lock);ready=ok;
  }
  if(ok&&ready)ok=page_text_receive(&book,download_page,spec);
  if(ok&&ready){received+=bytes;download_page++;}
 }else{
  // Final marker only after every immutable page has passed readback checksum.
  char *raw=cJSON_PrintUnformatted(download);size_t n=raw?strlen(raw):0;char *checked=raw?malloc(n+65):NULL;
  if(checked){char digest[65];hash(raw,n,digest);memcpy(checked,digest,64);memcpy(checked+64,raw,n);}
  xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
  /* USB and nearby imports can claim the last slot during a download. */
  bool shelf_room=cb_books_can_receive_locked(book.id);
  cJSON *existing=manifest(&book);
  bool room=cb_media_free_locked(book.media)>n+64+8192+(book.media==CB_MEDIA_INTERNAL?262144:0);
  if(!shelf_room)transfer_error="bookshelf_full";
  else if(!existing&&!room)transfer_error=cb_media_ready(book.media)?"storage_full":"storage_unavailable";
  ok=shelf_room&&(existing!=NULL||(checked&&room&&cb_media_remove_locked(book.media,book.file)&&cb_media_atomic_locked(book.media,book.file,checked,n+64)));cJSON_Delete(existing);
  if(ok){cJSON *readback=manifest(&book);ok=readback!=NULL;cJSON_Delete(readback);}
  if(ok){cb_books_init_locked();}
  xSemaphoreGive(cb_fs_lock);free(raw);free(checked);
  if(ok){cb_books_shelf_changed();progress(&book,"verified",received,0,"");cJSON_Delete(download);download=NULL;transfer_state="verified";return;}
 }
 if(!ok){transfer_state="failed";if(!*transfer_error)transfer_error=cb_media_ready(book.media)?"transfer_failed":"storage_unavailable";retry_after[book.source]=cb_now()+15000;progress(&book,"failed",received,0,transfer_error);cJSON_Delete(download);download=NULL;}
 else if(cb_now()-last_progress>=1500){transfer_state="downloading";progress(&book,"downloading",received,0,"");last_progress=cb_now();}
}
void cb_books_step(void){cb_pm_work_begin();cb_raw_upload_step();step();cb_pm_work_end();}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool shown_reading_target_locked(void){
 return mode==2&&cb_selected==CB_READING&&last_anchor_valid&&
   shown_target_generation==atomic_load(&reading_target_generation)&&shown_target_selection==atomic_load(&selected);
}
void cb_books_immersive_input_locked(void){
 if(mode!=2||cb_selected!=CB_READING)return;
 reader_immersive_at=cb_now()+READER_IMMERSIVE_DELAY_MS;
 reader_fullscreen=false;
}
bool cb_books_immersive_repaint_locked(bool shown_fullscreen){
 if(mode!=2||cb_selected!=CB_READING||!reading_visible||reader_failed||
    reading_split_shown||capture_suspended||
    shown_target_generation!=atomic_load(&reading_target_generation)||
    shown_target_selection!=atomic_load(&selected))return false;
 const uint64_t now=cb_now();
 if(last_anchor_valid&&reader_immersive_at&&now>=reader_immersive_at)reader_fullscreen=true;
 /* Let the key route to its destination before restoring chrome on this page. */
 if(!reader_fullscreen&&reader_immersive_at&&
    now<reader_immersive_at-(READER_IMMERSIVE_DELAY_MS-READER_INPUT_SETTLE_MS))return false;
 return reader_fullscreen!=shown_fullscreen;
}
static void refresh_sharp_page_locked(void){
 if(!(shown_sharp_awaiting&cb_raw_sharp_fonts_ready())||!reading_visible||reading_split_shown||
    !shown_reading_target_locked()||cb_display_requested!=-1||cb_rec_pressed||cb_record_active||
    cb_audio_unsaved||cb_reconfiguring||cb_power_shutting_down()||cb_record_ui_reading_wait_locked()||
    cb_display_is_standby_locked()||cb_pm_standby_pending()||cb_panel_active())return;
 shown_sharp_awaiting=0;
 sharp_redraw_target=shown_target_generation;
 sharp_redraw_queued=true;
 cb_display_requested=CB_READING;
 cb_display_notify();
}
void cb_books_sharp_atlas_published(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(!cb_display_busy)refresh_sharp_page_locked();
 xSemaphoreGive(cb_lock);
}
#endif
void cb_books_context_locked(cb_record_extra_t *extra){cb_books_frozen_context(extra,NULL);}
void cb_books_frozen_context(cb_record_extra_t *extra,cb_frozen_reading_t *out){xSemaphoreTake(cb_lock,portMAX_DELAY);cb_books_frozen_context_locked(extra,out);xSemaphoreGive(cb_lock);}
void cb_books_frozen_context_locked(cb_record_extra_t *extra,cb_frozen_reading_t *out){
 if(out)memset(out,0,sizeof(*out));
 bool annotation=atomic_exchange(&annotation_requested,false);
#ifdef CB_BOARD_V3_NON_TOUCH
 /* Dismissing the review changes its focus before the return waveform.
    The last checked split still owns REC on this exact reading target. */
 annotation=annotation||(shown_reading_target_locked()&&
   (reading_split_shown||cb_record_ui_reading_continue_locked()));
#endif
 if((reading_visible||annotation)&&last_anchor_valid&&last_reading.book_id[0]){
  strcpy(extra->book_id,last_reading.book_id);strcpy(extra->book_version,last_reading.book_version);extra->book_page=last_reading.book_page;extra->book_chapter=last_reading.book_chapter;
  if(out&&shown_reading&&cb_reading_valid(shown_reading)&&!strcmp(shown_reading->book_id,last_reading.book_id)&&!strcmp(shown_reading->book_version,last_reading.book_version)&&shown_reading->page==last_reading.book_page)*out=*shown_reading;
 }
}
void cb_books_suspend(void){
 capture_suspended=true;
}
void cb_books_capture_discarded(void){capture_suspended=false;}
bool cb_books_return_after_capture_locked(void){
 if(cb_selected!=CB_READING||atomic_load(&mode)!=2)return false;
 atomic_store(&capture_suspended,false);
 return_reading=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_books_immersive_input_locked();
 if(!cb_record_ui_reading_wait_locked())
#endif
 cb_record_ui_browse_locked();
 cb_display_requested=CB_READING;
 return true;
}
static bool turn_page(book_t *book,int direction){
 if(direction<0&&book->page)book->page--;
 else if(direction>0&&book->page+1<book->pages)book->page++;
 else return false;
#ifdef CB_BOARD_V3_NON_TOUCH
 text_target_locked(book);
 atomic_fetch_add(&reading_target_generation,1);
#endif
 return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_books_home_open(const char *id,const char *version){
 if(!id||!id[0])return cb_books_key("books",false);
 if(!version||!version[0])return false;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 const bool open=!mode&&!return_reading&&!capture_suspended&&!cb_record_active&&!cb_rec_pressed&&
    !cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down()&&cb_display_default_home_navigation_locked()&&
    home_recent.generation==atomic_load(&shelf_generation)&&
    home_recent.index<shelf_navigation_count&&home_recent.page<home_recent.pages&&
    !strcmp(id,home_recent.id)&&!strcmp(version,home_recent.version)&&cb_media_ready(home_recent.media);
 if(open){
  last_action_ms=cb_now();last_action_result="page_requested";
  atomic_store(&last_reader_input,(unsigned)last_action_ms);key_wait_ms=0;
  selected=home_recent.index;
  text_requested_page=home_recent.page;text_page_count=home_recent.pages;
  mode=2;user_page_target=atomic_fetch_add(&reading_target_generation,1)+1;
  cb_record_ui_browse_locked();cb_notice[0]=0;cb_selected=cb_display_requested=CB_READING;
 }
 xSemaphoreGive(cb_lock);
 if(open)cb_display_notify();
 return open;
}
#endif
bool cb_books_key(const char *key,bool held){
 if(cb_record_active)return false;
 const bool shelf_key=!strcmp(key,"books"),tab_key=!strcmp(key,"read-tab");
#ifdef CB_BOARD_V3_NON_TOUCH
 const int direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
 /* Opening the published shelf changes navigation only. The display can
    explain a storage wait even while it cannot read a catalog. */
 if(!held&&(shelf_key||tab_key)&&!atomic_load(&mode)){
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  const bool home=cb_selected==CB_BUILTIN_HOME||(cb_selected==-1&&!cb_bundle.count)||
       (cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_HOME);
  if(!mode&&shelf_navigation_count&&(!shelf_key||home)&&!return_reading&&!capture_suspended&&!cb_record_active){
   mode=1;
   shelf_refresh_pending=shelf_repaint_queued=false;
   if(selected>=shelf_navigation_count)selected=0;
   atomic_store(&last_reader_input,(unsigned)cb_now());key_wait_ms=0;
   cb_raw_shelf_opened();cb_record_ui_browse_locked();cb_notice[0]=0;
   cb_selected=cb_display_requested=CB_READING;
   xSemaphoreGive(cb_lock);cb_display_notify();return true;
  }
  xSemaphoreGive(cb_lock);
 }
 if(!held&&!strcmp(key,"action")&&atomic_load(&mode)==1){
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  if(mode==1&&cb_selected==CB_READING){
   if(!shelf_action_confirmed_locked()){
    last_action_ms=cb_now();last_action_result="shelf_unconfirmed";
    xSemaphoreGive(cb_lock);return true;
   }
   /* Queue the exact edition shown on the shelf. File I/O belongs to the
      renderer, so the navigation worker can accept the next physical key. */
   if(!return_reading&&!capture_suspended&&!cb_record_active&&shown_shelf_view.pages){
    last_action_ms=cb_now();last_action_result="page_requested";
    atomic_store(&last_reader_input,(unsigned)last_action_ms);key_wait_ms=0;
    text_page_count=shown_shelf_view.pages;text_requested_page=shown_shelf_view.start_page;
    mode=2;user_page_target=atomic_fetch_add(&reading_target_generation,1)+1;
    cb_record_ui_browse_locked();cb_notice[0]=0;cb_display_requested=CB_READING;
    xSemaphoreGive(cb_lock);cb_display_notify();return true;
   }
  }
  xSemaphoreGive(cb_lock);
 }
 const int visible_mode=atomic_load(&mode);
 if(held&&direction&&(visible_mode==1||visible_mode==2)){
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  if((mode==1||mode==2)&&cb_selected==CB_READING&&!return_reading&&!capture_suspended&&!cb_record_active){
   /* A confirmed book can leave its column while a newer page is pending.
      The abandoned page has no authority to update the saved position. */
   const bool change=mode==1||reading_visible;
   const int target=change?cb_reading_column(&cb_bundle,CB_READING,key,true):CB_READING;
   const bool direct=change&&!cb_local_spark_list_target_locked(target);
   if(direct){
    atomic_store(&last_reader_input,(unsigned)cb_now());key_wait_ms=0;
    mode=0;cb_books_hidden_locked();cb_notice[0]=0;
    cb_selected=cb_display_requested=target;
   }
   xSemaphoreGive(cb_lock);
   if(direct)cb_display_notify();
   if(!change||direct)return true;
   /* Enter Sparks through the owner-scoped local index before the existing
      cached fallback can reach the glass. The slow path holds cb_fs_lock. */
  }else xSemaphoreGive(cb_lock);
 }
 if(!held&&direction&&(visible_mode==1||visible_mode==2)){
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  const bool shelf_move=mode==1&&shelf_navigation_count;
  const bool text_move=mode==2&&text_page_count;
  if((shelf_move||text_move)&&cb_selected==CB_READING&&!return_reading&&!capture_suspended&&!cb_record_active){
   atomic_store(&last_reader_input,(unsigned)cb_now());key_wait_ms=0;
   if(shelf_move){
    selected=(selected+shelf_navigation_count+direction)%shelf_navigation_count;
    shelf_movement++;shelf_repaint_queued=false;
   }else{
    if((direction<0&&!text_requested_page)||(direction>0&&text_requested_page+1>=text_page_count)){
     xSemaphoreGive(cb_lock);return true;
    }
    text_requested_page+=direction;
    user_page_target=atomic_fetch_add(&reading_target_generation,1)+1;
   }
   cb_record_ui_browse_locked();cb_notice[0]=0;cb_display_requested=CB_READING;
   xSemaphoreGive(cb_lock);
   cb_display_notify();
   return true;
  }
  xSemaphoreGive(cb_lock);
 }
 /* A Back from the shelf or reader changes navigation state only. Progress and audio
    commits keep their existing storage work and can complete in the background. */
 if(!held&&!strcmp(key,"back")&&(visible_mode==1||visible_mode==2)){
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  if((mode==1||mode==2)&&cb_selected==CB_READING&&!return_reading&&!capture_suspended&&!cb_record_active){
   atomic_store(&last_reader_input,(unsigned)cb_now());key_wait_ms=0;
   if(mode==1){mode=0;cb_selected=CB_BUILTIN_HOME;shelf_refresh_pending=shelf_repaint_queued=false;}
   else mode=1;
   menu_review_id[0]=0;
   cb_books_hidden_locked();
   cb_record_ui_browse_locked();
   cb_notice[0]=0;cb_display_requested=cb_selected;
   xSemaphoreGive(cb_lock);
   cb_display_notify();
   return true;
  }
  xSemaphoreGive(cb_lock);
 }
#endif
 /* Record-page navigation and handoff must not queue behind unrelated cache
    I/O. Book mode is atomic; only book/suspended-reading input needs the FS. */
 if(!atomic_load(&mode)&&!shelf_key&&!tab_key&&!(return_reading&&!strcmp(key,"back"))){
  if(atomic_exchange(&capture_suspended,false))return_reading=false;
  return false;
 }
 // Runs in the navigation worker, never the GPIO/REC scanner. Do not drop a
 // user's Action/Back merely because a bookmark or cache sector is committing.
 unsigned input_at=(unsigned)cb_now();
 atomic_store(&last_reader_input,input_at);
 atomic_fetch_add(&reader_keys_waiting,1);
 bool locked=xSemaphoreTake(cb_fs_lock,portMAX_DELAY)==pdTRUE;
 unsigned lock_at=(unsigned)cb_now();
 atomic_store(&last_reader_input,lock_at);
 atomic_fetch_sub(&reader_keys_waiting,1);
 if(!locked)return false;
#ifdef CB_BOARD_V3_NON_TOUCH
 key_wait_ms=lock_at-input_at;
#endif
 if(atomic_exchange(&capture_suspended,false)){return_reading=mode>=2;mode=0;}
 if(!strcmp(key,"action")){last_action_ms=cb_now();last_action_result=held?"long_press":"received";}
 if(cb_record_active){xSemaphoreGive(cb_fs_lock);return true;}
 if(held){
  bool reading=mode!=0;
  if(reading&&(!strcmp(key,"left")||!strcmp(key,"right"))){
#ifdef CB_BOARD_V3_NON_TOUCH
   char spark_owner[65];cb_settings_record_owner(spark_owner);
#endif
   xSemaphoreTake(cb_lock,portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
   if((mode==1||(mode==2&&reading_visible))&&cb_selected==CB_READING&&!return_reading&&!capture_suspended&&!cb_record_active){
#else
   if(mode==1||(mode==2&&reading_visible&&!cb_display_busy)){
#endif
    mode=0;return_reading=false;cb_books_hidden_locked();cb_notice[0]=0;
    const int target=cb_reading_column(&cb_bundle,CB_READING,key,true);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!cb_local_spark_select_primary_locked(target,spark_owner))
#endif
     cb_selected=cb_display_requested=target;
    cb_display_notify();
   }
   xSemaphoreGive(cb_lock);
  }
  xSemaphoreGive(cb_fs_lock);return reading;
 }
 bool consumed=false,start_annotation=false,cancel_nearby=false,review_opened=false;int nearby_command=0;book_t send_book={0};unsigned send_chapter=0,choose_peer=0;uint32_t choose_generation=0,confirm_generation=0;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
#ifdef CB_BOARD_V3_NON_TOUCH
 const int old_mode=mode;
 const unsigned old_target=atomic_load(&reading_target_generation);
#endif
 const bool retry=reader_failed&&!strcmp(key,"action");
 bool home=cb_selected==CB_BUILTIN_HOME||(cb_selected==-1&&!cb_bundle.count)||(cb_selected>=0&&(unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_HOME);
 if((shelf_key&&!home)||((shelf_key||tab_key)&&mode)){
  xSemaphoreGive(cb_lock);xSemaphoreGive(cb_fs_lock);return false;
 }
 if(return_reading&&!strcmp(key,"back")){mode=2;return_reading=false;consumed=true;}
 else if(!mode&&(shelf_key||tab_key)&&count){
  mode=1;
#ifdef CB_BOARD_V3_NON_TOUCH
  shelf_refresh_pending=shelf_repaint_queued=false;
#endif
  if(selected>=count)selected=0;
  cb_raw_shelf_opened();
  consumed=true;
 }
 else if(mode&&!count){mode=0;return_reading=false;cb_selected=CB_BUILTIN_HOME;consumed=true;}
 else if(mode&&count){
#ifdef CB_BOARD_V3_NON_TOUCH
  if(mode==1&&!strcmp(key,"action")&&!shelf_action_confirmed_locked()){
   last_action_result="shelf_unconfirmed";
   xSemaphoreGive(cb_lock);xSemaphoreGive(cb_fs_lock);return true;
  }
#endif
  if(reader_failed){reader_failed=false;reader_error="";}
  consumed=true;book_t *book=&shelf[selected<count?selected:0];
  if(retry){mode=2;}
   else if(!strcmp(key,"power")){cancel_nearby=mode==6;mode=0;return_reading=false;cb_selected=CB_BUILTIN_HOME;}
  else if(!strcmp(key,"back")){cancel_nearby=mode==6;if(mode==1){mode=0;cb_selected=CB_BUILTIN_HOME;}else mode=mode==3||mode==5||mode==6?4:mode==4?2:1;}
  else if(mode==1){
   if(!strcmp(key,"left"))selected=(selected+count-1)%count;
   if(!strcmp(key,"right"))selected=(selected+1)%count;
   if(!strcmp(key,"action")){
    bool shown=!strcmp(last_reading.book_id,book->id)&&!strcmp(last_reading.book_version,book->version)&&
       last_reading.book_page<book->pages;
    book->page=shown?last_reading.book_page:book->resume_page;
    mode=2;
   }
  }
  else if(mode==2){
   (void)turn_page(book,!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0);
   if(!strcmp(key,"action")&&reading_visible&&!strcmp(last_reading.book_id,book->id)&&!strcmp(last_reading.book_version,book->version)
#ifdef CB_BOARD_V3_NON_TOUCH
      &&(!cb_display_busy||cb_books_chrome_drawing)
      &&cb_display_requested==-1&&shown_target_generation==atomic_load(&reading_target_generation)
#else
      &&!cb_display_busy
#endif
   ){
    mode=4;menu_choice=0;menu_shown=UINT32_MAX;menu_review_id[0]=0;
#ifdef CB_BOARD_V3_NON_TOUCH
    const char *id=cb_record_ui_reading_available_locked();
    if(id&&book->page==last_reading.book_page)strcpy(menu_review_id,id);
#endif
   }
  }
  else if(mode==3){cJSON *root=manifest(book);const cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest"),*starts=cJSON_GetObjectItemCaseSensitive(edition,"chapterStarts");unsigned n=(unsigned)cJSON_GetArraySize(starts);
   if(n){if(!strcmp(key,"left"))chapter=(chapter+n-1)%n;if(!strcmp(key,"right"))chapter=(chapter+1)%n;if(!strcmp(key,"action")){book->page=(unsigned)cJSON_GetNumberValue(cJSON_GetArrayItem(starts,(int)chapter));mode=2;}}
   cJSON_Delete(root);
  }
  else if(mode==4){
#ifdef CB_BOARD_V3_NON_TOUCH
   unsigned choices=menu_review_id[0]?8:7;
#else
   unsigned choices=6;
#endif
   if(!strcmp(key,"left")){menu_choice=(menu_choice+choices-1)%choices;menu_shown=UINT32_MAX;}
   if(!strcmp(key,"right")){menu_choice=(menu_choice+1)%choices;menu_shown=UINT32_MAX;}
   if(!strcmp(key,"action")&&menu_shown==menu_choice&&!cb_display_busy){
    if(menu_choice==0){mode=3;chapter=0;}
    else if(menu_choice==1){mode=2;annotation_requested=true;start_annotation=true;}
    else if(menu_choice==2){mode=5;upload_choice_shown=0;}
#ifdef CB_BOARD_V3_NON_TOUCH
    else if(menu_choice==6){reader_fullscreen=true;mode=2;}
    else if(menu_choice==7){mode=2;review_opened=cb_record_ui_reading_preview_locked(menu_review_id);}
#endif
    else {mode=6;nearby_cursor=0;nearby_cursor_shown=UINT32_MAX;nearby_shown_generation=0;nearby_ui_error="";
      send_book=*book;send_chapter=last_reading.book_chapter;nearby_command=menu_choice==5?3:menu_choice==4?2:1;}
   }
  }
  else if(mode==5&&upload_choice_shown&&!strcmp(key,"action")&&!book->builtin){
   cJSON *entry=manifest(book);const cJSON *edition=cJSON_GetObjectItemCaseSensitive(entry,"manifest");
   if(upload_choice_shown==1)cb_raw_upload_request(str(entry,"inboxName"),book->id,str(edition,"sourceRevision"));
   else cb_raw_legacy_request(book->media,edition);
   cJSON_Delete(entry);
  }
  else if(mode==6){
   cb_nearby_snapshot_t state;cb_nearby_snapshot(&state);
   /* Both endpoints must select a shown peer before the radio can derive a
      session. Receiving is not an automatic accept-first-peer mode. */
   if(state.phase==CB_NEARBY_DISCOVERING&&state.selected==UINT32_MAX&&state.candidates){
    if(!strcmp(key,"left")){nearby_cursor=(nearby_cursor+state.candidates-1)%state.candidates;nearby_cursor_shown=UINT32_MAX;}
    if(!strcmp(key,"right")){nearby_cursor=(nearby_cursor+1)%state.candidates;nearby_cursor_shown=UINT32_MAX;}
    if(!strcmp(key,"action")&&nearby_cursor_shown==nearby_cursor&&nearby_shown_generation==state.view_generation&&!cb_display_busy){nearby_command=4;choose_peer=nearby_cursor;choose_generation=nearby_shown_generation;}
   }else if(state.phase==CB_NEARBY_CONFIRMING&&state.title_ready&&!strcmp(key,"action")&&nearby_shown_generation&&nearby_shown_generation==state.view_generation&&!cb_display_busy){nearby_command=5;confirm_generation=nearby_shown_generation;}
  }
 }
 if(consumed){
#ifdef CB_BOARD_V3_NON_TOUCH
   if(mode!=2){reader_immersive_at=0;reader_fullscreen=false;}
   if(mode==2&&old_mode!=2){
    text_target_locked(&shelf[selected]);
    if(!start_annotation)atomic_fetch_add(&reading_target_generation,1);
   }
    const unsigned target=atomic_load(&reading_target_generation);
    if(mode==2&&!start_annotation&&(retry||target!=old_target))user_page_target=target;
#endif
   if(mode==4)menu_shown=UINT32_MAX;
   if(!strcmp(key,"action"))last_action_result=mode==1?"shelf_requested":mode==2?"page_requested":"menu_requested";
   if(!(mode==4&&menu_review_id[0])&&!review_opened)cb_record_ui_browse_locked();
   if(mode!=4)menu_review_id[0]=0;
   cb_notice[0]=0;if(mode)cb_selected=CB_READING;cb_display_requested=cb_selected;
   cb_display_notify();}
 xSemaphoreGive(cb_lock);xSemaphoreGive(cb_fs_lock);
 if(cancel_nearby)cb_nearby_cancel_request();
 if(nearby_command){bool ok=false;
  if(nearby_command<=2)ok=!send_book.builtin&&cb_nearby_begin_send(send_book.media,send_book.file,send_chapter,nearby_command==2);
  else if(nearby_command==3)ok=cb_nearby_begin_receive(cb_media_ready(CB_MEDIA_TF)?CB_MEDIA_TF:CB_MEDIA_INTERNAL);
  else if(nearby_command==4)ok=cb_nearby_select(choose_peer,choose_generation);
  else if(nearby_command==5)ok=cb_nearby_confirm(confirm_generation);
  if(!ok&&nearby_command<=3){nearby_ui_error=send_book.builtin&&nearby_command<=2?"sample_export_unavailable":"nearby_not_ready";cb_books_nearby_changed();}
 }
 if(start_annotation){cb_record_provisional=false;cb_record_discard=false;cb_record_latched=true;cb_record_begin();annotation_requested=false;}
 return consumed;
}
#ifndef CB_BOARD_V3_NON_TOUCH
static void excerpt_unavailable(uint8_t *frame){for(unsigned row=0;row<24;row++)memcpy(frame+(764+row)*66+4,cb_reading_context_unavailable+row*58,58);}
#endif
static bool notes_path(char path[81],const char *owner,const char *book,const char *version,unsigned page){
 if((*owner&&!cb_hash_valid(owner))||!cb_id_valid(book)||!cb_hash_valid(version)||page>=1024)return false;
 char key[65+CB_ID+65+16],digest[65];
 uint8_t checksum[32];
 int n=snprintf(key,sizeof(key),"%s/%s/%s/%u",*owner?owner:"unpaired",book,version,page);
 if(n<=0||(size_t)n>=sizeof(key)||mbedtls_sha256((const uint8_t *)key,(size_t)n,checksum,0)!=0)return false;
 for(unsigned i=0;i<32;i++)snprintf(digest+2*i,3,"%02x",checksum[i]);
 snprintf(path,81,"books/%s.notes",digest);
 return true;
}
/* Each entry is a recording ID digest. LittleFS commits the append on sync.
   The file size gives a constant-time count when turning a page. */
static unsigned note_count(const char *path){
 int64_t bytes=cb_media_size_locked(CB_MEDIA_INTERNAL,path);
 return bytes>0?(unsigned)(bytes/32):0;
}
static bool append_note(const char *path,const char *id){
 uint8_t digest[32],entries[8][32];
 if(mbedtls_sha256((const uint8_t *)id,strlen(id),digest,0)!=0)return false;
 unsigned count=note_count(path);
 for(unsigned start=0;start<count;start+=8){
  unsigned n=count-start<8?count-start:8;
  if(!cb_media_read_locked(CB_MEDIA_INTERNAL,path,start*32,entries,n*32))return false;
  for(unsigned i=0;i<n;i++)if(!memcmp(entries[i],digest,32))return true;
 }
 return cb_media_write_locked(CB_MEDIA_INTERNAL,path,count*32,digest,sizeof(digest),false);
}
/* Called only after verifying a local audio commit. Delivery retries don't
   enter this path, and each tally is scoped to the frozen page and owner. */
void cb_books_note_saved(const cb_record_t *record,const cb_record_extra_t *extra){
 char path[81];
 if(!cb_id_valid(record->id)||!notes_path(path,record->owner,extra->book_id,extra->book_version,extra->book_page))return;
 xSemaphoreTake(cb_fs_lock,portMAX_DELAY);
 if(append_note(path,record->id)){
   xSemaphoreTake(cb_lock,portMAX_DELAY);
   if(!cb_record_active&&cb_selected==CB_READING&&reading_visible&&
      !strcmp(last_reading.book_id,extra->book_id)&&!strcmp(last_reading.book_version,extra->book_version)&&
      last_reading.book_page==extra->book_page)cb_display_requested=CB_READING;
   xSemaphoreGive(cb_lock);
 }
 xSemaphoreGive(cb_fs_lock);
}
static void cached_title(uint8_t *frame,const book_t *book,unsigned y,unsigned left,unsigned width){
 const shelf_title_t *title=shelf_titles?&shelf_titles[book-shelf]:NULL;
 if(!book->builtin&&title&&!title->checked_bitmap&&title->ascii[0]){
  char clipped[sizeof(title->ascii)];
  snprintf(clipped,sizeof(clipped),"%.*s",(int)(width/2),title->ascii);
  cb_ui_ascii_text(frame,clipped,left*8,y);return;
 }
 bool bitmap=!book->builtin&&title&&title->checked_bitmap;
 const uint8_t *pixels=bitmap?title->bitmap:cb_reading_shelf_titles[book->builtin?0:1];
 const unsigned stride=bitmap?58:28;
 const unsigned visible=width<stride?width:stride;
 for(unsigned row=0;row<32;row++)memcpy(frame+(y+row)*66+left,pixels+row*stride,visible);
}
#ifdef CB_BOARD_V3_NON_TOUCH
enum {
 READER_FOOTER_LEFT=40,READER_FOOTER_RIGHT=488,READER_FOOTER_LABEL_WIDTH=152,
 READER_FOOTER_PROGRESS_Y=725,READER_FOOTER_FRACTION_Y=READER_FOOTER_PROGRESS_Y-9,
 READER_FOOTER_LABEL_Y=749,
 READER_FOOTER_PROGRESS_WIDTH=260
};
static void reading_footer_dot(uint8_t *frame,unsigned x,unsigned y){
 frame[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
}
static void home_author(uint8_t *frame,const book_t *book,unsigned y){
 if(book->builtin||!shelf_titles)return;
 const char *author=shelf_titles[book-shelf].author;
 if(!author[0])return;
 bool ascii=true;
 for(const unsigned char *p=(const unsigned char *)author;*p;p++)if(*p<32||*p>126){ascii=false;break;}
 if(ascii){
  char clipped[29];snprintf(clipped,sizeof(clipped),"%.28s",author);
  cb_ui_ascii_text(frame,clipped,40,y);return;
 }
 static uint8_t *bitmap;
 static char rendered[sizeof(shelf_titles[0].author)];
 if(!bitmap)bitmap=heap_caps_malloc(CB_NEARBY_TITLE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!bitmap)return;
 if(strcmp(rendered,author)){
  rendered[0]=0;
  if(!cb_raw_native_title_locked(bitmap,author))return;
  strcpy(rendered,author);
 }
 for(unsigned row=0;row<32;row++)memcpy(frame+(y+row)*66+5,bitmap+row*58,56);
}
bool cb_books_home_frame_locked(uint8_t *frame,unsigned y,char id[CB_ID],char version[CB_REVISION]){
 enum { FIRST=40,LAST=488,BAR_END=256 };
 const book_t *book=NULL;
 unsigned page=0;
 id[0]=version[0]=0;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 for(unsigned i=0;i<count;i++){
  const book_t *candidate=&shelf[i];
  if(!candidate->pages||!cb_media_ready(candidate->media))continue;
  if(last_reading.book_page<candidate->pages&&!strcmp(candidate->id,last_reading.book_id)&&
     !strcmp(candidate->version,last_reading.book_version)){
   book=candidate;page=last_reading.book_page;break;
  }
  if(candidate->position_sequence&&candidate->resume_page<candidate->pages&&!strcmp(candidate->id,recent_book)){
   book=candidate;page=candidate->resume_page;
  }
 }
 if(book){
  strcpy(id,book->id);strcpy(version,book->version);
  strcpy(home_recent.id,id);strcpy(home_recent.version,version);
  home_recent.generation=atomic_load(&shelf_generation);
  home_recent.index=(unsigned)(book-shelf);
  home_recent.page=page;home_recent.pages=book->pages;home_recent.media=book->media;
 }else home_recent.id[0]=0;
 xSemaphoreGive(cb_lock);
 if(!book)return false;

 cached_title(frame,book,y,FIRST/8,(LAST-FIRST)/8);
 home_author(frame,book,y+32);
 char fraction[24];snprintf(fraction,sizeof(fraction),"%u / %u",page+1,book->pages);
 cb_ui_ascii_text(frame,fraction,LAST-(unsigned)strlen(fraction)*16,y+73);
 const unsigned progress=FIRST+(page+1)*(BAR_END-FIRST)/book->pages;
 for(unsigned x=FIRST;x<BAR_END;x++){
  reading_footer_dot(frame,x,y+86);
  if(x<progress){reading_footer_dot(frame,x,y+85);reading_footer_dot(frame,x,y+87);}
 }
 return true;
}
static bool title_column_has_ink(const uint8_t *bitmap,unsigned stride,unsigned x){
 for(unsigned y=0;y<32;y++)if(!(bitmap[y*stride+x/8]&(0x80u>>(x%8))))return true;
 return false;
}
static void reading_footer_ellipsis(uint8_t *frame,unsigned x){
 for(unsigned y=769;y<771;y++)for(unsigned i=0;i<10;i+=4){
  reading_footer_dot(frame,x+i,y);reading_footer_dot(frame,x+i+1,y);
 }
}
static void reading_footer_bitmap(uint8_t *frame,const uint8_t *bitmap,unsigned stride,bool right){
 unsigned pixels=stride*8;
 while(pixels&&!title_column_has_ink(bitmap,stride,pixels-1))pixels--;
 bool truncated=pixels>READER_FOOTER_LABEL_WIDTH;
 unsigned width=pixels,shown=pixels;
 if(truncated){
  width=READER_FOOTER_LABEL_WIDTH;
  shown=width-14;
  while(shown&&title_column_has_ink(bitmap,stride,shown))shown--;
 }
 unsigned left=right?READER_FOOTER_RIGHT-width:READER_FOOTER_LEFT;
 for(unsigned y=0;y<32;y++)for(unsigned x=0;x<shown;x++){
  if(!(bitmap[y*stride+x/8]&(0x80u>>(x%8))))reading_footer_dot(frame,left+x,READER_FOOTER_LABEL_Y+y);
 }
 if(truncated)reading_footer_ellipsis(frame,left+shown+4);
}
static bool reading_footer_ascii(uint8_t *frame,const char *title,bool right){
 unsigned len=0;char text[READER_FOOTER_LABEL_WIDTH/16+1];
 if(!title[strspn(title," ")])return false;
 for(const unsigned char *p=(const unsigned char *)title;*p;p++)if(*p<32||*p>126)return false;
 while(title[len]&&len<sizeof(text)-1){text[len]=title[len];len++;}
 if(!len)return false;
 bool truncated=title[len]!=0;
 if(truncated)len--;
 text[len]=0;
 unsigned width=len*16+(truncated?14:0);
 unsigned left=right?READER_FOOTER_RIGHT-width:READER_FOOTER_LEFT;
 cb_ui_ascii_text(frame,text,left,READER_FOOTER_LABEL_Y+1);
 if(truncated)reading_footer_ellipsis(frame,left+len*16+2);
 return true;
}
static void reading_footer_book(uint8_t *frame,const book_t *book){
 if(!book->builtin&&shelf_titles){
  const shelf_title_t *title=&shelf_titles[book-shelf];
  if(title->checked_bitmap){reading_footer_bitmap(frame,title->bitmap,58,false);return;}
  if(reading_footer_ascii(frame,title->ascii,false))return;
 }
 reading_footer_bitmap(frame,cb_reading_shelf_titles[book->builtin?0:1],28,false);
}
static void reading_footer_chapter(uint8_t *frame,const char *title,unsigned index){
 static uint8_t *bitmap;
 static char rendered[96];
 if(title&&*title){
  if(reading_footer_ascii(frame,title,true))return;
  char label[sizeof(rendered)];snprintf(label,sizeof(label),"%.95s",title);
  if(!bitmap)bitmap=heap_caps_malloc(CB_NEARBY_TITLE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if(bitmap&&strcmp(label,rendered)){
   rendered[0]=0;
   if(cb_raw_native_title_locked(bitmap,label))strcpy(rendered,label);
  }
  if(rendered[0]){reading_footer_bitmap(frame,bitmap,58,true);return;}
 }
 char label[24];snprintf(label,sizeof(label),"CH %u",index+1);
 (void)reading_footer_ascii(frame,label,true);
}
#endif
static void reading_progress(uint8_t *frame,const book_t *book,unsigned index
#ifdef CB_BOARD_V3_NON_TOUCH
                             ,const char *chapter_title,unsigned chapter_index
#endif
                             ){
 char owner[65],path[81];
 cb_settings_record_owner(owner);
 prepared_notes=notes_path(path,owner,book->id,book->version,index)?note_count(path):0;
 if(cb_books_fullscreen())return;
 memset(frame+700*66,0xff,92*66);
 unsigned total=book->pages;
#ifdef CB_BOARD_V3_NON_TOUCH
 unsigned filled=(index+1)*READER_FOOTER_PROGRESS_WIDTH/total;
 for(unsigned x=0;x<READER_FOOTER_PROGRESS_WIDTH;x++){
  reading_footer_dot(frame,READER_FOOTER_LEFT+x,READER_FOOTER_PROGRESS_Y);
  if(x<filled){
   reading_footer_dot(frame,READER_FOOTER_LEFT+x,READER_FOOTER_PROGRESS_Y-1);
   reading_footer_dot(frame,READER_FOOTER_LEFT+x,READER_FOOTER_PROGRESS_Y+1);
  }
 }
 char number[24];snprintf(number,sizeof(number),"%u / %u",index+1,total);
 cb_ui_ascii_text(frame,number,READER_FOOTER_RIGHT-(unsigned)strlen(number)*16,READER_FOOTER_FRACTION_Y);
 reading_footer_book(frame,book);
 reading_footer_chapter(frame,chapter_title,chapter_index);
#else
 cached_title(frame,book,702,4,58);
 unsigned progress=(index+1)*464/total;
 for(unsigned y=788;y<792;y++)for(unsigned x=32;x<496;x++){
  if(y==788||y==791||x==32||x==495||x<32+progress)frame[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
 }
 char number[32];snprintf(number,sizeof(number),"%u / %u   %u%%",index+1,total,(index+1)*100/total);
 cb_ui_ascii_text(frame,number,496-(unsigned)strlen(number)*16,734);
#endif
 cb_record_ui_reading_notes(frame,prepared_notes);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void reading_note_mark(uint8_t *frame){
 if(!prepared_notes)return;
 /* Page flag in the outer gutter, before the 16-pixel minimum text inset. */
 for(unsigned y=108;y<132;y++)frame[y*66+1]&=y<112?0:0x0f;
}
#endif
void cb_books_nearby_changed(void){
 cb_nearby_snapshot_t state;cb_nearby_snapshot(&state);if(state.phase==CB_NEARBY_COMPLETE&&!state.sending)nearby_rescan=true;
 if(mode!=6||cb_record_active)return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);if(mode==6&&!cb_record_active){cb_selected=CB_READING;cb_display_requested=CB_READING;}xSemaphoreGive(cb_lock);
}
static void ascii_line(uint8_t *frame,const char *text,unsigned y){char line[30];unsigned n=0;while(text[n]&&n<29){unsigned char c=(unsigned char)text[n];if(c<32||c>126)break;line[n]=(char)c;n++;}line[n]=0;if(n)cb_ui_ascii_text(frame,line,32,y);}
enum { SHELF_ROWS=4,SHELF_FIRST_ROW=220,SHELF_ROW_STEP=96 };
#ifdef CB_BOARD_V3_NON_TOUCH
static void shelf_storage_hint(uint8_t *frame,bool pending,unsigned y){
 uint8_t *line=frame+y*66;
 const size_t bytes=27*66;
 if(pending||shelf_catalog_loading){
  if(paint_bitmap(line,bytes,cb_reading_shelf_status_0,sizeof(cb_reading_shelf_status_0)))return;
 }else if(!cb_media_ready(CB_MEDIA_TF)){
  if(paint_bitmap(line,bytes,cb_reading_shelf_status_1,sizeof(cb_reading_shelf_status_1)))return;
 }
 memset(line,0xff,bytes);
}
#endif
static void shelf_row(uint8_t *frame,unsigned index,unsigned y,bool focused){
 const book_t *book=&shelf[index];
 unsigned left=4;
 if(focused){
  for(unsigned row=y;row<y+88;row++)frame[row*66+2]=0;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(!book->builtin&&shelf_titles&&shelf_titles[index].has_cover){
  for(unsigned row=0;row<64;row++)
   memcpy(frame+(y+10+row)*66+left,shelf_titles[index].cover+row*6,6);
  left+=8;
 }
#endif
 cached_title(frame,book,y+10,left,62-left);
 const unsigned char *source=cb_reading_shelf_sources[book->builtin?0:book->media==CB_MEDIA_TF?2:1];
 for(unsigned row=0;row<24;row++)memcpy(frame+(y+54+row)*66+left,source+row*22,22);
 char position[24];snprintf(position,sizeof(position),"%u / %u",book->resume_page+1,book->pages);
 cb_ui_ascii_text(frame,position,496-(unsigned)strlen(position)*16,y+50);
 memset(frame+(y+87)*66+4,0,58);
}
static bool local_menu(uint8_t *frame,cb_page_t *page,char *revision,const book_t *book){
 memset(page,0,sizeof(*page));page->page=CB_HOME;page->detail=-1;revision[0]=0;
 if(mode==4){paint_template(frame,cb_reading_menu_rle,sizeof(cb_reading_menu_rle));strcpy(page->id,"reading_menu");page->context.monotonic_ms=menu_choice;
#ifdef CB_BOARD_V3_NON_TOUCH
  if(!menu_review_id[0])memset(frame+674*66,0xff,44*66);
#else
  memset(frame+608*66,0xff,110*66);
#endif
  for(unsigned y=212+menu_choice*66;y<256+menu_choice*66;y++)frame[y*66+5]=0;
 }else if(mode==5){paint_template(frame,cb_reading_info_rle,sizeof(cb_reading_info_rle));strcpy(page->id,"reading_info");paint_book_title(frame,book,260,32);char line[32];snprintf(line,sizeof(line),"%u / %u",book->page+1,book->pages);ascii_line(frame,line,360);ascii_line(frame,book->version,490);ascii_line(frame,book->id,550);
  if(!book->builtin){
   bool original=false;
   if(book->local_import){cJSON *entry=manifest(book);char path[272];snprintf(path,sizeof(path),"Inbox/%s",str(entry,"inboxName"));
    original=cb_media_size_locked(CB_MEDIA_TF,path)>0;cJSON_Delete(entry);}
   page->context.monotonic_ms=original?1:2;
   for(unsigned y=0;y<44;y++)memcpy(frame+(610+y)*66+4,cb_reading_upload_hint[original?0:1]+y*58,58);
   ascii_line(frame,cb_raw_status(),656);
  }
 }else{
  cb_nearby_snapshot_t state;cb_nearby_snapshot(&state);unsigned template=!strcmp(state.error,"title_bitmap_required")?8:state.phase==CB_NEARBY_DISCOVERING?(state.selected!=UINT32_MAX?0:state.candidates?1:7):state.phase==CB_NEARBY_CONFIRMING?2:state.phase==CB_NEARBY_CONNECTING||state.phase==CB_NEARBY_TRANSFERRING?3:state.phase==CB_NEARBY_COMPLETE?4:state.phase==CB_NEARBY_CANCELLED?5:state.phase==CB_NEARBY_FAILED||nearby_ui_error[0]?6:0;
  paint_template(frame,cb_nearby_templates[template],cb_nearby_sizes[template]);strcpy(page->id,"nearby_reading");page->context.monotonic_ms=state.view_generation;page->organization_version=nearby_cursor;
  if(template==1){for(unsigned i=0;i<state.candidates&&i<4;i++){char line[32];snprintf(line,sizeof(line),"%c %.26s",i==nearby_cursor?'>':' ',state.names[i]);ascii_line(frame,line,280+70*i);}}
  else if(template==2){
   ascii_line(frame,state.code,280);
   /* The verified title pixels belong to this exact offer generation. A stale
      snapshot or allocation failure must never authorize an unseen book. */
   uint8_t *title=state.title_ready?malloc(1856):NULL;
   bool title_ok=title&&cb_nearby_copy_title(state.view_generation,title);
   if(title_ok){for(unsigned y=0;y<32;y++)memcpy(frame+(335+y)*66+4,title+y*58,58);}
   else {page->context.monotonic_ms=0;ascii_line(frame,"Loading verified book title...",335);}
   free(title);
   char version[30];snprintf(version,sizeof(version),"Version #%.16s",state.manifest_id);ascii_line(frame,version,510);char line[40];snprintf(line,sizeof(line),"%s / %lu bytes",state.whole?"Whole book":"Chapter",(unsigned long)state.total_bytes);ascii_line(frame,line,390);ascii_line(frame,!title_ok?"Please wait for book details":state.local_confirmed?"Confirmed; waiting for peer":"Action: confirm this code",460);
  }
  else if(template==3){char line[40];snprintf(line,sizeof(line),"%lu / %lu bytes",(unsigned long)state.received_bytes,(unsigned long)state.total_bytes);ascii_line(frame,line,340);}
  else if(template==6)ascii_line(frame,nearby_ui_error[0]?nearby_ui_error:state.error,300);
 }
 return true;
}
#ifdef CB_TF_DMA_RESERVE
static void defer_tf_reader_low_memory(const book_t *book,int frame_mode,cb_tf_disk_epoch_t before){
 if(frame_mode!=2||book->media!=CB_MEDIA_TF||!cb_tf_disk_low_memory_since(before))return;
 if(tf_reader_retry.target!=prepared_target_generation||tf_reader_retry.selection!=prepared_target_selection){
  tf_reader_retry.target=prepared_target_generation;
  tf_reader_retry.selection=prepared_target_selection;
  tf_reader_retry.attempts=0;
 }
 reader_error="tf_read_low_memory";
 if(tf_reader_retry.attempts<3){
  tf_reader_retry.due_ms=cb_now()+(500u<<tf_reader_retry.attempts);
  tf_reader_retry.attempts++;
 }
}
#endif
bool cb_books_frame_locked(uint8_t *frame,cb_page_t *page,char *revision){
#ifdef CB_BOARD_V3_NON_TOUCH
 const uint64_t page_start=cb_now();
 prepared_sharp=prepared_sharp_awaiting=0;
 const unsigned typography=cb_cloud_ui_typography();
 prepared_typography=(typography<<2)|CB_READER_UNSUPPORTED;
#endif
 prepared_id[0]=prepared_version[0]=0;if(prepared_reading)memset(prepared_reading,0,sizeof(*prepared_reading));
 if(atomic_exchange(&nearby_rescan,false))cb_books_init_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
 xSemaphoreTake(cb_lock,portMAX_DELAY);
#endif
 const unsigned selection=atomic_load(&selected);
 const int frame_mode=atomic_load(&mode);
#ifdef CB_BOARD_V3_NON_TOUCH
 unsigned requested_page=text_requested_page;
 const unsigned requested_pages=text_page_count;
 prepared_target_generation=atomic_load(&reading_target_generation);
 prepared_catalog_generation=atomic_load(&shelf_generation);
 prepared_target_selection=selection;
 const bool leaving_book=frame_mode==2&&selection<count&&atomic_load(&bookmark_due)&&
     (strcmp(shelf[selection].id,last_reading.book_id)||strcmp(shelf[selection].version,last_reading.book_version));
 xSemaphoreGive(cb_lock);
#endif
 if(!count||selection>=count){reader_failure("no_book");return false;}
 book_t *book=&shelf[selection];
#ifdef CB_BOARD_V3_NON_TOUCH
 if(frame_mode==2){
  // Save the last confirmed page before a different edition can replace its display receipt.
  if(leaving_book)cb_books_flush_position_locked();
  requested_page=position_restore_legacy(book,selection,requested_page);
  if(requested_pages==book->pages&&requested_page<requested_pages)book->page=requested_page;
  manifest_ms=page_asset_ms=sidecar_ms=glyph_ms=0;
 }
#endif
 if(frame_mode>=4)return local_menu(frame,page,revision,book);
 if(frame_mode==1){
#ifdef CB_BOARD_V3_NON_TOUCH
  prepared_shelf_view=(shelf_view_t){.generation=prepared_catalog_generation,.selection=selection,
                                     .layout=cb_bundle.version,.pages=book->pages,.start_page=book->resume_page};
  strcpy(prepared_shelf_view.bundle_revision,cb_bundle.revision);
#endif
  const uint8_t *tabs=cb_books_workspace_tabs_locked(frame);
  bool painted=paint_template(frame,cb_reading_shelf_rle,sizeof(cb_reading_shelf_rle));
  if(!painted){reader_failure("shelf_template_invalid");return false;}
  cb_record_ui_reading_tab(frame,cb_bundle.version,tabs);
#ifdef CB_BOARD_V3_NON_TOUCH
  shelf_storage_hint(frame,false,604);
#endif
  unsigned first=selection/SHELF_ROWS*SHELF_ROWS;
  for(unsigned i=first;i<count&&i-first<SHELF_ROWS;i++)shelf_row(frame,i,SHELF_FIRST_ROW+(i-first)*SHELF_ROW_STEP,i==selection);
  ascii_line(frame,cb_raw_import_status(),632);
  char number[24];snprintf(number,sizeof(number),"%u / %u",selection+1,count);
  cb_ui_ascii_text(frame,number,496-(unsigned)strlen(number)*16,668);
  strcpy(revision,book->version);snprintf(page->id,CB_ID,"shelf_%.32s",book->id);page->detail=-1;page->page=CB_HOME;
  strcpy(page->thread_id,book->id);reader_failed=false;reader_error="";reader_stage="shelf";
#ifdef CB_BOARD_V3_NON_TOUCH
  /* Rendered from verified in-memory catalog data. Keep one PSRAM copy for
     Back while an audio/index operation owns the shared storage lock. */
  if(!cached_shelf_frame)cached_shelf_frame=heap_caps_malloc(CB_FRAME_WIRE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  shelf_refresh_pending=false;
  if(cached_shelf_frame){
   cached_shelf_page=*page;strcpy(cached_shelf_revision,revision);
   cached_shelf_view=prepared_shelf_view;
   memcpy(cached_shelf_frame,frame,CB_FRAME_BYTES);cached_shelf_valid=true;
  }
  if(shelf_catalog_loading)strcpy(page->id,"reading_shelf_loading");
  xSemaphoreGive(cb_lock);
#endif
  return true;
 }
 reader_failed=false;reader_error="";
 if(book->builtin){
  unsigned index=frame_mode==2?book->page:0;
  if(!paint_sample(frame,index)){reader_failure("sample_decode_failed");return false;}
  strcpy(revision,book->version);snprintf(page->id,CB_ID,"book_%.32s_%u",book->id,index);page->detail=frame_mode==2?(int)index:-1;page->page=CB_HOME;strcpy(page->thread_id,book->id);page->context.monotonic_ms=0;
  if(frame_mode==2){
   strcpy(prepared_id,page->id);strcpy(prepared_version,revision);
   page->organization_version=1;
#ifdef CB_BOARD_V3_NON_TOUCH
   /* Built-in text pages have a running title at y120 and start body at y175. */
   if(index){
    memset(frame+120*66,0xff,32*66);
    /* Only this known built-in page-number template may be stripped. */
    if(cb_books_fullscreen())memset(frame+700*66,0xff,92*66);
   }
   reading_progress(frame,book,index,NULL,0);
   reading_note_mark(frame);
   glyph_ms=0;page_load_ms=(unsigned)(cb_now()-page_start);
#else
   reading_progress(frame,book,index);
   if(!cb_books_fullscreen())excerpt_unavailable(frame);
#endif
  }
  return true;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 const uint64_t manifest_start=cb_now();
#endif
#ifdef CB_TF_DMA_RESERVE
 const cb_tf_disk_epoch_t before_tf_read=cb_tf_disk_epoch();
#endif
 const bool local_text=frame_mode==2&&book->local_import;
 cJSON *local=NULL;
 if(local_text){
  if(indexed_shelf_entry!=selection){
   clear_local_page_index(&active_local_pages);
   indexed_shelf_entry=selection;
  }
  local=local_page_spec(book,book->page,&active_local_pages);
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 cJSON *root=local_text?NULL:manifest(book);
#else
 cJSON *root=local?NULL:manifest(book);
#endif
 const cJSON *edition=cJSON_GetObjectItemCaseSensitive(root,"manifest"),*pages=cJSON_GetObjectItemCaseSensitive(edition,"pages");unsigned index=book->page;
#ifdef CB_BOARD_V3_NON_TOUCH
 const uint64_t asset_start=cb_now();
 if(frame_mode==2)manifest_ms=(unsigned)(asset_start-manifest_start);
 const bool wrong_edition=root&&book->media==CB_MEDIA_TF&&
     (!local_edition_matches(book,edition)||cJSON_GetArraySize(pages)!=(int)book->pages);
 if(wrong_edition){cJSON_Delete(root);root=NULL;}
#endif
 if(!local&&!root){
  reader_stage="manifest";reader_failure("manifest_unavailable");
#ifdef CB_TF_DMA_RESERVE
  defer_tf_reader_low_memory(book,frame_mode,before_tf_read);
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
  if(frame_mode==2)page_load_ms=(unsigned)(cb_now()-page_start);
#endif
  return false;
 }
 if(frame_mode==3){const cJSON *toc=cJSON_GetObjectItemCaseSensitive(edition,"tocPages");index=(unsigned)cJSON_GetNumberValue(cJSON_GetArrayItem(toc,(int)(chapter/14)));}
 const cJSON *spec=local?local:cJSON_GetArrayItem(pages,(int)index);unsigned bytes=num(spec,"bytes");const char *sha=str(spec,"sha256");char path[160];snprintf(path,sizeof(path),"books/%s.ctz",sha);
 const char *kind=str(spec,"kind");
 reader_input=reader_output=0;
 uint8_t *raw=malloc(CB_FRAME_WIRE_BYTES);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(!raw&&frame_mode==2){
  /* The page and the fast Back preview share a frame only under memory pressure.
     Back can repaint the shelf from its catalog when the preview was reclaimed. */
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  raw=cached_shelf_frame;
  cached_shelf_frame=NULL;
  cached_shelf_valid=false;
  xSemaphoreGive(cb_lock);
 }
#endif
 uint8_t *compressed=bytes&&bytes<=60000?malloc(bytes):NULL;
 const bool page_spec=bytes&&bytes<=60000&&cb_hash_valid(sha);
 reader_stage=!page_spec?"page_metadata":!raw||!compressed?"page_memory":"page_read";
 bool ok=page_spec&&compressed&&raw&&cb_media_read_locked(book->media,path,0,compressed,bytes);
 char digest[65];
 if(ok){hash(compressed,bytes,digest);reader_stage="page_checksum";ok=!strcmp(digest,sha);}
 if(ok)ok=decode_page(raw,CB_FRAME_WIRE_BYTES,compressed,bytes);
 if(ok&&memcmp(raw,"CTF2\1\0\0\0",8)){reader_stage="frame_header";ok=false;}
#ifdef CB_BOARD_V3_NON_TOUCH
 if(frame_mode==2)page_asset_ms=(unsigned)(cb_now()-asset_start);
 const uint64_t sidecar_start=cb_now();
#endif
 const bool context_ready=frame_mode==2&&prepared_reading&&page_text_locked(book,index,spec,prepared_reading);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(frame_mode==2)sidecar_ms=(unsigned)(cb_now()-sidecar_start);
 if(!ok&&raw&&context_ready&&!strcmp(kind,"text")){
    /* Render the exact checked text if its separately stored image is bad.
       The source book, manifest and reading position are retained. */
    memset(raw+8,0xff,CB_FRAME_BYTES);
    memset(frame,0xff,CB_FRAME_BYTES);
    bool exact=false;
    const uint64_t start=cb_now();
    prepared_sharp=cb_raw_sharp_page_locked(frame,raw+8,prepared_reading->excerpt,typography,
                                            cb_books_fullscreen(),&exact,&prepared_sharp_awaiting);
    glyph_ms=(unsigned)(cb_now()-start);
    if(prepared_sharp){
       memcpy(raw+8,frame,CB_FRAME_BYTES);
       prepared_typography=(typography<<2)|(exact?CB_READER_CUSTOM:CB_READER_FALLBACK);
       reader_stage="page_text_recovered";
       ok=true;
    }
 }
#endif
 if(ok){memcpy(frame,raw+8,CB_FRAME_BYTES);strcpy(revision,book->version);snprintf(page->id,CB_ID,"book_%.32s_%u",book->id,index);page->detail=frame_mode==2?(int)index:-1;page->page=CB_HOME;strcpy(page->thread_id,book->id);page->context.monotonic_ms=num(spec,"chapter");
  if(frame_mode==2){
   page->organization_version=!kind[0]||!strcmp(kind,"text");
#ifdef CB_BOARD_V3_NON_TOUCH
   const cJSON *titles=local?active_local_pages.chapter_titles:cJSON_GetObjectItemCaseSensitive(edition,"chapterTitles");
   const unsigned section=num(spec,"chapter");
   const char *chapter_title=cJSON_GetStringValue(cJSON_GetArrayItem(titles,(int)section));
   reading_progress(frame,book,index,chapter_title,section);
#else
   reading_progress(frame,book,index);
#endif
   strcpy(prepared_id,page->id);strcpy(prepared_version,revision);
   if(context_ready){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!prepared_sharp&&!strcmp(kind,"text")){
        bool exact=false;
        uint64_t start=cb_now();
        prepared_sharp=cb_raw_sharp_page_locked(frame,raw+8,prepared_reading->excerpt,typography,
                                                cb_books_fullscreen(),&exact,&prepared_sharp_awaiting);
        glyph_ms=(unsigned)(cb_now()-start);
        prepared_typography=(typography<<2)|(exact?CB_READER_CUSTOM:CB_READER_FALLBACK);
    }
#endif
   }
#ifndef CB_BOARD_V3_NON_TOUCH
   else if(!cb_books_fullscreen())excerpt_unavailable(frame);
#else
   /* Remove any running title left above the native body or on the fallback. */
   if(!strcmp(kind,"text")&&!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(edition,"legacyImageOnly"))&&
      !strcmp(str(cJSON_GetArrayItem(pages,0),"kind"),"cover")){
    bool compact=prepared_sharp==24&&(prepared_typography&3u)!=CB_READER_CUSTOM;
    memset(frame+104*66,0xff,((prepared_sharp?(compact?124:104):162)-104)*66);
    if(compact&&!cb_books_fullscreen())memset(frame+664*66,0xff,(700-664)*66);
    if(cb_books_fullscreen()){
     unsigned tail=prepared_sharp?780:700;memset(frame+tail*66,0xff,(792-tail)*66);
    }
   }
   if(page->organization_version)reading_note_mark(frame);
#endif
  }
  if(frame_mode==3){unsigned y=162+(chapter%14)*32;for(unsigned row=y;row<y+28;row++)frame[row*66+2]=0;}
 }
 free(compressed);free(raw);cJSON_Delete(local);cJSON_Delete(root);
 if(!ok){
  reader_failure("page_unavailable");
#ifdef CB_TF_DMA_RESERVE
  defer_tf_reader_low_memory(book,frame_mode,before_tf_read);
#endif
 }
#ifdef CB_TF_DMA_RESERVE
 else if(tf_reader_retry.target==prepared_target_generation){
   tf_reader_retry.due_ms=0;
   tf_reader_retry.attempts=0;
 }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
 if(frame_mode==2)page_load_ms=(unsigned)(cb_now()-page_start);
#endif
 return ok;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_books_user_page_pending_locked(void){
 return user_page_target&&mode==2&&cb_selected==CB_READING&&cb_display_requested==CB_READING&&
        user_page_target==atomic_load(&reading_target_generation);
}
bool cb_books_shelf_refresh_pending_locked(void){
 return shelf_refresh_pending&&mode==1&&cb_selected==CB_READING;
}
bool cb_books_cached_shelf_locked(uint8_t *frame,cb_page_t *page,char *revision){
 if(mode!=1||cb_selected!=CB_READING)return false;
 const bool current=cached_shelf_valid&&shelf_view_current_locked(&cached_shelf_view);
 if(!current&&shelf_refresh_pending)return false;
 if(frame){
  /* A stale checked image may remain visible during publication, but its
     receipt must never authorize opening a book from the old catalog. */
  const bool preserve=cached_shelf_valid&&cached_shelf_view.selection==selected&&cached_shelf_view.layout==cb_bundle.version&&
      !strcmp(cached_shelf_view.bundle_revision,cb_bundle.revision);
  if(preserve)memcpy(frame,cached_shelf_frame,CB_FRAME_BYTES);
  else{
   if(!paint_template(frame,cb_reading_shelf_rle,sizeof(cb_reading_shelf_rle)))return false;
   cb_record_ui_reading_tab(frame,cb_bundle.version,NULL);
   memset(frame+720*66,0xff,27*66);
  }
  shelf_storage_hint(frame,!current,preserve?604:269);
  if(current&&!shelf_catalog_loading){
   *page=cached_shelf_page;strcpy(revision,cached_shelf_revision);
   prepared_shelf_view=cached_shelf_view;
   reader_failed=false;reader_error="";reader_stage="shelf";
  }else{
   *page=(cb_page_t){.page=CB_HOME,.detail=-1};
   strcpy(page->id,"reading_shelf_loading");revision[0]=0;
   shelf_refresh_pending=!current;
  }
 }
 return true;
}
#endif
void cb_books_shown_locked(const cb_page_t *page,const char *revision){
 upload_choice_shown=!strcmp(page->id,"reading_info")?(unsigned)page->context.monotonic_ms:0;
 /* cb_lock guards only a small immutable confirmation, never filesystem I/O. */
 if(!strcmp(page->id,"reading_menu"))menu_shown=(unsigned)page->context.monotonic_ms;
 if(!strcmp(page->id,"nearby_reading")){nearby_shown_generation=(uint32_t)page->context.monotonic_ms;nearby_cursor_shown=page->organization_version;}
 reading_visible=page->detail>=0&&!strncmp(page->id,"book_",5);
#ifdef CB_BOARD_V3_NON_TOUCH
 reading_split_shown=false;
 shown_sharp_awaiting=0;
 if(user_page_target==prepared_target_generation&&
    user_page_target==atomic_load(&reading_target_generation)&&
    (reading_visible||!strcmp(page->id,"reading_error")))user_page_target=0;
 shown_shelf_valid=!strncmp(page->id,"shelf_",6);
 if(shown_shelf_valid){
    shown_shelf_view=prepared_shelf_view;
    if(last_reading.book_page<shown_shelf_view.pages&&!strcmp(last_reading.book_id,page->thread_id)&&
       !strcmp(last_reading.book_version,revision))shown_shelf_view.start_page=last_reading.book_page;
 }
 if(reading_visible){
    if(mode==2&&page->organization_version==1&&!reader_immersive_at)
        reader_immersive_at=cb_now()+READER_IMMERSIVE_DELAY_MS;
    bool same=!strcmp(prepared_id,page->id)&&!strcmp(prepared_version,revision);
    shown_target_generation=prepared_target_generation;
    shown_target_selection=prepared_target_selection;
    shown_sharp=same?prepared_sharp:0;
    shown_sharp_awaiting=same?prepared_sharp_awaiting:0;
    shown_typography=same?prepared_typography:0;
 }
 sharp_visible=reading_visible?shown_sharp:0;
 typography_visible=reading_visible?shown_typography:0;
#endif
 if(reading_visible)shown_notes=prepared_notes;
 if(reading_visible){
    last_anchor_valid=page->organization_version==1;
    if(shown_reading){
        memset(shown_reading,0,sizeof(*shown_reading));
        if(prepared_reading&&!strcmp(prepared_id,page->id)&&!strcmp(prepared_version,revision))
            *shown_reading=*prepared_reading;
    }
    strcpy(last_reading.book_id,page->thread_id);strcpy(last_reading.book_version,revision);
    last_reading.book_page=(unsigned)page->detail;
    last_reading.book_chapter=(unsigned)page->context.monotonic_ms;
    snprintf(shown_id,sizeof(shown_id),"%s",page->id);
    snprintf(shown_version,sizeof(shown_version),"%s",revision);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!cb_books_chrome_drawing)
#endif
    {shown_sequence++;bookmark_due=true;}
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 /* Verification can finish after the frame is prepared but before it is shown. */
 refresh_sharp_page_locked();
#endif
}
void cb_books_hidden_locked(void){
 reading_visible=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(mode!=2||cb_selected!=CB_READING){reader_immersive_at=0;reader_fullscreen=false;}
 shown_shelf_valid=reading_split_shown=false;
 cb_record_ui_reading_review_shown_locked(NULL,false,false);
 sharp_visible=0;typography_visible=0;
#endif
}
void cb_books_restore_shown_locked(const cb_page_t *page,const char *revision){
 reading_visible=page->detail>=0&&shown_id[0]&&!strcmp(shown_id,page->id)&&!strcmp(shown_version,revision);
#ifdef CB_BOARD_V3_NON_TOUCH
 reading_split_shown=false;
 sharp_visible=reading_visible?shown_sharp:0;
 typography_visible=reading_visible?shown_typography:0;
 refresh_sharp_page_locked();
#endif
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_books_shown_split_locked(const cb_page_t *page,const char *revision){
 reading_split_shown=cb_books_cached_reading_locked(page,revision);
}
bool cb_books_cached_reading_locked(const cb_page_t *page,const char *revision){
 /* An unrelated shelf update does not replace the confirmed edition or page. */
 return shown_reading_target_locked()&&page->detail>=0&&
   (unsigned)page->detail==last_reading.book_page&&
   !strcmp(last_reading.book_id,page->thread_id)&&!strcmp(last_reading.book_version,revision)&&
   !strcmp(shown_id,page->id)&&!strcmp(shown_version,revision);
}
void cb_books_typography_changed_locked(bool redraw){
 unsigned state=shown_typography&3u;
 /* Retire the exact-profile proof even if the old ink is still retained. */
 shown_typography=state;typography_visible=0;shown_sharp_awaiting=0;
 if(redraw&&reading_visible&&mode==2&&cb_selected==CB_READING&&cb_display_requested==-1&&
    (state==CB_READER_CUSTOM||state==CB_READER_FALLBACK)&&
    !cb_rec_pressed&&!cb_record_active&&!cb_audio_unsaved&&!cb_display_busy)
    cb_display_requested=CB_READING;
}
void cb_books_typography_status(cJSON *out,unsigned applied){
 static const char *const states[]={"idle","custom","fallback","unsupported_page"};
 unsigned fonts=cb_raw_sharp_fonts_ready(),proof=typography_visible;
 unsigned state=applied&&proof>>2==applied?proof&3u:CB_READER_IDLE;
 cJSON *status=cJSON_AddObjectToObject(out,"readerTypography");
 if(!status)return;
 cJSON_AddNumberToObject(status,"version",1);
 cJSON_AddBoolToObject(status,"font24Ready",(fonts&1u)!=0);
 cJSON_AddBoolToObject(status,"font28Ready",(fonts&2u)!=0);
 cJSON_AddNumberToObject(status,"applied",applied);
 cJSON_AddNumberToObject(status,"shown",state==CB_READER_CUSTOM?applied:0);
 cJSON_AddStringToObject(status,"state",states[state]);
}
#endif
bool cb_books_can_receive_locked(const char *id){for(unsigned i=0;i<count;i++)if(!strcmp(shelf[i].id,id))return true;return count<=shelf_capacity;}
void cb_books_status(cJSON *out){cJSON *j=cJSON_AddObjectToObject(out,"reading");cJSON_AddNumberToObject(j,"books",count);cJSON_AddStringToObject(j,"fontState",cb_raw_font_state());cJSON_AddStringToObject(j,"localImport",cb_raw_status());cJSON_AddStringToObject(j,"transferState",transfer_state);cJSON_AddStringToObject(j,"error",transfer_error);cJSON_AddNumberToObject(j,"receivedBytes",received);
 cJSON_AddNumberToObject(j,"shelfCapacity",shelf_capacity);
 cJSON_AddNumberToObject(j,"shelfUsed",count?count-1:0);
#ifdef CB_BOARD_V3_NON_TOUCH
 cJSON_AddBoolToObject(j,"sharpFontReady",cb_raw_sharp_font_ready());
 const unsigned shown_pixels=sharp_visible;
 cJSON_AddBoolToObject(j,"sharpTextShown",shown_pixels!=0);
 if(shown_pixels)cJSON_AddNumberToObject(j,"sharpTextPixels",shown_pixels);
#endif
 cb_books_diagnostics(j);
}

void cb_books_error_frame(uint8_t *frame,cb_page_t *page,char *revision){
 (void)paint_template(frame,cb_reading_error_rle,sizeof(cb_reading_error_rle));memset(page,0,sizeof(*page));
 page->page=CB_HOME;page->detail=-1;strcpy(page->id,"reading_error");revision[0]=0;
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_books_usb_reader_timing(cJSON *out){
 cJSON_AddNumberToObject(out,"readerManifestMs",manifest_ms);
 cJSON_AddNumberToObject(out,"readerPageAssetMs",page_asset_ms);
 cJSON_AddNumberToObject(out,"readerSidecarMs",sidecar_ms);
}
#endif
void cb_books_diagnostics(cJSON *out){
#ifdef CB_BOARD_V3_NON_TOUCH
 cJSON_AddNumberToObject(out,"readerKeyWaitMs",key_wait_ms);
 cJSON_AddNumberToObject(out,"readerPageLoadMs",page_load_ms);
 cJSON_AddNumberToObject(out,"readerGlyphMs",glyph_ms);
#endif
 cJSON_AddStringToObject(out,"readerState",reader_failed?"error":mode==1?"shelf":mode==2?"reading":mode==3?"contents":mode==4?"menu":mode==5?"info":mode==6?"nearby":"inactive");
 cJSON_AddStringToObject(out,"readerError",reader_error);cJSON_AddStringToObject(out,"readerDecodeStage",reader_stage);
 cJSON_AddNumberToObject(out,"readerInputBytes",reader_input);cJSON_AddNumberToObject(out,"readerOutputBytes",reader_output);
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 cJSON_AddStringToObject(out,"readerShownBookId",reading_visible?last_reading.book_id:"");cJSON_AddStringToObject(out,"readerShownVersion",reading_visible?last_reading.book_version:"");
 if(reading_visible)cJSON_AddNumberToObject(out,"readerShownPage",last_reading.book_page);else cJSON_AddNullToObject(out,"readerShownPage");
 if(reading_visible)cJSON_AddNumberToObject(out,"readerShownNotes",shown_notes);
 cJSON_AddBoolToObject(out,"readingContextUnavailable",reading_visible&&(!shown_reading||!cb_reading_valid(shown_reading)));
 cJSON_AddNumberToObject(out,"readerShownSequence",shown_sequence);xSemaphoreGive(cb_lock);
 if(last_action_ms)cJSON_AddNumberToObject(out,"lastActionAgeMs",cb_now()-last_action_ms);else cJSON_AddNullToObject(out,"lastActionAgeMs");
 cJSON_AddStringToObject(out,"lastActionResult",last_action_result);
}

bool cb_books_reading_text(void){return mode==2;}
bool cb_books_fullscreen(void){
#ifdef CB_BOARD_V3_NON_TOUCH
 return reader_fullscreen;
#else
 return false;
#endif
}

static unsigned gesture_page_locked(void){
 if(mode!=2||!reading_visible||capture_suspended||reader_failed||download||selected>=count||
    cb_selected!=CB_READING||cb_display_requested!=-1||!cb_tools_shake_allowed_locked())return 0;
 const book_t *book=&shelf[selected];
 return book->page==last_reading.book_page&&!strcmp(book->id,last_reading.book_id)&&
        !strcmp(book->version,last_reading.book_version)?shown_sequence:0;
}

unsigned cb_books_gesture_page(void){
 if(!cb_books_reading_text()||xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return 0;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 const unsigned shown=gesture_page_locked();
 xSemaphoreGive(cb_lock);xSemaphoreGive(cb_fs_lock);
 return shown;
}

bool cb_books_gesture_turn(unsigned shown,int direction){
 if(!shown||xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return false;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 const bool turned=shown==gesture_page_locked()&&turn_page(&shelf[selected],direction);
 if(turned){cb_display_requested=CB_READING;cb_display_motion_activity_locked();}
 xSemaphoreGive(cb_lock);xSemaphoreGive(cb_fs_lock);
 return turned;
}
