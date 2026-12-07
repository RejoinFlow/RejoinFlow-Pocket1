#include "ui_locale.h"
#include "text_card.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
#ifndef CB_TEXT_ALLOC
#ifdef ESP_PLATFORM
#define CB_TEXT_ALLOC(n) heap_caps_malloc((n),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)
#else
#define CB_TEXT_ALLOC(n) malloc(n)
#endif
#endif
/* Portable renderer: owns only canonical body y=154..679. Glyph blocks are
 * task-only, bounded and PSRAM-only on hardware; no I/O or sampling locks. */
static bool cp_valid(uint32_t c){return c>=32&&c<=0x10ffff&&!(c>=0xd800&&c<=0xdfff);}
static bool next(const char **p,uint32_t *cp){
 const unsigned char *s=(const unsigned char *)*p;unsigned c=*s++,n;uint32_t v,min;
 if(c<128){*cp=c;*p=(const char *)s;return true;}
 if(c>=0xc2&&c<=0xdf){n=1;v=c&31;min=128;}else if(c>=0xe0&&c<=0xef){n=2;v=c&15;min=2048;}else if(c>=0xf0&&c<=0xf4){n=3;v=c&7;min=65536;}else return false;
 while(n--){if((*s&0xc0)!=0x80)return false;v=(v<<6)|(*s++&63);}
 if(v<min||!cp_valid(v))return false;
 *cp=v;*p=(const char *)s;return true;
}
static cb_text_glyph_t *glyph_at(cb_text_card_t *s,unsigned n){return &s->glyphs[n/CB_TEXT_GLYPH_BLOCK][n%CB_TEXT_GLYPH_BLOCK];}
static cb_text_glyph_t *find(cb_text_card_t *s,uint32_t code){
 unsigned slot=(code*2654435761u)&16383;
 for(unsigned i=0;i<16384;i++,slot=(slot+1)&16383){unsigned n=s->lookup[slot];if(!n)return NULL;if(glyph_at(s,n-1)->code==code)return glyph_at(s,n-1);}return NULL;
}
void cb_text_card_reset(cb_text_card_t *s){
 if(!s)return;
 for(unsigned i=0;i<CB_TEXT_GLYPHS/CB_TEXT_GLYPH_BLOCK;i++)free(s->glyphs[i]);
 memset(s,0,sizeof(*s));s->follow=true;s->pages=1;
}
void cb_text_card_free(cb_text_card_t *s){if(s){cb_text_card_reset(s);free(s);}}
bool cb_text_card_clone(cb_text_card_t *dst,const cb_text_card_t *src){
 if(!dst||!src)return false;
 if(dst==src)return true;
 cb_text_card_reset(dst);*dst=*src;memset(dst->glyphs,0,sizeof(dst->glyphs));
 for(unsigned i=0;i<CB_TEXT_GLYPHS/CB_TEXT_GLYPH_BLOCK;i++)if(src->glyphs[i]){
  dst->glyphs[i]=CB_TEXT_ALLOC(CB_TEXT_GLYPH_BLOCK*sizeof(cb_text_glyph_t));
  if(!dst->glyphs[i]){cb_text_card_reset(dst);return false;}
  memcpy(dst->glyphs[i],src->glyphs[i],CB_TEXT_GLYPH_BLOCK*sizeof(cb_text_glyph_t));
 }
 return true;
}
bool cb_text_card_glyphs(cb_text_card_t *s,const uint8_t *raw,size_t bytes){
 if(!bytes||bytes%77||bytes>128*77)return false;
 unsigned missing=0;
 for(size_t at=0;at<bytes;at+=77){
  uint32_t c=(uint32_t)raw[at]|((uint32_t)raw[at+1]<<8)|((uint32_t)raw[at+2]<<16)|((uint32_t)raw[at+3]<<24);
  if(!cp_valid(c)||(raw[at+4]!=12&&raw[at+4]!=24))return false;
  cb_text_glyph_t *g=find(s,c);
  if(g){if(g->advance!=raw[at+4]||memcmp(g->pixels,raw+at+5,72))return false;continue;}
  bool duplicate=false;
  for(size_t before=0;before<at;before+=77)if(!memcmp(raw+before,raw+at,4)){
   if(memcmp(raw+before+4,raw+at+4,73))return false;
   duplicate=true;break;
  }
  if(!duplicate)missing++;
 }
 if(s->glyph_count+missing>CB_TEXT_GLYPHS)return false;
 unsigned first=(s->glyph_count+CB_TEXT_GLYPH_BLOCK-1)/CB_TEXT_GLYPH_BLOCK;
 unsigned end=(s->glyph_count+missing+CB_TEXT_GLYPH_BLOCK-1)/CB_TEXT_GLYPH_BLOCK;
 for(unsigned i=first;i<end;i++){
  s->glyphs[i]=CB_TEXT_ALLOC(CB_TEXT_GLYPH_BLOCK*sizeof(cb_text_glyph_t));
  if(!s->glyphs[i]){for(unsigned j=first;j<i;j++){free(s->glyphs[j]);s->glyphs[j]=NULL;}return false;}
 }

 for(size_t at=0;at<bytes;at+=77){uint32_t c=(uint32_t)raw[at]|((uint32_t)raw[at+1]<<8)|((uint32_t)raw[at+2]<<16)|((uint32_t)raw[at+3]<<24);cb_text_glyph_t *g=find(s,c);if(g){if(g->advance!=raw[at+4]||memcmp(g->pixels,raw+at+5,72))return false;continue;}unsigned slot=(c*2654435761u)&16383;while(s->lookup[slot])slot=(slot+1)&16383;unsigned index=s->glyph_count++;g=glyph_at(s,index);g->code=c;g->advance=raw[at+4];memcpy(g->pixels,raw+at+5,72);s->lookup[slot]=(uint16_t)(index+1);}
 return true;
}
static bool text_valid(cb_text_card_t *s,const char *text,size_t cap){
 if(!text||strlen(text)>cap)return false;
 while(*text){uint32_t c;if(!next(&text,&c)||(c!=10&&(!cp_valid(c)||!find(s,c))))return false;}return true;
}
bool cb_text_card_context(cb_text_card_t *s,const char *title,const char *previous){
 if(s->context||!text_valid(s,title,CB_TEXT_TITLE)||!text_valid(s,previous,CB_TEXT_PREVIOUS))return false;
 if(!strcmp(title,"录音中")||!strcmp(title,"录音记录"))title=text_valid(s,"Spark",CB_TEXT_TITLE)?"Spark":"";
 strcpy(s->title,title);if(!s->ask)strcpy(s->previous,previous);s->context=true;return true;
}
bool cb_text_card_continue(cb_text_card_t *s){
 if(!s||!s->context||!s->text[0])return false;
 size_t length=strlen(s->text),offset=length>CB_TEXT_PREVIOUS?length-CB_TEXT_PREVIOUS:0;
 while(offset<length&&((unsigned char)s->text[offset]&0xc0)==0x80)offset++;
 length-=offset;
 size_t room=CB_TEXT_PREVIOUS-length;
 if(room&&s->previous[0]){
  size_t old=strlen(s->previous),start=old>=room?old-room+1:0;
  while(start<old&&((unsigned char)s->previous[start]&0xc0)==0x80)start++;
  memmove(s->previous,s->previous+start,old-start+1);
 }else s->previous[0]=0;
 size_t kept=strlen(s->previous);
 if(kept)s->previous[kept++]='\n';
 strcpy(s->previous+kept,s->text+offset);s->text[0]=0;
 s->context=s->final=s->document=s->rich=false;s->ask=s->follow=true;
 s->revision=s->page=s->pages=s->omitted=s->first_page=s->window_pages=s->rich_rows=s->rich_bold=0;
 return true;
}
static unsigned page_rows(const cb_text_card_t *s){return s->layout_version==2?16:11;}
static unsigned leading(const cb_text_card_t *s){return s->layout_version==2?30:34;}
static void pixel(uint8_t *f,unsigned x,unsigned y){if(x<528&&y>=154&&y<780)f[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));}
static void line(uint8_t *f,unsigned x,unsigned y,unsigned w){for(unsigned i=0;i<w;i++)pixel(f,x+i,y);}
typedef enum { INK_REGULAR, INK_BOLD, INK_HAN_CONTRAST } ink_weight_t;
#ifdef CB_BOARD_V3_NON_TOUCH
#define INK_BODY INK_HAN_CONTRAST
#else
#define INK_BODY INK_REGULAR
#endif
static bool glyph_ink(const uint8_t *row,unsigned column){return row[column/8]&(0x80u>>(column%8));}
static bool han_ideograph(uint32_t code){
 return (code>=0x3400&&code<=0x4dbf)||(code>=0x4e00&&code<=0x9fff)||
        (code>=0xf900&&code<=0xfaff)||(code>=0x20000&&code<=0x323af);
}
static void glyph_pixel(uint8_t *f,unsigned x,unsigned y,unsigned origin){
 if(origin){
  if(x<528&&y>=origin&&y-origin<CB_SPARK_TEXT_ROWS)
   f[(y-origin)*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
 }else pixel(f,x,y);
}
static void draw_with_origin(cb_text_glyph_t *g,uint8_t *f,unsigned x,unsigned y,ink_weight_t weight,unsigned origin){
 if(!g||!f)return;
 const bool strengthen=weight==INK_HAN_CONTRAST&&han_ideograph(g->code);
 for(unsigned dy=0;dy<24;dy++){
  const uint8_t *row=g->pixels+dy*3;
  for(unsigned dx=0;dx<g->advance;dx++)if(glyph_ink(row,dx)){
   glyph_pixel(f,x+dx,y+dy,origin);
   /* Use the original row so added ink cannot close a one-pixel gap. */
   if(weight==INK_BOLD||(strengthen&&dx+2<g->advance&&!glyph_ink(row,dx+1)&&!glyph_ink(row,dx+2)))
    glyph_pixel(f,x+dx+1,y+dy,origin);
  }
 }
}
static void draw(cb_text_glyph_t *g,uint8_t *f,unsigned x,unsigned y,ink_weight_t weight){
 draw_with_origin(g,f,x,y,weight,0);
}
bool cb_text_card_label(cb_text_card_t *s,uint8_t *f,const char *text,unsigned left,unsigned top,unsigned width,unsigned rows,bool bold){
 if(!s||!f||!text||!rows||left<32||left+width>496||top<154||
    top+(rows-1)*34+24>(s->layout_version==2?780u:680u))return false;
 const ink_weight_t weight=bold?INK_BOLD:INK_BODY;
 unsigned x=0,row=0;
 while(*text){uint32_t c;if(!next(&text,&c))return false;if(c==10){row++;x=0;if(row>=rows)break;continue;}
  cb_text_glyph_t *g=find(s,c);if(!g)return false;
  if(x+g->advance>width){row++;x=0;}
  if(row>=rows)break;
  /* Reserve the final glyph for a visible truncation marker. Full text remains in Back's body view. */
  if(row+1==rows&&*text&&x+g->advance+24>width){draw(find(s,0x2026),f,left+x,top+row*34,weight);return true;}
  draw(g,f,left+x,top+row*34,weight);x+=g->advance;
 }
 return true;
}
bool cb_text_card_spark_excerpt(cb_text_card_t *card,uint8_t *frame){
 memset(frame,0xff,CB_SPARK_TEXT_ROWS*66);
 unsigned x=40,row=0;
 bool ink=false;
 for(const char *text=card->text;*text&&row<2;){
  uint32_t code;if(!next(&text,&code))break;
  if(code==10){if(x>40)row++;x=40;continue;}
  cb_text_glyph_t *glyph=find(card,code);
  if(!glyph)continue;
  if(x+glyph->advance>488){row++;x=40;}
  if(row>=2)break;
  if(row==1&&*text&&x+glyph->advance+24>488){
   draw_with_origin(find(card,0x2026),frame,x,188,INK_BODY,154);break;
  }
  draw_with_origin(glyph,frame,x,154+row*34,INK_HAN_CONTRAST,154);
  if(code!=32&&code!=0x3000)ink=true;
  x+=glyph->advance;
 }
 return ink;
}
/* Return occupied rows. Text snapshots replace the provisional passage; they
 * never append again when a provider revises a partial sentence. */
static bool closing(uint32_t c){return c==0x3002||c==0xff0c||c==0x3001||c==0xff01||c==0xff1f||c==0xff1a||c==0xff1b||c==0x201d||c==0x2019||c==0xff09||c==0x300b||c=='.'||c==','||c=='!'||c=='?'||c==')';}
static unsigned passage(cb_text_card_t *s,const char *text,uint8_t *f,unsigned row,unsigned page,ink_weight_t weight){
 unsigned x=0;bool used=false;
 for(;*text;){uint32_t c;if(!next(&text,&c))break;if(c==10){row++;x=0;used=false;continue;}cb_text_glyph_t *g=find(s,c);unsigned advance=g?g->advance:24;unsigned reserve=0;if(*text&&!closing(c)){const char *peek=text;uint32_t after;if(next(&peek,&after)&&closing(after)){cb_text_glyph_t *g2=find(s,after);reserve=g2?g2->advance:24;}}
 if(x&&(x+advance+reserve>424)){row++;x=0;used=false;}if(f&&row/page_rows(s)==page)draw(g,f,52+x,234+(row%page_rows(s))*leading(s),weight);x+=advance;used=true;}
 return row+(used?1:0);
}
static unsigned contents(cb_text_card_t *s,uint8_t *f,unsigned page,ink_weight_t body_weight){
 unsigned row=0;
 if(s->document)return passage(s,s->text,f,0,page,body_weight);
 if(s->previous[0]){row=passage(s,s->previous,f,row,page,INK_BODY);if(f&&row/page_rows(s)==page)line(f,52,226+(row%page_rows(s))*leading(s),424);row=passage(s,s->ask?CB_UI_QUESTION:CB_UI_APPEND,f,row,page,INK_BOLD);}
 if(s->omitted)row=passage(s,CB_UI_OMITTED,f,row,page,INK_BODY);
 row=passage(s,s->text,f,row,page,body_weight);return row?row:1;
}
static bool integer(const cJSON *j,const char *name,unsigned limit,unsigned *out){
 const cJSON *v=cJSON_GetObjectItemCaseSensitive(j,name);
 if(!cJSON_IsNumber(v)||v->valuedouble<0||v->valuedouble>limit||v->valuedouble!=(unsigned)v->valuedouble)return false;
 *out=(unsigned)v->valuedouble;return true;
}
static bool boundary(const char *text,unsigned at){return !((unsigned char)text[at]>=0x80&&((unsigned char)text[at]&0xc0)==0x80);}
bool cb_text_card_rich(cb_text_card_t *s,const cJSON *value){
 s->rich=false;s->rich_rows=s->rich_bold=0;
 if(!value)return true;
 unsigned version;
 const cJSON *rows=cJSON_GetObjectItemCaseSensitive(value,"rows");
 int count=cJSON_GetArraySize(rows);size_t length=strlen(s->text);
 if(!integer(value,"version",1,&version)||version!=1||!cJSON_IsArray(rows)||count<1||(unsigned)count>page_rows(s)*8||((unsigned)count+page_rows(s)-1)/page_rows(s)!=(s->document?s->window_pages:s->pages))return false;
 unsigned expected=0,total_bold=0;
 for(int i=0;i<count;i++){
  const cJSON *row=cJSON_GetArrayItem(rows,i),*bold=cJSON_GetObjectItemCaseSensitive(row,"bold");
  const char *kind=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row,"kind"));
  unsigned start,end,indent;int style=-1;
  const char *kinds[]={"paragraph","heading","list","quote","code"};
  for(unsigned k=0;k<5;k++)if(kind&&!strcmp(kind,kinds[k]))style=(int)k;
  if(style<0||!integer(row,"start",CB_TEXT_CAP,&start)||!integer(row,"end",CB_TEXT_CAP,&end)||!integer(row,"indent",24,&indent)||(indent!=0&&indent!=18&&indent!=24)||start!=expected||end<start||end>length||!boundary(s->text,start)||!boundary(s->text,end)||!cJSON_IsArray(bold))return false;
  unsigned width=0;const char *p=s->text+start;
  while(p<s->text+end){uint32_t c;if(!next(&p,&c)||c==10||p>s->text+end)return false;cb_text_glyph_t *g=find(s,c);if(!g)return false;width+=style==1?g->advance*5/4:g->advance;}
  if(width>424-indent)return false;
  int n=cJSON_GetArraySize(bold);if(n<0||n>255||total_bold+(unsigned)n>256)return false;
  cb_text_row_t result={.start=(uint16_t)start,.end=(uint16_t)end,.first_bold=(uint16_t)total_bold,.bold_count=(uint8_t)n,.kind=(uint8_t)style,.indent=(uint8_t)indent};
  unsigned prior=start;
  for(int b=0;b<n;b++){
   unsigned a,z;const cJSON *span=cJSON_GetArrayItem(bold,b);
   if(!integer(span,"start",CB_TEXT_CAP,&a)||!integer(span,"end",CB_TEXT_CAP,&z)||a<prior||a>=z||z>end||!boundary(s->text,a)||!boundary(s->text,z))return false;
   s->bold[total_bold++]=(cb_text_range_t){(uint16_t)a,(uint16_t)z};prior=z;
  }
  s->rows[i]=result;
  if(i+1<count){if(end>=length||s->text[end]!='\n')return false;expected=end+1;}else if(end!=length)return false;
 }
 s->rich=true;s->rich_rows=(unsigned)count;s->rich_bold=total_bold;return true;
}
static void rich_contents(cb_text_card_t *s,uint8_t *f,unsigned page,ink_weight_t body_weight){
 unsigned end=(page+1)*page_rows(s);if(end>s->rich_rows)end=s->rich_rows;
 for(unsigned n=page*page_rows(s);n<end;n++){
  cb_text_row_t *r=&s->rows[n];unsigned top=234+(n%page_rows(s))*leading(s),x=52+r->indent;
  if(r->kind==3)for(unsigned y=top;y<top+24;y++)for(unsigned dx=0;dx<2;dx++)pixel(f,52+dx,y);
  if(r->kind==4)for(unsigned y=top+2;y<top+24;y++)pixel(f,52,y);
  const char *p=s->text+r->start;
  while(p<s->text+r->end){
   unsigned offset=(unsigned)(p-s->text);uint32_t c;if(!next(&p,&c))break;cb_text_glyph_t *g=find(s,c);if(!g)break;
   bool bold=r->kind==1;
   for(unsigned b=r->first_bold;b<r->first_bold+r->bold_count;b++)if(offset>=s->bold[b].start&&offset<s->bold[b].end)bold=true;
   if(r->kind==1){
    unsigned advance=g->advance*5/4;
    for(unsigned dy=0;dy<30;dy++)for(unsigned dx=0;dx<advance;dx++){unsigned sx=dx*4/5,sy=dy*4/5;if(g->pixels[sy*3+sx/8]&(0x80u>>(sx%8))){pixel(f,x+dx,top+dy);if(bold)pixel(f,x+dx+1,top+dy);}}
    x+=advance;
   }else{draw(g,f,x,top+3,bold?INK_BOLD:body_weight);x+=g->advance;}
  }
 }
}
bool cb_text_card_update(cb_text_card_t *s,const char *text,unsigned revision,unsigned omitted,bool final){
 if(!s->context||!revision||revision<=s->revision||s->final||!text_valid(s,text,CB_TEXT_CAP))return false;
 strcpy(s->text,text);s->rich=false;s->rich_rows=s->rich_bold=0;s->revision=revision;s->omitted=omitted;s->final=final;s->pages=(contents(s,NULL,0,INK_REGULAR)+page_rows(s)-1)/page_rows(s);
 if(s->follow)s->page=s->pages-1;else if(s->page>=s->pages)s->page=s->pages-1;return true;
}
bool cb_text_card_key(cb_text_card_t *s,bool right){
 if(!s->revision)return false;
 if(right){if(s->page+1<s->pages){s->page++;s->follow=false;}else s->follow=true;}else {if(s->page)s->page--;s->follow=false;}return true;
}
void cb_text_card_outline(uint8_t *f){
 line(f,40,160,448);line(f,40,664,448);
 for(unsigned y=168;y<657;y++){pixel(f,32,y);pixel(f,496,y);}
 for(unsigned i=0;i<8;i++){pixel(f,40-i,160+i);pixel(f,488+i,160+i);pixel(f,40-i,664-i);pixel(f,488+i,664-i);}
}
static bool draw_card(cb_text_card_t *s,uint8_t *f,ink_weight_t body_weight){
 if(!s->revision)return false;
 memset(f+154*66,0xff,((s->layout_version==2?780:680)-154)*66);
 /* A reading surface needs hierarchy and a single divider, not a heavy box. */
 line(f,52,220,424);
 const char *t=s->ask&&text_valid(s,CB_UI_QUESTION,CB_TEXT_TITLE)?CB_UI_QUESTION:s->title;unsigned x=52;
 while(*t){uint32_t c;if(!next(&t,&c))break;cb_text_glyph_t *g=find(s,c);if(c==10||!g||x+g->advance>476)break;draw(g,f,x,184,INK_BOLD);x+=g->advance;}
 unsigned local_page=s->document?s->page-s->first_page:s->page;
 if(s->rich)rich_contents(s,f,local_page,body_weight);else contents(s,f,local_page,body_weight);
 char number[32];snprintf(number,sizeof(number),"%u / %u",s->page+1,s->pages);x=476-(unsigned)strlen(number)*12;t=number;
 while(*t){draw(find(s,(unsigned char)*t++),f,x,s->layout_version==2?740:636,INK_REGULAR);x+=12;}
 return true;
}

bool cb_text_card_draw(cb_text_card_t *s,uint8_t *f){return draw_card(s,f,INK_BODY);}
bool cb_text_card_draw_annotation(cb_text_card_t *s,uint8_t *f){return draw_card(s,f,INK_HAN_CONTRAST);}

bool cb_text_card_document(cb_text_card_t *s,const char *title,const char *text,unsigned first,unsigned total,unsigned selected,bool final){
 if(!total||selected>=total||first>selected||!text_valid(s,title,CB_TEXT_TITLE)||!text_valid(s,text,CB_TEXT_CAP))return false;
 unsigned rows=passage(s,text,NULL,0,0,INK_REGULAR),count=(rows+page_rows(s)-1)/page_rows(s);if(!count||count>8||selected>=first+count||first+count>total)return false;
 strcpy(s->title,title);strcpy(s->text,text);s->previous[0]=0;s->context=true;s->document=true;s->ask=false;s->rich=false;s->rich_rows=s->rich_bold=0;
 s->first_page=first;s->window_pages=count;s->pages=total;s->page=selected;s->final=final;s->follow=false;s->revision=1;s->omitted=0;return true;
}
