#include "policy.h"
#include <stdatomic.h>
#include "bitmap_rle.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include <home_refresh.generated.h>
#endif
#include "connection_feedback.h"
#include <feedback.generated.h>
#include <recording_writing_workflow.generated.h>
#include <string.h>
bool cb_id_valid(const char *s) {
    if (!s || !*s || strlen(s)>=CB_ID) return false;
    for (;*s;s++) if (!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='_'||*s=='-')) return false;
    return true;
}
bool cb_hash_valid(const char *s) {
    if(!s||strlen(s)!=64) return false;
    for(unsigned i=0;i<64;i++) if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f'))) return false;
    return true;
}
bool cb_writing_workflow_token_valid(const char *token){
    static const char prefix[]=CB_RECORDING_WRITING_WORKFLOW_TOKEN_PREFIX;
    const size_t length=sizeof(prefix)-1;
    if(!token||strlen(token)!=length+CB_RECORDING_WRITING_WORKFLOW_TOKEN_HEX_LENGTH||memcmp(token,prefix,length))return false;
    for(const char *p=token+length;*p;p++)
        if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')))return false;
    return true;
}
bool cb_writing_workflow_freeze(cb_context_t *context,const char *token){
    if(strcmp(context->kind,"inspiration")||context->thread_id[0]||context->reply_id[0]||
       context->frame_id[0]||context->revision[0]||!cb_writing_workflow_token_valid(token))return false;
    strcpy(context->frame_id,CB_RECORDING_WRITING_WORKFLOW_FRAME_ID);
    strcpy(context->revision,token);
    return true;
}
bool cb_receipt_matches(const char *id,size_t bytes,const char *hash,const char *got_id,const char *status,size_t got_bytes,const char *got_hash,const char *message) {
    return cb_id_valid(id)&&cb_hash_valid(hash)&&got_id&&status&&got_hash&&cb_id_valid(message)&&
        !strcmp(id,got_id)&&!strcmp(status,"saved")&&bytes==got_bytes&&!strcmp(hash,got_hash);
}
void cb_rec_init(cb_rec_policy_t *p,bool pressed){
    *p=(cb_rec_policy_t){.pressed=pressed,.armed=!pressed,.mode=CB_PTT};
#ifdef CB_BOARD_V3_NON_TOUCH
    p->require_hold=true;
#endif
}
static cb_rec_event_t rec_start(cb_rec_policy_t *p,uint64_t now){
    p->pressed_ms=p->started_ms=now;p->active=true;p->waiting_tap=false;
    p->provisional=p->mode==CB_PTT&&!p->require_hold;p->latched=p->mode==CB_TOGGLE;
    return CB_REC_START;
}
bool cb_rec_defer(cb_rec_policy_t *p){
    if(!p->pressed||!p->active||p->mode==CB_TOGGLE)return false;
    p->deferred=true;p->active=false;p->provisional=false;
    return true;
}
cb_rec_event_t cb_rec_resume(cb_rec_policy_t *p,bool ready,bool cancel,uint64_t now){
    if(!p->deferred)return CB_REC_NONE;
    if(cancel){cb_rec_finished(p);return CB_REC_NONE;}
    if(!ready||!p->pressed)return CB_REC_NONE;
    p->deferred=false;
    return rec_start(p,now);
}
cb_rec_event_t cb_rec_edge(cb_rec_policy_t *p,bool pressed,uint64_t now) {
    if(p->pressed==pressed)return CB_REC_NONE;
    p->pressed=pressed;
    if(!pressed){
        p->armed=true;p->require_release=false;
        p->hold_candidate=false;
        if(p->deferred){p->deferred=false;return CB_REC_MISSED;}
        if(p->active&&p->provisional){
            if(now-p->pressed_ms>=CB_REC_HOLD_MS){p->active=false;p->provisional=false;return CB_REC_STOP;}
            p->waiting_tap=true;p->released_ms=now;return CB_REC_NONE;
        }
        if(p->active&&!p->latched&&(p->mode==CB_PTT||p->mode==CB_SWITCH)){p->active=false;return CB_REC_STOP;}
        return CB_REC_NONE;
    }
    if(!p->armed||p->require_release)return CB_REC_NONE;
    if(p->user_locked)return CB_REC_NONE;
    if(p->active&&p->provisional&&p->waiting_tap&&now-p->released_ms<=350){
        p->provisional=false;p->waiting_tap=false;p->latched=true;return CB_REC_COMMIT;
    }
    if(p->active){
        bool discard=p->provisional;p->active=false;p->provisional=false;p->latched=false;
        p->waiting_tap=false;p->require_release=true;return discard?CB_REC_DISCARD:CB_REC_STOP;
    }
    if(p->require_hold&&p->mode!=CB_TOGGLE){
        p->hold_candidate=true;p->pressed_ms=now;return CB_REC_NONE;
    }
    return rec_start(p,now);
}
cb_rec_event_t cb_rec_tick(cb_rec_policy_t *p,uint64_t now) {
    if(p->hold_candidate&&now-p->pressed_ms>=CB_REC_HOLD_MS){
        p->hold_candidate=false;return rec_start(p,now);
    }
    /* Legacy boards can provisionally sample at the first edge. */
    if(p->active&&p->provisional&&p->pressed&&now-p->pressed_ms>=CB_REC_HOLD_MS){
        p->provisional=false;return CB_REC_COMMIT;
    }
    if(p->active&&p->provisional&&p->waiting_tap&&now-p->released_ms>350){
        p->active=false;p->provisional=false;p->waiting_tap=false;return CB_REC_DISCARD;
    }
    return CB_REC_NONE;
}
bool cb_rec_mode(cb_rec_policy_t *p,cb_mode_t mode) {
    if(p->active||p->deferred||mode>CB_SWITCH)return false;
    if(p->mode==mode)return true;
    p->mode=mode;p->waiting_tap=false;p->latched=false;p->provisional=false;p->hold_candidate=false;
    if(p->pressed){p->armed=false;p->require_release=true;}
    return true;
}
void cb_rec_finished(cb_rec_policy_t *p){p->active=false;p->latched=false;p->waiting_tap=false;p->hold_candidate=false;p->provisional=false;p->deferred=false;p->user_locked=false;p->require_release=p->pressed;}
bool cb_rec_action_can_lock(const cb_rec_policy_t *p,uint64_t now){
    return p->mode==CB_PTT&&p->active&&p->pressed&&!p->latched&&!p->provisional&&now-p->pressed_ms>=CB_REC_ACTION_LOCK_MS;
}
cb_rec_action_result_t cb_rec_action_step(cb_rec_policy_t *p,cb_rec_action_t *s,bool pressed,
        bool owns_capture,bool sampling,bool rec_held,uint64_t now){
    const bool changed=pressed!=s->pressed;
    s->pressed=pressed;
    if(pressed&&changed){
        s->owned=owns_capture;
        s->eligible=owns_capture&&(p->user_locked||(sampling&&rec_held&&cb_rec_action_can_lock(p,now)));
        s->down=now;
    }else if(pressed&&owns_capture){
        /* A press that started before this turn cannot acquire a new action. */
        s->owned=true;
    }
    if(!owns_capture||(!p->user_locked&&(!sampling||!rec_held)))s->eligible=false;
    cb_rec_action_result_t result={.consumed=owns_capture||s->owned};
    if(!pressed&&changed){
        if(s->eligible&&now-s->down<CB_LONG_MS){
            if(p->user_locked){cb_rec_finished(p);result.event=CB_REC_STOP;}
            else if(cb_rec_action_can_lock(p,now)){p->user_locked=true;p->latched=true;result.event=CB_REC_USER_LOCK;}
        }
        s->owned=s->eligible=false;
    }
    return result;
}
int cb_page_find(const cb_bundle_t *b,const char *id) {
    if(!b||!id) return -1;
    for(unsigned i=0;i<b->count;i++) if(!strcmp(b->pages[i].id,id))return (int)i;
    return -1;
}
int cb_bundle_home(const cb_bundle_t *b) {
#ifdef CB_BOARD_V3_NON_TOUCH
    if(b&&!strcmp(b->home_id,CB_NATIVE_HOME_FRAME_ID))return CB_BUILTIN_HOME;
#endif
    return b?cb_page_find(b,b->home_id):-1;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_native_home_valid(const cb_bundle_t *b){
    if(!cb_has_sections(b)||b->count!=CB_MAX_PAGES||cb_page_find(b,CB_NATIVE_HOME_FRAME_ID)>=0)return false;
    unsigned rows[CB_OC+1]={0};
    uint32_t paired=0;
    for(unsigned i=0;i<b->count;i++){
        const cb_page_t *row=&b->pages[i];
        if(row->detail>=0)continue;
        if((row->page!=CB_INSPIRATION&&row->page!=CB_THINKING&&row->page!=CB_AI&&row->page!=CB_OC)||
           !row->thread_id[0])return false;
        unsigned match=0;
        while(match<b->count){
            const cb_page_t *detail=&b->pages[match];
            if(detail->detail==0&&detail->page==row->page&&!strcmp(detail->thread_id,row->thread_id))break;
            match++;
        }
        if(match==b->count||(paired&(UINT32_C(1)<<match)))return false;
        paired|=UINT32_C(1)<<match;
        rows[row->page]++;
    }
    return rows[CB_INSPIRATION]==4&&rows[CB_THINKING]==4&&rows[CB_AI]==4&&rows[CB_OC]==4;
}
#endif
static int first(const cb_bundle_t *b,cb_page_kind_t kind) {
    if(!b)return -1;
    for(unsigned i=0;i<b->count;i++)if(b->pages[i].page==kind&&b->pages[i].detail<0&&!(b->pages[i].appearance&CB_THEME_COVER))return (int)i;
    return -1;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static atomic_uint status_sections;
bool cb_workspace_layout_valid(uint32_t layout){
    if((layout&0xffff0000u)!=CB_SECTIONS_CACHE||!(layout&15u))return false;
    unsigned seen=0;
    for(unsigned order=layout&0xffffu;order;order>>=4){
        unsigned kind=order&15u,bit=1u<<kind;
        if((kind!=CB_INSPIRATION&&kind!=CB_THINKING&&kind!=CB_AI&&kind!=CB_OC&&kind!=CB_CUSTOM1)||(seen&bit))
            return false;
        seen|=bit;
    }
    return !((seen&(1u<<CB_OC))&&(seen&(1u<<CB_CUSTOM1)));
}
void cb_workspace_layout_set(uint32_t layout){
    atomic_store(&status_sections,cb_workspace_layout_valid(layout)?layout:0);
}
#endif
uint32_t cb_workspace_layout(const cb_bundle_t *bundle){
#ifdef CB_BOARD_V3_NON_TOUCH
    unsigned layout=atomic_load(&status_sections);
    if(layout)return layout;
#endif
    return cb_has_sections(bundle)?bundle->version:0;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static int workspace_tab(const cb_bundle_t *b,cb_page_kind_t kind){
    int row=first(b,kind);
    if(kind==CB_CUSTOM1){
        if(row>=0&&!strncmp(b->pages[row].thread_id,"zhx_",4)&&b->pages[row].thread_id[4])return row;
        return CB_BUILTIN_EXPLORE;
    }
    if(row>=0)return row;
    switch(kind){
        case CB_INSPIRATION:return CB_BUILTIN_INSPIRATION;
        case CB_THINKING:return CB_BUILTIN_THINKING;
        case CB_AI:return CB_BUILTIN_AI;
        case CB_OC:return CB_BUILTIN_OC;
        default:return -1;
    }
}
static int workspace_column(const cb_bundle_t *b,uint32_t layout,int current,int direction){
    const cb_page_kind_t active=b&&current>=0&&(unsigned)current<b->count?
        b->pages[current].page:cb_builtin_kind(current);
    int tabs[4],selected=-1,count=0;
    for(unsigned order=layout&0xffffu;order&&count<4;order>>=4){
        const cb_page_kind_t kind=(cb_page_kind_t)(order&15u);
        const int row=workspace_tab(b,kind);
        if(row==-1)continue;
        if(kind==active)selected=count;
        tabs[count++]=row;
    }
    if(!count)return current;
    return tabs[selected<0?(direction>0?0:count-1):(selected+direction+count)%count];
}
#endif
int cb_navigate(const cb_bundle_t *b,int current,const char *key,bool held) {
    if(!key)return current;
    uint32_t layout=cb_workspace_layout(b);
    int direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(layout&&held&&direction)return workspace_column(b,layout,current,direction);
    if(current==CB_BUILTIN_EXPLORE){
        if(!strcmp(key,"back")||!strcmp(key,"power")){
            const int home=cb_bundle_home(b);
            return home==-1?CB_BUILTIN_HOME:home;
        }
        return current;
    }
#endif
    if(!b||!b->count){
        int kind=current==CB_BUILTIN_OC?4:current==CB_BUILTIN_AI?3:(int)cb_builtin_kind(current);
        if(!strcmp(key,"power")||!strcmp(key,"back"))return CB_BUILTIN_HOME;
        if(held&&direction)kind=kind==0?(direction>0?1:4):1+(kind-1+direction+4)%4;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(layout&&!strcmp(key,"action")&&!kind)return workspace_tab(b,(cb_page_kind_t)(layout&15u));
#endif
        if(!strcmp(key,"action")&&kind==0)kind=1;
        return kind==4?CB_BUILTIN_OC:kind==3?CB_BUILTIN_AI:CB_BUILTIN_HOME-kind;
    }
    const int home=cb_bundle_home(b);
    bool local_tab=cb_builtin_request(current)&&current!=CB_BUILTIN_HOME&&first(b,cb_builtin_kind(current))<0;
    if(local_tab&&(!held||!direction))
        return (!strcmp(key,"back")||!strcmp(key,"power"))?home:current;
    cb_page_kind_t local_kind=local_tab?cb_builtin_kind(current):CB_HOME;
    if(current<0||(unsigned)current>=b->count)current=home;
    if(current==-1)current=0;
    static const cb_page_t native_home={.page=CB_HOME,.detail=-1};
    const cb_page_t *p=current==CB_BUILTIN_HOME?&native_home:&b->pages[current];
    if(!strcmp(key,"power"))return home;
    if(!strcmp(key,"back")){
        if(p->detail<0)return home;
        for(unsigned i=0;i<b->count;i++)if(b->pages[i].detail<0&&b->pages[i].page==p->page&&!strcmp(b->pages[i].thread_id,p->thread_id))return (int)i;
        return first(b,p->page);
    }
    if(!strcmp(key,"action")){
        if(p->detail>=0)return current;
        for(unsigned i=0;i<b->count;i++)if(b->pages[i].detail==0&&(p->page==CB_HOME||b->pages[i].page==p->page)&&!strcmp(b->pages[i].thread_id,p->thread_id)&&p->thread_id[0])return (int)i;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(p->page==CB_HOME&&layout)return workspace_tab(b,(cb_page_kind_t)(layout&15u));
#endif
        return p->page==CB_HOME?first(b,layout?(cb_page_kind_t)(layout&15u):CB_INSPIRATION):current;
    }
    if(!direction)return current;
    if(held){
        cb_page_kind_t active=local_tab?local_kind:p->page;
        if(layout){
            int tabs[4],selected=-1;
            unsigned count=0;
            for(unsigned i=0;i<4;i++){
                cb_page_kind_t kind=(cb_page_kind_t)((layout>>(4*i))&15u);
                if(!kind)break;
                int row=first(b,kind);
                if(row<0)continue;
                if(active==kind)selected=(int)count;
                tabs[count++]=row;
            }
            if(!count)return current;
            int target=selected<0?(direction>0?0:(int)count-1):(selected+direction+(int)count)%(int)count;
            return tabs[target];
        }
        int tabs[8],count=0,selected=-1;
        bool present[CB_OC+1]={0};
        for(unsigned i=0;i<b->count;i++){
            const cb_page_t *row=&b->pages[i];
            if(row->page<=CB_HOME||row->page>CB_OC||row->detail>=0||(row->appearance&CB_THEME_COVER)||present[row->page])continue;
            present[row->page]=true;
            if(row->page==active)selected=count;
            tabs[count++]=(int)i;
        }
        if(!present[CB_CUSTOM1]&&!present[CB_CUSTOM2]&&!present[CB_CUSTOM3]&&!present[CB_CUSTOM4]){
            const cb_page_kind_t kinds[]={CB_INSPIRATION,CB_THINKING,CB_AI,CB_OC};
            const int fallback[]={CB_BUILTIN_INSPIRATION,CB_BUILTIN_THINKING,CB_BUILTIN_AI,CB_BUILTIN_OC};
            unsigned index=0;
            while(index<4&&active!=kinds[index])index++;
            unsigned next=index==4?(direction>0?0u:3u):(unsigned)(((int)index+direction+4)%4);
            int cached=first(b,kinds[next]);return cached>=0?cached:fallback[next];
        }
        if(!present[CB_AI]){if(active==CB_AI)selected=count;tabs[count++]=CB_BUILTIN_AI;}
        if(!present[CB_OC]){if(active==CB_OC)selected=count;tabs[count++]=CB_BUILTIN_OC;}
        if(!count)return current;
        int target=selected<0?(direction>0?0:count-1):(selected+direction+count)%count;
        return tabs[target];
    }
    if(current==CB_BUILTIN_HOME)return current;
    for(unsigned step=1;step<b->count;step++){
        int i=(current+direction*(int)step+(int)b->count*2)%(int)b->count;
        if((p->detail>=0||p->page==CB_HOME)&&((direction>0&&i<=current)||(direction<0&&i>=current)))return current;
        const cb_page_t *q=&b->pages[i];
        if(q->appearance&CB_THEME_COVER)continue;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(q->page==CB_HOME&&!strncmp(q->id,CB_HOME_ZHIHU_FRAME_PREFIX,sizeof(CB_HOME_ZHIHU_FRAME_PREFIX)-1))continue;
#endif
        if(q->page==p->page&&((p->detail<0&&q->detail<0)||(p->detail>=0&&q->detail>=0&&!strcmp(p->thread_id,q->thread_id))))return i;
    }
    return current;
}
int cb_reading_column(const cb_bundle_t *bundle,int current,const char *key,bool held){
    if(!key||!held)return cb_navigate(bundle,current,key,held);
    bool left=!strcmp(key,"left"),right=!strcmp(key,"right");
    if(!left&&!right)return cb_navigate(bundle,current,key,held);
    if(current==CB_READING)return cb_navigate(bundle,CB_BUILTIN_HOME,key,true);
    /* The local Sparks list shares its column with any verified cached row. */
    if(bundle&&current==CB_BUILTIN_INSPIRATION){
        int cached=first(bundle,CB_INSPIRATION);
        if(cached>=0)current=cached;
    }
    int target=cb_navigate(bundle,current,key,held);
    cb_page_kind_t from=bundle&&current>=0&&(unsigned)current<bundle->count?bundle->pages[current].page:cb_builtin_kind(current);
    if(from==CB_HOME&&left)return CB_READING;
    unsigned order=cb_workspace_layout(bundle)&0xffffu;
    if(order){
        cb_page_kind_t first_kind=(cb_page_kind_t)(order&15u);
        while(order>15u)order>>=4;
        if((left&&from==first_kind)||(right&&from==(cb_page_kind_t)order))return CB_READING;
        return target;
    }
    cb_page_kind_t to=bundle&&target>=0&&(unsigned)target<bundle->count?bundle->pages[target].page:cb_builtin_kind(target);
    if((right&&from==CB_OC&&to!=CB_HOME)||(left&&from!=CB_HOME&&from!=CB_OC&&to==CB_OC))return CB_READING;
    return target;
}
#include <menu.generated.h>
#ifdef CB_MENU_ASSETS_DEFLATE
#include "book_decoder.h"
#endif

static void menu_row(uint8_t *frame,unsigned index,unsigned y,bool selected){
#ifdef CB_MENU_ASSETS_DEFLATE
 if(!cb_static_ink_decode(frame+y*66,4092,cb_menu_rows[index].data,cb_menu_rows[index].size))return;
#else
 const unsigned char *runs=cb_menu_rows[index].data;unsigned written=0;
 for(unsigned n=0;n+1<cb_menu_rows[index].size;n+=2){
  unsigned count=runs[n];if(!count||count>4092-written)return;
  memset(frame+y*66+written,runs[n+1],count);written+=count;
 }
 if(written!=4092)return;
#endif
 /* Match generated previews: keep the selection inside the page margins. */
 if(selected)for(unsigned row=4;row<58;row++)for(unsigned x=40/8;x<488/8;x++)frame[(y+row)*66+x]^=255;
}
static bool menu_frame(uint8_t *frame,const char *text){
 const unsigned *rows=NULL;unsigned count=0,extra=0;const char *choice=NULL;
 if(!strncmp(text,"MENU TASK BREAK ",16)){rows=cb_menu_task_break;count=3;choice=text+16;}
 else if(!strncmp(text,"MENU TASK REST ",15)){rows=cb_menu_task_break_pause;count=3;choice=text+15;}
 else if(!strncmp(text,"MENU TASK START ",16)){rows=cb_menu_task_start;count=3;choice=text+16;}
 else if(!strncmp(text,"MENU TASK PAUSE ",16)){rows=cb_menu_task_pause;count=3;choice=text+16;}
 else if(!strncmp(text,"MENU TASK DONE ",15)){rows=cb_menu_task_done;count=1;choice=text+15;}
 else if(!strncmp(text,"MENU MAIN ",10)){rows=cb_menu_main;count=5;choice=text+10;}
 else if(!strncmp(text,"MENU CLOUD AI ",14)){rows=cb_menu_cloud_ai;count=4;extra=2;choice=text+14;}
 else if(!strncmp(text,"MENU AI ",8)){rows=cb_menu_ai;count=2;extra=2;choice=text+8;}
 else if(!strncmp(text,"MENU MORE ",10)){rows=cb_menu_more;count=8;choice=text+10;}
 if(!rows||!choice||choice[0]<'0'||(unsigned)(choice[0]-'0')>=count||choice[1])return false;
 unsigned selected=(unsigned)(choice[0]-'0');
 memset(frame+142*66,255,(792-142)*66);menu_row(frame,rows[0],146,false);
 unsigned first=count>7&&selected>=7?selected-6:0;
 for(unsigned i=first;i<count+extra&&i<first+7;i++)menu_row(frame,rows[i+1],218+(i-first)*62,i==selected);
 menu_row(frame,cb_menu_footer[0],664,false);menu_row(frame,cb_menu_footer[1],726,false);
 return true;
}

bool cb_recording_refusal_notice(const char *text){
    return !strcmp(text,"RECORDING BUSY")||!strcmp(text,"REC CONFIG BUSY")||
        !strcmp(text,"REC OWNER ERROR")||!strcmp(text,"AUDIO UNSAVED")||
        !strcmp(text,"OUTBOX FULL")||!strcmp(text,"REC TRY AGAIN")||!strcmp(text,"COMPUTER NOT READY");
}
void cb_feedback_frame(uint8_t *frame,const char *text){
    if(!frame||!text)return;
    if(menu_frame(frame,text))return;
    for(unsigned i=0;i<sizeof(cb_feedback_images)/sizeof(*cb_feedback_images);i++){
        if(!strcmp(text,cb_feedback_images[i].key)){
            (void)cb_bitmap_packbits(frame+CB_FEEDBACK_Y*66,CB_FEEDBACK_BYTES,
                                     cb_feedback_images[i].pixels,cb_feedback_images[i].bytes);
            return;
        }
    }
}

bool cb_action_notice(const char *notice){
    return notice&&(!strncmp(notice,"CAPTURE DONE ",13)||!strcmp(notice,"CREATE QUEUED")||!strcmp(notice,"CREATE FAILED")||!strcmp(notice,"ACTION WAIT")||!strcmp(notice,"ACTION DELIVERED")||
        !strcmp(notice,"ACTION OPENED")||!strcmp(notice,"ACTION OFFLINE")||
        !strcmp(notice,"ACTION FAILED")||!strcmp(notice,"ACTION TIMEOUT")||!strcmp(notice,"ACTION BUSY"));
}
bool cb_action_feedback_current(const char *notice,const char *selected,const char *target,bool recording,bool shutdown){
    return !recording&&!shutdown&&selected&&target&&target[0]&&!strcmp(selected,target)&&notice&&
        (!strcmp(notice,"ACTION WAIT")||!strcmp(notice,"ACTION DELIVERED"));
}
