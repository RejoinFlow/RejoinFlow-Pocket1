#include "wifi_profile_policy.h"
#include <string.h>
void cb_wifi_profile_policy_init(cb_wifi_profile_policy_t *p,unsigned count,unsigned preferred){memset(p,0,sizeof(*p));p->count=count<=4?count:0;p->preferred=preferred<count?preferred:0;p->current=p->preferred;}
void cb_wifi_profile_policy_started(cb_wifi_profile_policy_t *p,unsigned index,uint64_t now){p->current=index;p->tried|=1u<<index;p->since=now;p->attempting=true;p->paused=false;}
int cb_wifi_profile_policy_next(cb_wifi_profile_policy_t *p,uint64_t now,bool ready,bool associated,bool allowed,bool failed,unsigned visible){
 if(!p->count)return -1;
 if(ready){p->attempting=false;p->paused=false;p->tried=0;memset(p->cooldown,0,sizeof(p->cooldown));return -1;}
 if(!allowed){p->paused=true;return -1;}
 if(p->paused){p->paused=false;if(p->attempting)p->since=now;}
 if(p->attempting){
  uint64_t elapsed=now>=p->since?now-p->since:0;
  if(elapsed<(associated?95000u:failed?3000u:15000u))return -1;
  p->cooldown[p->current]=now+5000;p->attempting=false;
 }
 /* A last successful candidate gets a direct recovery before rotating. */
 if(!p->attempting&&!p->cooldown[p->current])return (int)p->current;
 if(p->tried==((1u<<p->count)-1))p->tried=0;
 unsigned eligible=((1u<<p->count)-1)&~p->tried;
 /* A slow scan must not immediately reselect the just-failed preference after
    its cooldown expires. Give another saved candidate its bounded turn first. */
 if(p->preferred!=p->current&&p->cooldown[p->preferred]<=now&&(visible&eligible&(1u<<p->preferred)))return (int)p->preferred;
 for(unsigned i=0;i<p->count;i++)if(i!=p->current&&p->cooldown[i]<=now&&(visible&eligible&(1u<<i)))return (int)i;
 if(p->preferred!=p->current&&p->cooldown[p->preferred]<=now&&(eligible&(1u<<p->preferred)))return (int)p->preferred;
 for(unsigned j=1;j<p->count;j++){unsigned i=(p->current+j)%p->count;if(p->cooldown[i]<=now&&(eligible&(1u<<i)))return (int)i;}
 if(p->cooldown[p->current]<=now&&(eligible&(1u<<p->current)))return (int)p->current;
 return -1;
}
