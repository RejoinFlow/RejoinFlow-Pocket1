#include "wifi_profile_policy.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 cb_wifi_profile_policy_t p;cb_wifi_profile_policy_init(&p,2,0);assert(cb_wifi_profile_policy_next(&p,0,false,false,true,false,0)==0);cb_wifi_profile_policy_started(&p,0,0);
 assert(cb_wifi_profile_policy_next(&p,2999,false,false,true,true,2)==-1);
 assert(cb_wifi_profile_policy_next(&p,3000,false,false,true,true,2)==1);
 assert(cb_wifi_profile_policy_next(&p,10000,false,false,true,false,3)==1);
 cb_wifi_profile_policy_started(&p,1,10000);
 for(unsigned t=4000;t<50000;t+=1000)assert(cb_wifi_profile_policy_next(&p,t,true,true,true,false,1)==-1);
 assert(p.current==1);puts("PASS Wi-Fi policy: failed preferred rotates to saved visible fallback and a working IPv4 link never roams");
 assert(cb_wifi_profile_policy_next(&p,50000,false,false,true,false,0)==1);cb_wifi_profile_policy_started(&p,1,50000);
 assert(cb_wifi_profile_policy_next(&p,65000,false,false,true,false,0)==0);cb_wifi_profile_policy_started(&p,0,65000);
 puts("PASS Wi-Fi policy: hidden or scan-missed saved SSIDs remain eligible and no unknown index is selected");
 assert(cb_wifi_profile_policy_next(&p,80000,false,false,false,true,2)==-1);
 assert(cb_wifi_profile_policy_next(&p,90000,false,false,true,true,2)==-1);
 assert(cb_wifi_profile_policy_next(&p,92999,false,false,true,true,2)==-1);
 assert(cb_wifi_profile_policy_next(&p,93000,false,false,true,true,2)==1);cb_wifi_profile_policy_started(&p,1,93000);
 puts("PASS Wi-Fi policy: REC, unsaved audio, display, shutdown, lease and request gates pause selection observation");
 assert(cb_wifi_profile_policy_next(&p,180000,false,true,true,false,1)==-1);
 assert(cb_wifi_profile_policy_next(&p,188000,false,true,true,false,1)==0);
 puts("PASS Wi-Fi policy: associated station keeps the existing bounded DHCP recovery window before rotating");
 cb_wifi_profile_policy_init(&p,1,0);cb_wifi_profile_policy_started(&p,0,0);
 assert(cb_wifi_profile_policy_next(&p,15000,false,false,true,false,0)==-1);
 assert(cb_wifi_profile_policy_next(&p,19999,false,false,true,false,0)==-1);
 assert(cb_wifi_profile_policy_next(&p,20000,false,false,true,false,0)==0);
 cb_wifi_profile_policy_started(&p,0,20000);assert(cb_wifi_profile_policy_next(&p,10000,false,false,true,false,0)==-1);
 puts("PASS Wi-Fi policy: failed candidates cool down and nonmonotonic clocks cannot burst retries");
 cb_wifi_profile_policy_init(&p,4,0);cb_wifi_profile_policy_started(&p,0,0);
 for(unsigned round=0;round<8;round++){
  unsigned visited=1u<<p.current;
  for(unsigned step=0;step<3;step++){
   uint64_t now=p.since+15000;int next=cb_wifi_profile_policy_next(&p,now,false,false,true,true,3);assert(next>=0&&next<4&&!(visited&(1u<<next)));
   assert(cb_wifi_profile_policy_next(&p,now+7000,false,false,true,false,3)==next);
   visited|=1u<<next;cb_wifi_profile_policy_started(&p,(unsigned)next,now+7000);
  }
  assert(visited==15);int next=cb_wifi_profile_policy_next(&p,p.since+15000,false,false,true,true,3);assert(next>=0&&next<4);cb_wifi_profile_policy_started(&p,(unsigned)next,p.since+22000);
 }
 puts("PASS Wi-Fi policy: four saved profiles each get a bounded turn despite two visible failures and slow scans");return 0;
}
