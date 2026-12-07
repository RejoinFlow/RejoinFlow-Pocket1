#include "text_card.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void seed(cb_text_card_t *s,uint32_t c){uint8_t b[77];memset(b,255,sizeof(b));b[0]=c;b[1]=c>>8;b[2]=c>>16;b[3]=c>>24;b[4]=c<127?12:24;assert(cb_text_card_glyphs(s,b,77));}
static char *read_text(const char *path){FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);rewind(f);char *s=calloc(1,n+1);assert(s&&fread(s,1,n,f)==(size_t)n);fclose(f);return s;}
static cJSON *rich_metadata(void){cJSON *value=cJSON_CreateObject();assert(value);cJSON_AddNumberToObject(value,"version",1);assert(cJSON_AddArrayToObject(value,"rows"));return value;}
static cJSON *rich_row(cJSON *value,unsigned start,unsigned end,const char *kind,unsigned indent){cJSON *row=cJSON_CreateObject();assert(row);cJSON_AddNumberToObject(row,"start",start);cJSON_AddNumberToObject(row,"end",end);cJSON_AddStringToObject(row,"kind",kind);cJSON_AddNumberToObject(row,"indent",indent);assert(cJSON_AddArrayToObject(row,"bold"));assert(cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(value,"rows"),row));return row;}
static void bold_range(cJSON *row,unsigned start,unsigned end){cJSON *range=cJSON_CreateObject();assert(range);cJSON_AddNumberToObject(range,"start",start);cJSON_AddNumberToObject(range,"end",end);assert(cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(row,"bold"),range));}
static void rejected_rich(cb_text_card_t *s,cJSON *value){unsigned pages=s->pages;char text[CB_TEXT_CAP+1];strcpy(text,s->text);assert(!cb_text_card_rich(s,value)&&!s->rich&&!s->rich_rows&&!s->rich_bold);assert(s->pages==pages&&!strcmp(s->text,text));cJSON_Delete(value);}
static void assert_body_contrast(cb_text_card_t *s,unsigned y){
 enum {FRAME_BYTES=792*66};
 uint8_t *normal=malloc(FRAME_BYTES),*weighted=malloc(FRAME_BYTES);
 assert(normal&&weighted);
 memset(normal,0xaa,FRAME_BYTES);memset(weighted,0xaa,FRAME_BYTES);
 unsigned revision=s->revision,page=s->page,pages=s->pages;
 assert(cb_text_card_draw(s,normal)&&cb_text_card_draw_annotation(s,weighted));
 assert(s->revision==revision&&s->page==page&&s->pages==pages);
#ifdef CB_BOARD_V3_NON_TOUCH
 /* V3 regular and annotation text use the same contrast. Only Han gets
    added ink. The punctuation, ASCII and one-pixel hole stay open. */
 static const unsigned black[]={52,54,55,58,59,74,75,76,78,82,98,99,100,102,106,112,114,118};
 unsigned next=0;
 for(unsigned x=52;x<124;x++){
  bool black_pixel=next<sizeof(black)/sizeof(black[0])&&x==black[next];
  assert(!(normal[y*66+x/8]&(0x80u>>(x%8)))==black_pixel);
  next+=black_pixel;
 }
 assert(next==sizeof(black)/sizeof(black[0]));
#else
 /* Only add x=55,59 in the CJK cell. The one-pixel gap at x=53,
    right edge, neighboring comma/ASCII, and all non-body ink stay exact. */
 for(unsigned x=55;x<=59;x+=4)normal[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
#endif
 assert(!memcmp(normal,weighted,FRAME_BYTES));
 free(weighted);free(normal);
}

static void check_body_contrast(void){
 cb_text_card_t *s=calloc(1,sizeof(*s));assert(s);
 cb_text_card_reset(s);
 const uint32_t codes[]={0x4e2d,0xff0c,'A','1',' ','/'};
 for(unsigned i=0;i<sizeof(codes)/sizeof(codes[0]);i++){
  uint32_t code=codes[i];
  uint8_t glyph[77]={(uint8_t)code,(uint8_t)(code>>8),(uint8_t)(code>>16),(uint8_t)(code>>24),
                     code<127?12:24,0xa2,0,3};
  assert(cb_text_card_glyphs(s,glyph,sizeof(glyph)));
 }
 const char text[]="\xe4\xb8\xad\xef\xbc\x8c" "A1";
 assert(cb_text_card_context(s,"",""));
 assert(cb_text_card_update(s,text,1,0,false));
 uint8_t spark[CB_SPARK_TEXT_ROWS*66];
 assert(cb_text_card_spark_excerpt(s,spark));
 assert(spark[5]!=255&&spark[0]==255&&spark[sizeof(spark)-1]==255);
 assert(s->revision==1&&!s->final&&!strcmp(s->text,text));
 assert_body_contrast(s,234);
 assert(cb_text_card_update(s,text,2,0,true));
 assert_body_contrast(s,234);
 assert(cb_text_card_document(s,"",text,0,1,0,true));
 cJSON *rich=rich_metadata();rich_row(rich,0,strlen(text),"paragraph",0);
 assert(cb_text_card_rich(s,rich));cJSON_Delete(rich);
 assert_body_contrast(s,237);
 cb_text_card_free(s);
}

int main(int argc,char **argv){
 cb_text_card_t *s=calloc(1,sizeof(*s));assert(s);cb_text_card_reset(s);
 if(argc==7||argc==8||argc==9){
  bool compact_mode=argc==8&&!strncmp(argv[7],"compact",7);
  bool followup=argc==8&&(!strcmp(argv[7],"followup")||!strcmp(argv[7],"compact-followup"));
  if(compact_mode)s->layout_version=2;
  s->ask=followup||(argc==8&&!strcmp(argv[7],"ask"));
  FILE *f=fopen(argv[1],"rb");assert(f);uint8_t glyph[77];while(fread(glyph,1,77,f)==77)assert(cb_text_card_glyphs(s,glyph,77));fclose(f);
  char *title=read_text(argv[2]),*previous=read_text(argv[3]),*text=read_text(argv[4]);
  if(followup){assert(cb_text_card_context(s,title,""));assert(cb_text_card_update(s,previous,1,0,true));assert(cb_text_card_continue(s));assert(cb_text_card_context(s,title,""));}
  else assert(cb_text_card_context(s,title,previous));
  assert(cb_text_card_update(s,text,1,0,false));s->page=!strcmp(argv[6],"last")?s->pages-1:(unsigned)atoi(argv[6]);assert(s->page<s->pages);
  if(argc==9){char *metadata=read_text(argv[8]);cJSON *rich=cJSON_Parse(metadata);assert(rich&&cb_text_card_rich(s,rich));cJSON_Delete(rich);free(metadata);}
  uint8_t frame[52272];memset(frame,255,sizeof(frame));assert(cb_text_card_draw(s,frame));f=fopen(argv[5],"wb");assert(f&&fwrite(frame,1,sizeof(frame),f)==sizeof(frame));fclose(f);printf("pages=%u glyphs=%u cacheBytes=%zu\n",s->pages,s->glyph_count,sizeof(*s));free(title);free(previous);free(text);cb_text_card_free(s);return 0;
 }
 for(unsigned c=32;c<127;c++){seed(s,c);}
 seed(s,0x4e2d);seed(s,0x6587);
 assert(!cb_text_card_update(s,"early",1,0,false));
 assert(cb_text_card_context(s,"Title",""));assert(!cb_text_card_context(s,"Other",""));
 assert(!cb_text_card_update(s,"\xf0\x80\x80\x80",1,0,false));assert(!cb_text_card_update(s,"\xe4",1,0,false));
 assert(!cb_text_card_update(s,"\xed\xa0\x80",1,0,false));assert(!cb_text_card_update(s,"\x01",1,0,false));
 assert(cb_text_card_update(s,"original",1,0,false));assert(cb_text_card_update(s,"correction",2,0,false));assert(!strcmp(s->text,"correction"));
 assert(!cb_text_card_update(s,"late",1,0,false));assert(!cb_text_card_update(s,"late",2,0,false));
 char long_text[10000];memset(long_text,'a',sizeof(long_text)-1);long_text[sizeof(long_text)-1]=0;
 assert(cb_text_card_update(s,long_text,3,0,false));assert(s->pages>20&&s->page==s->pages-1);
 assert(cb_text_card_key(s,false));unsigned page=s->page;assert(!s->follow);long_text[80]='b';assert(cb_text_card_update(s,long_text,4,0,false));assert(s->page==page);
 uint8_t frame[52272];memset(frame,0xaa,sizeof(frame));assert(cb_text_card_draw(s,frame));for(unsigned i=0;i<154*66;i++)assert(frame[i]==0xaa);for(unsigned i=680*66;i<sizeof(frame);i++)assert(frame[i]==0xaa);
 assert(cb_text_card_update(s,"中文",5,0,true));assert(!cb_text_card_update(s,"changed",6,0,false));assert(s->page==0&&s->pages==1);
 uint8_t bad[77]={0};assert(!cb_text_card_glyphs(s,bad,77));assert(!cb_text_card_glyphs(s,bad,76));
 cb_text_card_reset(s);assert(!s->revision&&!s->glyph_count&&s->follow);assert(!cb_text_card_draw(s,frame));
 // Local Action intent excludes old-server preceding text; note still appends.
 cb_text_card_reset(s);for(unsigned c=32;c<127;c++)seed(s,c);s->ask=true;
 assert(cb_text_card_context(s,"Question","original note must remain separate"));
 assert(!s->previous[0]);assert(cb_text_card_update(s,"why?",1,0,true));assert(s->pages==1);
 cb_text_card_reset(s);for(unsigned c=32;c<127;c++)seed(s,c);
 assert(!s->ask&&cb_text_card_context(s,"Note","original note"));assert(!strcmp(s->previous,"original note"));
 cb_text_card_reset(s);for(unsigned c=32;c<127;c++)seed(s,c);
 seed(s,0x5f55);seed(s,0x97f3);seed(s,0x4e2d);
 assert(cb_text_card_context(s,"录音中",""));assert(!strcmp(s->title,"Spark"));
 assert(cb_text_card_update(s,"finished text",1,0,true));
 unsigned retained_glyphs=s->glyph_count;
 assert(cb_text_card_continue(s)&&!strcmp(s->previous,"finished text")&&!s->text[0]);
 assert(s->ask&&!s->context&&!s->final&&s->glyph_count==retained_glyphs);
 assert(cb_text_card_context(s,"Question","unrelated note is ignored"));
 assert(cb_text_card_update(s,"follow-up",1,0,true));
 assert(!strcmp(s->previous,"finished text")&&s->page==s->pages-1);
 assert(cb_text_card_continue(s)&&!strcmp(s->previous,"finished text\nfollow-up"));
 // Retaining a long conversation never cuts a UTF-8 codepoint or exceeds
 // the existing previous-text buffer, including its separating newline.
 memset(s->previous,'p',CB_TEXT_PREVIOUS);s->previous[CB_TEXT_PREVIOUS]=0;
 s->context=true;strcpy(s->text,"\xe4\xb8\xad\xe6\x96\x87");
 assert(cb_text_card_continue(s)&&strlen(s->previous)==CB_TEXT_PREVIOUS);
 assert(!strcmp(s->previous+CB_TEXT_PREVIOUS-7,"\n\xe4\xb8\xad\xe6\x96\x87"));
 for(unsigned i=0;i<4803;i+=3)memcpy(s->text+i,"\xe4\xb8\xad",3);
 s->text[4803]=0;s->context=true;
 assert(cb_text_card_continue(s)&&strlen(s->previous)==CB_TEXT_PREVIOUS);
 assert((unsigned char)s->previous[0]==0xe4&&s->previous[CB_TEXT_PREVIOUS]==0);

 // Full document windows preserve absolute positions beyond the local cache.
 cb_text_card_reset(s);for(unsigned c=32;c<127;c++)seed(s,c);s->layout_version=2;
 char compact[256]="";for(unsigned i=0;i<16;i++)strcat(compact,i==15?"line":"line\n");
 assert(cb_text_card_document(s,"Conversation",compact,0,1,0,true)&&s->pages==1);
 memset(frame,0xaa,sizeof(frame));assert(cb_text_card_draw(s,frame));
 bool lower_text=false;for(unsigned i=680*66;i<728*66;i++)if(frame[i]!=255)lower_text=true;
 assert(lower_text);for(unsigned i=780*66;i<sizeof(frame);i++)assert(frame[i]==0xaa);
 cb_text_card_reset(s);for(unsigned c=32;c<127;c++)seed(s,c);
 char window[2048]="";for(unsigned i=0;i<88;i++)strcat(window,i==87?"line":"line\n");
 assert(cb_text_card_document(s,"Conversation",window,40,80,44,false));
 assert(s->document&&s->first_page==40&&s->pages==80&&s->page==44);
 assert(cb_text_card_draw(s,frame));
 assert(!cb_text_card_document(s,"Conversation",window,40,80,48,false));
 assert(cb_text_card_document(s,"Conversation","question\nAI answer",0,1,0,true));
 assert(strstr(s->text,"question")&&strstr(s->text,"AI answer"));
 // Metadata may style text, but cannot change page windows or address bytes
 // inside a UTF-8 character, overlap emphasis or write outside the card.
 assert(cb_text_card_document(s,"Conversation","Title\nplain\nquote",0,1,0,true));
 const char *json="{\"version\":1,\"rows\":[{\"start\":0,\"end\":5,\"kind\":\"heading\",\"indent\":0,\"bold\":[]},{\"start\":6,\"end\":11,\"kind\":\"paragraph\",\"indent\":0,\"bold\":[{\"start\":6,\"end\":11}]},{\"start\":12,\"end\":17,\"kind\":\"quote\",\"indent\":18,\"bold\":[]}]}";
 cJSON *rich=cJSON_Parse(json);assert(rich&&cb_text_card_rich(s,rich)&&s->rich&&s->rich_rows==3);
 uint8_t styled[52272],plain[52272];memset(styled,255,sizeof(styled));memset(plain,255,sizeof(plain));assert(cb_text_card_draw(s,styled));
 assert(cb_text_card_rich(s,NULL)&&!s->rich&&cb_text_card_draw(s,plain));assert(memcmp(styled,plain,sizeof(styled)));
 cJSON *row=cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(rich,"rows"),1);
 cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(row,"start"),5);assert(!cb_text_card_rich(s,rich)&&!s->rich);cJSON_Delete(rich);
 seed(s,0x4e2d);seed(s,0x6587);assert(cb_text_card_document(s,"Conversation","中文",0,1,0,true));
 rich=cJSON_Parse("{\"version\":1,\"rows\":[{\"start\":0,\"end\":6,\"kind\":\"paragraph\",\"indent\":0,\"bold\":[{\"start\":1,\"end\":6}]}]}");assert(!cb_text_card_rich(s,rich));cJSON_Delete(rich);
 rich=cJSON_Parse("{\"version\":1,\"rows\":[{\"start\":0,\"end\":6,\"kind\":\"heading\",\"indent\":0,\"bold\":[]}]} ");assert(cb_text_card_rich(s,rich));cJSON_Delete(rich);
 // Overlapping emphasis must not leave a partially active style or change text.
 assert(cb_text_card_document(s,"Conversation","plain",0,1,0,true));
 rich=rich_metadata();row=rich_row(rich,0,5,"paragraph",0);bold_range(row,0,3);bold_range(row,2,5);rejected_rich(s,rich);
 // A row that fits normal advances need not fit 5/4-scale heading advances.
 char wide_heading[30];memset(wide_heading,'a',29);wide_heading[29]=0;
 assert(cb_text_card_document(s,"Conversation",wide_heading,0,1,0,true));
 rich=rich_metadata();rich_row(rich,0,29,"heading",0);rejected_rich(s,rich);
 rich=rich_metadata();rich_row(rich,0,29,"paragraph",0);assert(cb_text_card_rich(s,rich));cJSON_Delete(rich);
 // 408px is valid at full width but exceeds both indented row widths.
 char wide_indent[35];memset(wide_indent,'a',34);wide_indent[34]=0;
 assert(cb_text_card_document(s,"Conversation",wide_indent,0,1,0,true));
 const unsigned indents[]={18,24};
 for(unsigned i=0;i<2;i++){rich=rich_metadata();rich_row(rich,0,34,"quote",indents[i]);rejected_rich(s,rich);}
 rich=rich_metadata();rich_row(rich,0,34,"paragraph",0);assert(cb_text_card_rich(s,rich));cJSON_Delete(rich);
 // Isolate the 88-row cap: this non-document text really has 89 rows/pages.
 cb_text_card_reset(s);for(unsigned c=32;c<127;c++)seed(s,c);
 char too_many[512]="";for(unsigned i=0;i<89;i++)strcat(too_many,i==88?"line":"line\n");
 assert(cb_text_card_context(s,"Conversation","")&&cb_text_card_update(s,too_many,1,0,true)&&s->pages==9);
 rich=rich_metadata();for(unsigned i=0;i<89;i++)rich_row(rich,i*5,i*5+4,"paragraph",0);rejected_rich(s,rich);
 // A valid eight-page window uses local window pages, not its global total.
 assert(cb_text_card_document(s,"Conversation",window,40,80,44,true));
 rich=rich_metadata();for(unsigned i=0;i<88;i++)rich_row(rich,i*5,i*5+4,"paragraph",0);assert(cb_text_card_rich(s,rich)&&s->rich_rows==88&&s->pages==80);cJSON_Delete(rich);
 // The one-row metadata exactly partitions text but cannot remove preceding
 // context pages. This exercises page mismatch independently of bad offsets.
 cb_text_card_reset(s);for(unsigned c=32;c<127;c++)seed(s,c);
 assert(cb_text_card_context(s,"Conversation",window)&&cb_text_card_update(s,"plain",1,0,true)&&s->pages>1);
 rich=rich_metadata();rich_row(rich,0,5,"paragraph",0);rejected_rich(s,rich);
 puts("text-card rich negatives: overlapping bold, heading/indent width, 89 rows and page mismatch rejected; 88-row global window accepted");
 check_body_contrast();
 cb_text_card_free(s);puts("text-card: UTF-8, revisions, correction, final lock, pagination, history, bounds, malformed glyphs passed");return 0;
}
