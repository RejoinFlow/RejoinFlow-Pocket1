#include "mindshell_choice.h"
#include "ui_locale.h"
#include <stdio.h>
#include <stdlib.h>
static const char *str(const cJSON *o,const char *k){return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o,k));}
static unsigned count(const cb_choice_t *s){return (unsigned)cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(s->value,"options"));}
static bool multi(const cb_choice_t *s){return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(s->value,"multiSelect"));}
bool cb_choice_body_first(const cb_choice_t *s){
#ifdef CB_BOARD_V3_NON_TOUCH
 return s->value&&!str(s->value,"kind");
#else
 (void)s;return false;
#endif
}
static unsigned group_size(const cb_choice_t *s){return cb_choice_body_first(s)?4:3;}
static unsigned groups(const cb_choice_t *s){unsigned n=count(s),size=group_size(s);return n?(n+size-1)/size:1;}
static bool has_submit(const cb_choice_t *s){return multi(s)&&s->selected;}
static unsigned location(const cb_choice_t *s){
 return s->cursor<count(s)?s->cursor/group_size(s):groups(s)-1;
}
void cb_choice_clear(cb_choice_t *s){unsigned epoch=s->epoch+1;cJSON_Delete(s->value);memset(s,0,sizeof(*s));s->epoch=epoch;}
static bool token_ok(const char *s){if(!s||strlen(s)!=52||strncmp(s,"msq_",4))return false;for(unsigned i=4;i<52;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
bool cb_choice_accept(cb_choice_t *s,const cJSON *v,const char *record){
 if(!v){if(s->value)cb_choice_clear(s);return true;}
 const cJSON *options=cJSON_GetObjectItemCaseSensitive(v,"options"),*revision=cJSON_GetObjectItemCaseSensitive(v,"expectedRevision");
 const cJSON *index=cJSON_GetObjectItemCaseSensitive(v,"questionIndex"),*total=cJSON_GetObjectItemCaseSensitive(v,"questionCount");
 const char *job=str(v,"jobId"),*token=str(v,"questionToken"),*question=str(v,"question");
 if(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(v,"version"))!=1||!cb_id_valid(record)||!cb_id_valid(job)||!token_ok(token)||!question||strlen(question)>12000||!cJSON_IsArray(options)||cJSON_GetArraySize(options)>32||!cJSON_IsNumber(revision)||revision->valuedouble<1||revision->valuedouble>4294967295.0||revision->valuedouble!=(unsigned)revision->valuedouble)return false;
 if(!cJSON_IsNumber(total)||total->valuedouble<1||total->valuedouble>12||total->valuedouble!=(unsigned)total->valuedouble||!cJSON_IsNumber(index)||index->valuedouble<0||index->valuedouble>=total->valuedouble||index->valuedouble!=(unsigned)index->valuedouble||!cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(v,"multiSelect")))return false;
 const cJSON *o;cJSON_ArrayForEach(o,options){const char *label=str(o,"label");if(!label||!label[0]||strlen(label)>12000)return false;}
 if(s->value&&!strcmp(s->recording,record)&&!strcmp(str(s->value,"questionToken"),token)&&cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s->value,"expectedRevision"))==revision->valuedouble)return true;
 cJSON *copy=cJSON_Duplicate(v,true);if(!copy)return false;cb_choice_clear(s);s->value=copy;strcpy(s->recording,record);return true;
}
/* Task questions share the proven selection/draw state machine, but keep
 * their own token and request envelope. Never send them to MindShell. */
bool cb_choice_task_accept(cb_choice_t *s,const cJSON *v,const char *record){
 if(!v)return cb_choice_accept(s,NULL,record);
 const char *draft=str(v,"draftId"),*token=str(v,"questionToken"),*question=str(v,"question");
 const cJSON *version=cJSON_GetObjectItemCaseSensitive(v,"expectedVersion"),*choices=cJSON_GetObjectItemCaseSensitive(v,"choices");
 if(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(v,"version"))!=1||!cb_id_valid(record)||!cb_id_valid(draft)||!token||strlen(token)!=52||strncmp(token,"vtq_",4)||!question||strlen(question)>12000||!cJSON_IsNumber(version)||version->valuedouble<1||version->valuedouble>4294967295.0||version->valuedouble!=(unsigned)version->valuedouble||!cJSON_IsArray(choices)||cJSON_GetArraySize(choices)>32)return false;
 for(unsigned i=4;i<52;i++)if(!((token[i]>='0'&&token[i]<='9')||(token[i]>='a'&&token[i]<='f')))return false;
 const cJSON *o;cJSON_ArrayForEach(o,choices){const char *label=str(o,"label"),*id=str(o,"id");if(!label||!label[0]||strlen(label)>12000||!id||!id[0]||strlen(id)>=CB_ID)return false;}
 if(s->value&&!strcmp(s->recording,record)&&!strcmp(str(s->value,"questionToken"),token)&&cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s->value,"expectedRevision"))==version->valuedouble)return true;
 cJSON *copy=cJSON_CreateObject();if(!copy)return false;
 cJSON_AddStringToObject(copy,"kind","task");cJSON_AddStringToObject(copy,"jobId",draft);cJSON_AddStringToObject(copy,"questionToken",token);cJSON_AddStringToObject(copy,"question",question);cJSON_AddNumberToObject(copy,"expectedRevision",version->valuedouble);cJSON_AddNumberToObject(copy,"questionIndex",0);cJSON_AddNumberToObject(copy,"questionCount",1);cJSON_AddBoolToObject(copy,"multiSelect",false);
 cJSON *options=cJSON_Duplicate(choices,true);if(!options){cJSON_Delete(copy);return false;}cJSON_AddItemToObject(copy,"options",options);
 cb_choice_clear(s);s->value=copy;strcpy(s->recording,record);return true;
}
static void mark_focus(uint8_t *frame,unsigned y){
 /* A small edge marker keeps the option readable and limits the partial update. */
 for(unsigned row=y;row<y+24;row++)frame[row*66+5]&=0x0f;
}

bool cb_choice_draw(cb_choice_t *s,cb_text_card_t *glyphs,uint8_t *frame){
 if(!s->value||s->body)return false;
 bool body_first=cb_choice_body_first(s);
 memset(frame+154*66,255,((body_first&&glyphs->layout_version==2?780:680)-154)*66);

 const char *question=str(s->value,"question");
 if(s->pending||s->error){
  const char *status=s->error?CB_UI_CHOICE_RETRY:s->submitted?CB_UI_CHOICE_WAIT:CB_UI_CHOICE_SUBMITTING;
#ifdef CB_BOARD_V3_NON_TOUCH
  if(body_first&&s->submitted){
   static const char *const phases[]={CB_UI_CHOICE_WAIT,CB_UI_OC_REPLY_RUNNING,CB_UI_OC_REPLY_LOADING,CB_UI_OC_REPLY_FAILED};
   char elapsed[16];snprintf(elapsed,sizeof(elapsed),"%u s",s->elapsed);
   if(!cb_text_card_label(glyphs,frame,phases[s->reply],52,180,424,1,true)){
    memset(frame+180*66,255,24*66);
    (void)cb_text_card_label(glyphs,frame,s->reply==CB_CHOICE_REPLY_FAILED?"Failed":status,52,180,424,1,true);
   }
   (void)cb_text_card_label(glyphs,frame,elapsed,52,226,220,1,false);
   (void)cb_text_card_label(glyphs,frame,question,52,280,424,2,false);
   s->drawn=s->epoch;
   return true;
  }
#endif
  if(!cb_text_card_label(glyphs,frame,status,52,180,424,1,true)||
     !cb_text_card_label(glyphs,frame,question,52,232,424,2,false))return false;
  s->drawn=s->epoch;
  return true;
 }

 unsigned size=group_size(s),group=location(s),pages=groups(s),n=count(s),first=group*size;
 unsigned visible=n-first>size?size:n-first;
 unsigned qi=(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s->value,"questionIndex"));
 unsigned qn=(unsigned)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s->value,"questionCount"));
 bool counters=pages>1||qn>1;
 if(multi(s)&&!cb_text_card_label(glyphs,frame,CB_UI_CHOICE_MULTI,52,170,180,1,false))return false;
 if(counters){
  char page[48];
  if(qn>1&&pages>1)snprintf(page,sizeof(page),"%u/%u  %u/%u",qi+1,qn,group+1,pages);
  else if(qn>1)snprintf(page,sizeof(page),"%u/%u",qi+1,qn);
  else snprintf(page,sizeof(page),"%u/%u",group+1,pages);
  unsigned width=(unsigned)strlen(page)*12;
  if(!cb_text_card_label(glyphs,frame,page,476-width,170,width+12,1,false))return false;
 }
 if(body_first){
  if(!multi(s)&&!cb_text_card_label(glyphs,frame,CB_UI_CHOICE_PROMPT,52,170,180,1,true))return false;
  if(!cb_text_card_label(glyphs,frame,question,52,202,424,2,true))return false;
 }else if(!cb_text_card_label(glyphs,frame,question,52,multi(s)||counters?208:176,424,2,true))return false;

 const cJSON *options=cJSON_GetObjectItemCaseSensitive(s->value,"options");
 unsigned top=body_first?268:282,spacing=body_first?69:68;
 for(unsigned i=0;i<visible;i++){
  unsigned index=first+i,y=top+i*spacing;
  if(multi(s)&&!cb_text_card_label(glyphs,frame,s->selected&(1u<<index)?"[x]":"[ ]",52,y,48,1,false))return false;
  if(!cb_text_card_label(glyphs,frame,str(cJSON_GetArrayItem(options,(int)index),"label"),multi(s)?104:52,y,multi(s)?372:424,2,false))return false;
  if(s->cursor==index)mark_focus(frame,y);
 }
 if(group+1==pages){
  unsigned voice_top=top+visible*spacing;
  const char *voice=body_first&&s->voice?CB_UI_V3_OC_CHOICE_SPEAK:CB_UI_CHOICE_VOICE;
  if(!cb_text_card_label(glyphs,frame,voice,52,voice_top,424,1,false))return false;
  if(s->cursor==n)mark_focus(frame,voice_top);
  if(has_submit(s)){
   unsigned submit_top=voice_top+42;
   if(!cb_text_card_label(glyphs,frame,CB_UI_CHOICE_SEND,52,submit_top,424,1,false))return false;
   if(s->cursor==n+1)mark_focus(frame,submit_top);
  }
 }

 if(body_first){
  (void)cb_text_card_label(glyphs,frame,CB_UI_CHOICE_KEYS,52,634,424,1,false);
  s->drawn=s->epoch;return true;
 }
 const char *kind=str(s->value,"kind");
 bool task=kind&&!strcmp(kind,"task");
 const char *hint=CB_UI_CHOICE_KEYS;
 if(s->voice)hint=task?CB_UI_TASK_CHOICE_SPEAK:
#ifdef CB_BOARD_V3_NON_TOUCH
     CB_UI_V3_OC_CHOICE_SPEAK;
#else
     CB_UI_CHOICE_SPEAK;
#endif
 else if(multi(s)&&s->cursor<n)hint=s->selected&(1u<<s->cursor)?CB_UI_CHOICE_UNCHECK:CB_UI_CHOICE_CHECK;
 else if(has_submit(s)&&s->cursor==n+1)hint=CB_UI_CHOICE_SUBMIT;
 if(!cb_text_card_label(glyphs,frame,hint,52,626,424,1,false)){
  /* Older servers did not deliver the glyphs for the context-specific hints. */
  memset(frame+626*66,255,24*66);
  if(!cb_text_card_label(glyphs,frame,CB_UI_CHOICE_KEYS,52,626,424,1,false))return false;
 }
 s->drawn=s->epoch;
 return true;
}
void cb_choice_body_hint(const cb_choice_t *s,cb_text_card_t *glyphs,uint8_t *frame){
 if(!s->body||!cb_choice_body_first(s))return;
 const unsigned top=glyphs->layout_version==2?740:636;
 (void)cb_text_card_label(glyphs,frame,CB_UI_OC_CHOICE_SHORTCUT,52,top,220,1,true);
}
void cb_choice_body_drawn(cb_choice_t *s,bool end){
 if(!s->body||!cb_choice_body_first(s))return;
 s->drawn=s->epoch;s->body_end_drawn=end;
}
void cb_choice_shown(cb_choice_t *s){
 if(s->drawn!=s->epoch)return;
 if(s->body){s->body_shown=s->drawn;s->body_end_shown=s->body_end_drawn;return;}
 s->shown=s->drawn;
}
static void show_body(cb_choice_t *s){
 s->body=true;s->voice=false;s->body_end_drawn=s->body_end_shown=false;s->epoch++;
}
cb_choice_event_t cb_choice_key(cb_choice_t *s,const char *key){
 if(!s->value)return CB_CHOICE_NONE;
 bool body_first=cb_choice_body_first(s);
 if(!strcmp(key,"back")){if(s->body)return CB_CHOICE_NONE;show_body(s);return CB_CHOICE_REDRAW;}
 if(s->body){
  if(!strcmp(key,"action")){
   if(body_first&&s->body_shown!=s->epoch)return CB_CHOICE_NONE;
  }else if(!body_first||strcmp(key,"right")||!s->body_end_shown)return CB_CHOICE_NONE;
  s->body=false;s->body_end_drawn=s->body_end_shown=false;s->epoch++;return CB_CHOICE_REDRAW;
 }
 if(s->pending)return !strcmp(key,"action")||!strcmp(key,"left")||!strcmp(key,"right")?CB_CHOICE_REDRAW:CB_CHOICE_NONE;
 if(!strcmp(key,"left")||!strcmp(key,"right")){
  unsigned total=count(s)+1+(has_submit(s)?1:0);
  if(body_first&&!strcmp(key,"left")&&!s->cursor){show_body(s);return CB_CHOICE_REDRAW;}
  if(body_first&&!strcmp(key,"right")&&s->cursor+1>=total)return CB_CHOICE_REDRAW;
  s->cursor=(s->cursor+total+(!strcmp(key,"right")?1:total-1))%total;s->voice=false;s->error=false;s->epoch++;return CB_CHOICE_REDRAW;
 }
 if(strcmp(key,"action"))return CB_CHOICE_NONE;
 if(s->shown!=s->epoch)return CB_CHOICE_REDRAW;
 if(s->error){s->error=false;s->pending=true;s->epoch++;return CB_CHOICE_SUBMIT;}
 unsigned n=count(s);
 if(s->cursor<n){if(multi(s)){s->selected^=1u<<s->cursor;s->epoch++;return CB_CHOICE_REDRAW;}s->selected=1u<<s->cursor;}
 else if(s->cursor==n){s->voice=true;s->epoch++;return CB_CHOICE_REDRAW;}
 else if(!has_submit(s))return CB_CHOICE_REDRAW;
 s->pending=true;s->epoch++;return CB_CHOICE_SUBMIT;
}
cJSON *cb_choice_request(cb_choice_t *s,const char *id){
 if(!s->value||!s->pending||!s->selected||!cb_id_valid(id))return NULL;
 if(str(s->value,"kind")&&!strcmp(str(s->value,"kind"),"task")){
  unsigned index=0;while(index<count(s)&&!(s->selected&(1u<<index)))index++;
  const cJSON *o=cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(s->value,"options"),(int)index);
  cJSON *r=cJSON_CreateObject();cJSON_AddStringToObject(r,"operationId",id);cJSON_AddStringToObject(r,"recordingId",s->recording);cJSON_AddStringToObject(r,"draftId",str(s->value,"jobId"));cJSON_AddNumberToObject(r,"expectedVersion",cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s->value,"expectedRevision")));cJSON_AddStringToObject(r,"questionToken",str(s->value,"questionToken"));cJSON_AddStringToObject(r,"choiceId",str(o,"id"));cJSON_AddStringToObject(r,"answer",str(o,"value")?str(o,"value"):str(o,"label"));return r;
 }
 cJSON *r=cJSON_CreateObject();cJSON_AddStringToObject(r,"id",id);cJSON_AddStringToObject(r,"recordingId",s->recording);cJSON_AddStringToObject(r,"jobId",str(s->value,"jobId"));cJSON_AddStringToObject(r,"questionToken",str(s->value,"questionToken"));cJSON_AddNumberToObject(r,"expectedRevision",cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s->value,"expectedRevision")));
 cJSON *a=cJSON_AddArrayToObject(r,"selected");for(unsigned i=0;i<count(s);i++)if(s->selected&(1u<<i))cJSON_AddItemToArray(a,cJSON_CreateNumber(i));return r;
}
void cb_choice_result(cb_choice_t *s,bool success,bool retryable){if(!s->value)return;if(success){s->pending=true;s->submitted=true;}else if(!retryable){s->pending=false;s->error=true;}s->epoch++;}
void cb_choice_voice_context(const cb_choice_t *s,cb_context_t *out){
 if(!s->value||s->pending||(!s->selected&&!s->voice)||strncmp(out->revision,str(s->value,"questionToken"),52))return;
 if(cb_choice_body_first(s)&&(s->body||s->shown!=s->epoch))return;
 if(!strncmp(out->revision,"vtq_",4))return; /* Task proof is the exact token, without a selection mask. */
 snprintf(out->revision,sizeof(out->revision),"%s~%08lx",str(s->value,"questionToken"),(unsigned long)s->selected);
}
