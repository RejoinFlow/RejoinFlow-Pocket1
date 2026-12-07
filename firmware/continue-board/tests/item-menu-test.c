#include "item_menu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void choose(cb_menu_t *m){assert(cb_menu_key(m,"right",false,false)==CB_MENU_REDRAW);}
int main(void){
 cb_menu_t m={0};cb_menu_open(&m,false);
 assert(!strcmp(cb_menu_notice(&m),"MANAGE HIDE"));
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE); // not shown yet
 m.shown=true;assert(cb_menu_key(&m,"action",true,false)==CB_MENU_NONE);
 assert(cb_menu_key(&m,"action",false,true)==CB_MENU_NONE);
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);assert(!strcmp(cb_menu_action(&m),"hide"));
 cb_menu_open(&m,false);m.completion=true;m.creative=true;
 assert(!strcmp(cb_menu_action(&m),"dismiss"));assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);
 choose(&m);assert(!strcmp(cb_menu_action(&m),"read"));m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);
 choose(&m);assert(!strcmp(cb_menu_action(&m),"ai_start"));assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);
 choose(&m);assert(m.choice==0);assert(cb_menu_key(&m,"back",false,false)==CB_MENU_EXIT);
 cb_menu_open(&m,false);choose(&m);m.shown=true;
 assert(!strcmp(cb_menu_action(&m),"thinking"));
 cb_menu_open(&m,true);choose(&m);assert(!strcmp(cb_menu_action(&m),"inspiration"));
 choose(&m);m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_REDRAW);
 assert(m.phase==CB_MENU_CONFIRM&&m.choice==0&&!m.shown);
 assert(!strcmp(cb_menu_notice(&m),"DELETE CANCEL"));
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_EXIT); // default cancel
 cb_menu_open(&m,false);choose(&m);choose(&m);m.shown=true;
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_REDRAW);choose(&m);
 assert(!strcmp(cb_menu_notice(&m),"DELETE CONFIRM"));
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE); // must display confirmation
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);
 assert(!strcmp(cb_menu_action(&m),"delete"));m.phase=CB_MENU_WAIT;
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);
 assert(cb_menu_key(&m,"right",false,false)==CB_MENU_NONE);
 assert(cb_menu_key(&m,"back",false,false)==CB_MENU_EXIT);
 cb_menu_open(&m,false);assert(cb_menu_key(&m,"power",false,true)==CB_MENU_EXIT);
 cb_menu_open(&m,false);m.creative=true;
 assert(!strcmp(cb_menu_notice(&m),"MENU MAIN 0"));
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);
 assert(!strcmp(cb_menu_action(&m),"open"));choose(&m);assert(!strcmp(cb_menu_action(&m),"new"));choose(&m);assert(!strcmp(cb_menu_action(&m),"read"));choose(&m);
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_REDRAW);
 assert(m.group==1&&!m.shown&&!strcmp(cb_menu_action(&m),"ai_start"));
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);
 choose(&m);assert(!strcmp(cb_menu_action(&m),"ai_stop"));
 assert(cb_menu_key(&m,"back",false,false)==CB_MENU_REDRAW&&m.group==0);
 const char *actions[]={"open","new","read","submenu","submenu"};
 for(unsigned i=0;i<5;i++){assert(!strcmp(cb_menu_action(&m),actions[i]));choose(&m);}
 for(unsigned i=0;i<4;i++)choose(&m);
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_REDRAW&&m.group==2);
 const char *more[]={"ai_research","ai_inbox","ai_summary","hide_device","review_keep","review_later","review_archive"};
 for(unsigned i=0;i<7;i++){assert(!strcmp(cb_menu_action(&m),more[i]));assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);choose(&m);}
 assert(!strcmp(cb_menu_notice(&m),"MENU MORE 7")&&!strcmp(cb_menu_action(&m),"manage"));
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_REDRAW&&!m.creative&&!m.shown);
 assert(!strcmp(cb_menu_notice(&m),"MANAGE HIDE"));choose(&m);choose(&m);
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_REDRAW&&!m.shown);
 assert(m.phase==CB_MENU_CONFIRM&&!strcmp(cb_menu_notice(&m),"DELETE CANCEL"));
 m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_EXIT);
 cb_menu_open(&m,false);m.creative=true;m.cloud=true;for(unsigned i=0;i<3;i++)choose(&m);m.shown=true;
 assert(cb_menu_key(&m,"action",false,false)==CB_MENU_REDRAW);
 const char *cloud_ai[]={"ai_start","ai_stop","ai_summary","ai_draft"};
 for(unsigned i=0;i<4;i++){assert(!strcmp(cb_menu_action(&m),cloud_ai[i]));assert(!strncmp(cb_menu_notice(&m),"MENU CLOUD AI ",14));assert(cb_menu_key(&m,"action",false,false)==CB_MENU_NONE);m.shown=true;assert(cb_menu_key(&m,"action",false,false)==CB_MENU_SUBMIT);choose(&m);}
 assert(cb_menu_key(&m,"back",false,false)==CB_MENU_REDRAW);
 puts("Item menu: five creator actions, visible confirmation, new idea/read reachability, AI/more submenus, default-cancel deletion and key guards passed");
}
