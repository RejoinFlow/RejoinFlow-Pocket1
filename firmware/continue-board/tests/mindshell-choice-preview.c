/* Actual native selector pixels with the same delivered glyphs as the device. */
#include "mindshell_choice.h"
#include "interaction.generated.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char **argv){
 assert(argc==5);FILE *file=fopen(argv[1],"rb");assert(file);char json[65536];size_t n=fread(json,1,sizeof(json)-1,file);json[n]=0;fclose(file);
 cJSON *v=cJSON_Parse(json);assert(v);cb_choice_t s={0};assert(cJSON_GetObjectItemCaseSensitive(v,"draftId")?cb_choice_task_accept(&s,v,"preview-recording"):cb_choice_accept(&s,v,"preview-recording"));
 cb_text_card_t *g=calloc(1,sizeof(*g));assert(g);file=fopen(argv[2],"rb");assert(file);uint8_t glyph[77];while(fread(glyph,1,77,file)==77)assert(cb_text_card_glyphs(g,glyph,77));fclose(file);
 uint8_t *frame=malloc(52272);assert(frame);memset(frame,255,52272);
 unsigned header=cJSON_GetObjectItemCaseSensitive(v,"draftId")?8:11;
 const uint8_t *runs=cb_ui_cards_rle[header];unsigned at=0;
 for(unsigned i=0;i+2<cb_ui_cards_size[header]&&at<154*66;i+=3){unsigned length=runs[i]|((unsigned)runs[i+1]<<8),copy=length;if(at+copy>154*66)copy=154*66-at;memset(frame+at,runs[i+2],copy);at+=length;}
 for(const char *step=argv[3];*step;step++){assert(cb_choice_draw(&s,g,frame));cb_choice_shown(&s);cb_choice_key(&s,*step=='R'?"right":*step=='L'?"left":"action");}
 assert(cb_choice_draw(&s,g,frame));file=fopen(argv[4],"wb");assert(file&&fwrite(frame,1,52272,file)==52272);fclose(file);
 cb_choice_clear(&s);cJSON_Delete(v);cb_text_card_free(g);free(frame);puts("Native choice frame rendered");
}
