#include "mindshell_choice.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static void seed(cb_text_card_t *s,unsigned cp){uint8_t b[77]={0};b[0]=cp;b[1]=cp>>8;b[2]=cp>>16;b[4]=cp<127?12:24;memset(b+5,0xaa,72);assert(cb_text_card_glyphs(s,b,77));}
static void paint(cb_choice_t *s,cb_text_card_t *g,uint8_t *f){assert(cb_choice_draw(s,g,f));cb_choice_shown(s);}
int main(void){
 cb_text_card_t *g=calloc(1,sizeof(*g));uint8_t *f=malloc(52272);assert(g&&f);for(unsigned c=32;c<127;c++)seed(g,c);seed(g,0x2026);
 const char *json="{\"version\":1,\"jobId\":\"job\",\"expectedRevision\":3,\"questionIndex\":0,\"questionCount\":1,\"questionToken\":\"msq_0123456789abcdef0123456789abcdef0123456789abcdef\",\"question\":\"Which direction?\",\"multiSelect\":false,\"options\":[{\"label\":\"AI first\"},{\"label\":\"AI second\"},{\"label\":\"AI third\"},{\"label\":\"AI fourth remains available\"}]}";
 cJSON *v=cJSON_Parse(json);cb_choice_t s={0};assert(cb_choice_accept(&s,v,"record"));
 assert(cb_choice_key(&s,"action")==CB_CHOICE_REDRAW&&!s.pending);paint(&s,g,f);
 cb_choice_key(&s,"right");assert(cb_choice_key(&s,"action")==CB_CHOICE_REDRAW&&!s.pending);paint(&s,g,f);
 /* Four suggestions precede the voice row. Return to the fourth suggestion
    after checking voice so it is submitted only while actually displayed. */
 for(unsigned i=0;i<3;i++)cb_choice_key(&s,"right");
 paint(&s,g,f);cb_choice_key(&s,"action");assert(s.voice&&!s.pending);
 cb_context_t voice={0};strcpy(voice.revision,"msq_0123456789abcdef0123456789abcdef0123456789abcdef");cb_choice_voice_context(&s,&voice);assert(strstr(voice.revision,"~00000000"));
 cb_choice_key(&s,"left");paint(&s,g,f);assert(cb_choice_key(&s,"action")==CB_CHOICE_SUBMIT);
 cJSON *r=cb_choice_request(&s,"operation");assert(cJSON_GetArrayItem(cJSON_GetObjectItem(r,"selected"),0)->valueint==3);cJSON_Delete(r);
 cb_choice_result(&s,false,false);paint(&s,g,f);assert(cb_choice_key(&s,"action")==CB_CHOICE_SUBMIT);cb_choice_result(&s,true,false);assert(s.submitted&&s.pending);
 cb_choice_clear(&s);cJSON_ReplaceItemInObject(v,"multiSelect",cJSON_CreateBool(true));assert(cb_choice_accept(&s,v,"record"));
 paint(&s,g,f);cb_choice_key(&s,"action");cb_choice_key(&s,"right");paint(&s,g,f);cb_choice_key(&s,"action");assert(s.selected==3);
 for(unsigned i=0;i<3;i++)cb_choice_key(&s,"right");
 paint(&s,g,f);cb_choice_key(&s,"action");assert(s.voice);
 cb_context_t context={0};strcpy(context.revision,"msq_0123456789abcdef0123456789abcdef0123456789abcdef");cb_choice_voice_context(&s,&context);assert(strstr(context.revision,"~00000003"));
 cb_choice_key(&s,"right");paint(&s,g,f);assert(cb_choice_key(&s,"action")==CB_CHOICE_SUBMIT);r=cb_choice_request(&s,"multi-operation");assert(cJSON_GetArraySize(cJSON_GetObjectItem(r,"selected"))==2);cJSON_Delete(r);
 cb_choice_key(&s,"back");assert(s.body&&!cb_choice_draw(&s,g,f));assert(cb_choice_key(&s,"back")==CB_CHOICE_NONE);cb_choice_key(&s,"action");assert(!s.body);
 assert(cb_choice_accept(&s,NULL,"record")&&!s.value);cJSON_Delete(v);
 v=cJSON_Parse("{\"version\":1,\"draftId\":\"draft\",\"expectedVersion\":2,\"questionToken\":\"vtq_0123456789abcdef0123456789abcdef0123456789abcdef\",\"question\":\"Which time?\",\"choices\":[{\"id\":\"am\",\"label\":\"Morning\",\"value\":\"09:00\"},{\"id\":\"pm\",\"label\":\"Afternoon\",\"value\":\"15:00\"}]}");
 assert(!cb_choice_accept(&s,v,"record")&&cb_choice_task_accept(&s,v,"record"));
 assert(cb_choice_key(&s,"action")==CB_CHOICE_REDRAW&&!s.pending);paint(&s,g,f);
 cb_choice_key(&s,"right");paint(&s,g,f);assert(cb_choice_key(&s,"action")==CB_CHOICE_SUBMIT);
 r=cb_choice_request(&s,"task-operation");assert(!cJSON_GetObjectItem(r,"jobId")&&!cJSON_GetObjectItem(r,"selected"));
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"operationId")),"task-operation"));
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"draftId")),"draft"));
 assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"choiceId")),"pm"));assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(r,"answer")),"15:00"));cJSON_Delete(r);
 cb_choice_result(&s,false,false);paint(&s,g,f);assert(cb_choice_key(&s,"action")==CB_CHOICE_SUBMIT);
 cb_choice_clear(&s);assert(cb_choice_task_accept(&s,v,"record"));cb_choice_key(&s,"right");cb_choice_key(&s,"right");paint(&s,g,f);cb_choice_key(&s,"action");assert(s.voice);
 strcpy(context.revision,"vtq_0123456789abcdef0123456789abcdef0123456789abcdef");cb_choice_voice_context(&s,&context);assert(!strchr(context.revision,'~'));
 cJSON_ReplaceItemInObject(v,"questionToken",cJSON_CreateString("msq_0123456789abcdef0123456789abcdef0123456789abcdef"));assert(!cb_choice_task_accept(&s,v,"record"));
 cb_choice_clear(&s);cJSON_Delete(v);cb_text_card_free(g);free(f);
 puts("PASS dynamic AI choices: shown-only confirmation, paging preserves fourth option, D voice, multi-select, custom mask, retry and body view");
}
