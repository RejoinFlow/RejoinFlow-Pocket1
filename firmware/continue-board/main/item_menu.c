#include "item_menu.h"
#include <string.h>
static const char *main_notices[]={"MENU MAIN 0","MENU MAIN 1","MENU MAIN 2","MENU MAIN 3","MENU MAIN 4"};
static const char *ai_notices[]={"MENU AI 0","MENU AI 1"};
static const char *cloud_ai_notices[]={"MENU CLOUD AI 0","MENU CLOUD AI 1","MENU CLOUD AI 2","MENU CLOUD AI 3"};
static const char *more_notices[]={"MENU MORE 0","MENU MORE 1","MENU MORE 2","MENU MORE 3","MENU MORE 4","MENU MORE 5","MENU MORE 6","MENU MORE 7"};
void cb_menu_open(cb_menu_t *m,bool thinking){*m=(cb_menu_t){.phase=CB_MENU_SELECT,.thinking=thinking};}
const char *cb_menu_notice(const cb_menu_t *m){
 if(m->phase==CB_MENU_WAIT)return "MANAGE WAIT";
 if(m->task){static const char *start[]={"MENU TASK START 0","MENU TASK START 1","MENU TASK START 2"};static const char *pause[]={"MENU TASK PAUSE 0","MENU TASK PAUSE 1","MENU TASK PAUSE 2"};static const char *rest[]={"MENU TASK BREAK 0","MENU TASK BREAK 1","MENU TASK BREAK 2"};static const char *rest_pause[]={"MENU TASK REST 0","MENU TASK REST 1","MENU TASK REST 2"};return m->completed?"MENU TASK DONE 0":m->on_break?(m->running?rest_pause[m->choice%3]:rest[m->choice%3]):m->running?pause[m->choice%3]:start[m->choice%3];}
 if(m->completion){static const char *n[]={"CAPTURE DONE 0","CAPTURE DONE 1","CAPTURE DONE 2"};return n[m->choice%3];}
 if(m->creative)return m->group==1?(m->cloud?cloud_ai_notices[m->choice%4]:ai_notices[m->choice%2]):m->group==2?more_notices[m->choice%8]:main_notices[m->choice%5];
 if(m->phase==CB_MENU_CONFIRM)return m->choice?"DELETE CONFIRM":"DELETE CANCEL";
 return m->choice==0?"MANAGE HIDE":m->choice==1?(m->thinking?"MANAGE INSPIRATION":"MANAGE THINKING"):m->choice==2?"MANAGE DELETE":"MANAGE CANCEL";
}
const char *cb_menu_action(const cb_menu_t *m){if(m->task)return m->completed||m->choice==2?"read":m->choice==1?"task_complete":m->running?"task_pause":"task_start";if(m->completion){static const char *a[]={"dismiss","read","ai_start"};return a[m->choice%3];}if(m->creative){
 static const char *main_actions[]={"open","new","read","submenu","submenu"};
 static const char *ai_actions[]={"ai_start","ai_stop"};
 static const char *cloud_ai_actions[]={"ai_start","ai_stop","ai_summary","ai_draft"};
 static const char *more_actions[]={"ai_research","ai_inbox","ai_summary","hide_device","review_keep","review_later","review_archive","manage"};
 return m->group==1?(m->cloud?cloud_ai_actions[m->choice%4]:ai_actions[m->choice%2]):m->group==2?more_actions[m->choice%8]:main_actions[m->choice%5];
 }return m->phase==CB_MENU_CONFIRM?"delete":m->choice==0?"hide":m->thinking?"inspiration":"thinking";}
cb_menu_event_t cb_menu_key(cb_menu_t *m,const char *key,bool held,bool busy){
 if(m->phase==CB_MENU_IDLE)return CB_MENU_NONE;
 if(!strcmp(key,"back")&&m->creative&&m->group&&m->phase!=CB_MENU_WAIT){m->group=0;m->choice=0;m->shown=false;return CB_MENU_REDRAW;}
 if(!strcmp(key,"back")||!strcmp(key,"power")){m->phase=CB_MENU_IDLE;return CB_MENU_EXIT;}
 if(busy||held||m->phase==CB_MENU_WAIT)return CB_MENU_NONE;
 int direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
 if(direction){unsigned count=m->task?(m->completed?1:3):m->completion?3:m->creative?(m->group==1?(m->cloud?4:2):m->group==2?8:5):m->phase==CB_MENU_CONFIRM?2:4;m->choice=(m->choice+count+direction)%count;m->shown=false;return CB_MENU_REDRAW;}
 if(strcmp(key,"action")||!m->shown)return CB_MENU_NONE;
 if(m->task||m->completion)return CB_MENU_SUBMIT;
 if(m->creative){if(m->group==0&&(m->choice==3||m->choice==4)){m->group=m->choice==3?1:2;m->choice=0;m->shown=false;return CB_MENU_REDRAW;}if(m->group==2&&m->choice==7){m->creative=false;m->group=m->choice=0;m->shown=false;return CB_MENU_REDRAW;}return CB_MENU_SUBMIT;}
 if((m->phase==CB_MENU_CONFIRM&&!m->choice)||(m->phase==CB_MENU_SELECT&&m->choice==3)){m->phase=CB_MENU_IDLE;return CB_MENU_EXIT;}
 if(m->phase==CB_MENU_SELECT&&m->choice==2){m->phase=CB_MENU_CONFIRM;m->choice=0;m->shown=false;return CB_MENU_REDRAW;}
 return CB_MENU_SUBMIT;
}
