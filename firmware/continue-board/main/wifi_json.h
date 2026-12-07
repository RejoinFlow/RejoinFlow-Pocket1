#pragma once
#include <stdbool.h>
#include <stddef.h>
/* Bound cJSON recursion and reject decoded NUL, which a C string cannot retain
   as an exact SSID/password. Escaped literal backslashes remain literal. */
static inline bool cb_wifi_json_valid(const char *text){
 bool quoted=false;unsigned depth=0;
 for(size_t i=0;text&&text[i];i++){
  unsigned char c=(unsigned char)text[i];
  if(quoted){
   if(c=='\\'){
    if(!text[i+1])return false;
    if(text[i+1]=='u'&&text[i+2]=='0'&&text[i+3]=='0'&&text[i+4]=='0'&&text[i+5]=='0')return false;
    i++;
   }else if(c=='"')quoted=false;else if(c<32)return false;
  }else if(c=='"')quoted=true;
  else if(c=='['||c=='{'){if(++depth>8)return false;}
  else if(c==']'||c=='}'){if(!depth)return false;depth--;}
 }return text&&!quoted&&!depth;
}
