/* Software pixels from the same native document consumer as the device. */
#include "text_card.h"
#include "interaction.generated.h"
#include "cJSON.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv){
 assert(argc==4);FILE *f=fopen(argv[1],"rb");assert(f);char json[65536];size_t n=fread(json,1,sizeof(json)-1,f);json[n]=0;fclose(f);cJSON *card=cJSON_Parse(json);assert(card);
 cb_text_card_t *s=calloc(1,sizeof(*s));assert(s);f=fopen(argv[2],"rb");assert(f);uint8_t glyph[77];while(fread(glyph,1,77,f)==77)assert(cb_text_card_glyphs(s,glyph,77));fclose(f);
 assert(cb_text_card_document(s,cJSON_GetStringValue(cJSON_GetObjectItem(card,"title")),cJSON_GetStringValue(cJSON_GetObjectItem(card,"text")),cJSON_GetNumberValue(cJSON_GetObjectItem(card,"firstPage")),cJSON_GetNumberValue(cJSON_GetObjectItem(card,"totalPages")),cJSON_GetNumberValue(cJSON_GetObjectItem(card,"page")),true));
 uint8_t frame[52272];memset(frame,255,sizeof(frame));const uint8_t *runs=cb_ui_cards_rle[8];unsigned at=0;
 for(unsigned i=0;i+2<cb_ui_cards_size[8]&&at<154*66;i+=3){unsigned length=runs[i]|((unsigned)runs[i+1]<<8),copy=length;if(at+copy>154*66)copy=154*66-at;memset(frame+at,runs[i+2],copy);at+=length;}
 assert(cb_text_card_draw(s,frame));f=fopen(argv[3],"wb");assert(f&&fwrite(frame,1,sizeof(frame),f)==sizeof(frame));fclose(f);cb_text_card_free(s);cJSON_Delete(card);return 0;
}
