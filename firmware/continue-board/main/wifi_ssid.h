#pragma once
#include <stdbool.h>
#include <stddef.h>
static inline bool cb_wifi_ssid_valid(const unsigned char *s,size_t n){
 for(size_t i=0;i<n;){unsigned a=s[i++];if(a<32||a==127)return false;if(a<128)continue;
  unsigned more=a>=0xc2&&a<=0xdf?1:a>=0xe0&&a<=0xef?2:a>=0xf0&&a<=0xf4?3:9;
  if(more==9||i+more>n)return false;
  unsigned b=s[i];
  if((a==0xc2&&b<=0x9f)||(a==0xe0&&b<0xa0)||(a==0xed&&b>=0xa0)||(a==0xf0&&b<0x90)||(a==0xf4&&b>=0x90))return false;
  while(more--)if((s[i++]&0xc0)!=0x80)return false;
 }return n>0&&n<=32;
}
