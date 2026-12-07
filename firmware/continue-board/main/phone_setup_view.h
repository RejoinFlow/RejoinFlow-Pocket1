#pragma once
#include "record_ui.h"
#include "phone_qr.h"
#include "phone-ui.generated.h"
#include <stdio.h>
#include <string.h>
/* Caller snapshots phase/name/SSID/opaque QR under cb_lock, releases it, then
   renders. Phase order is the existing ready..restarting order, not new wire.
   Coordinates are physical; the display applies its existing -66 compactor.
   PoP/password are deliberately absent from this view API and its text. */
static inline void cb_phone_view_label(uint8_t *frame,unsigned label,unsigned y){
 if(label>=sizeof(cb_phone_ui_rows)/sizeof(cb_phone_ui_rows[0])||y<32||y+cb_phone_ui_rows[label].height>726)return;
 unsigned at=0,limit=cb_phone_ui_rows[label].height*66;
 const unsigned char *data=cb_phone_ui_rows[label].data;
 for(unsigned i=0;i<cb_phone_ui_rows[label].size;i+=2){unsigned n=data[i];if(!n||at+n>limit)return;while(n--){frame[(y+66)*66+at]&=data[i+1];at++;}}
}
static inline void cb_phone_view_ascii(uint8_t *frame,const char *text,unsigned y){cb_ui_ascii_text(frame,text,40,y+66);}
#ifdef CB_BOARD_V3_NON_TOUCH
enum { CB_PHONE_GUIDE_X=360, CB_PHONE_GUIDE_Y=550, CB_PHONE_GUIDE_SIDE=128 };
#endif
static inline void cb_phone_setup_view(uint8_t *frame,unsigned phase,const char *name,const char *hardware,const char *ssid,const uint8_t *qr,bool uncertain){
 memset(frame,255,CB_FRAME_BYTES);if(phase>6)phase=5;
 cb_phone_view_label(frame,phase,40);
 char line[64];unsigned id_y=phase==0?580:140,expiry_y=618;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(phase==0){
  /* Leave the right column below the temporary device code for the public guide. */
  cb_phone_view_ascii(frame,"Bluetooth:",544);
  snprintf(line,sizeof(line),"%.15s",name?name:"");cb_phone_view_ascii(frame,line,572);
  id_y=606;expiry_y=640;
 }else
#endif
 {
  snprintf(line,sizeof(line),"Bluetooth: %.15s",name?name:"");
  cb_phone_view_ascii(frame,line,phase==0?544:104);
 }
 snprintf(line,sizeof(line),"ID %.12s",hardware?hardware:"");cb_phone_view_ascii(frame,line,id_y);
 if(phase==0){
  cb_phone_view_label(frame,CB_PHONE_UI_SCAN,100);cb_phone_view_label(frame,CB_PHONE_UI_CHROME,134);
  if(qr)cb_phone_qr_draw(frame,qr);else cb_phone_view_ascii(frame,"[ SETUP QR ]",320);
  cb_phone_view_ascii(frame,"5 min",expiry_y);
#ifdef CB_BOARD_V3_NON_TOUCH
  cb_phone_view_label(frame,CB_PHONE_UI_HELP,520);
  (void)cb_phone_wifi_guide_qr_draw(frame,CB_PHONE_GUIDE_X,CB_PHONE_GUIDE_Y+66,CB_PHONE_GUIDE_SIDE);
#endif
 }else{
  cb_phone_view_ascii(frame,"Wi-Fi:",212);bool ascii=true;
  for(const unsigned char *p=(const unsigned char *)(ssid?ssid:"");*p;p++)if(*p<32||*p>126)ascii=false;
  if(ascii){snprintf(line,sizeof(line),"%.28s",ssid?ssid:"");cb_phone_view_ascii(frame,line,250);if(ssid&&strlen(ssid)>28)cb_phone_view_ascii(frame,ssid+28,284);}
  else{
   char hex[65];unsigned n=(unsigned)strlen(ssid);if(n>32)n=32;
   for(unsigned i=0;i<n;i++)snprintf(hex+2*i,3,"%02x",(unsigned char)ssid[i]);
   for(unsigned i=0;i<n*2;i+=28){snprintf(line,sizeof(line),"%.28s",hex+i);cb_phone_view_ascii(frame,line,250+(i/28)*34);}
  }
  if(phase==1){cb_phone_view_label(frame,CB_PHONE_UI_UNTESTED,360);cb_phone_view_label(frame,CB_PHONE_UI_ACTION,650);}
  else if(phase==4)cb_phone_view_label(frame,CB_PHONE_UI_RESTARTING,360);
  else if(phase==5){
   if(uncertain){cb_phone_view_label(frame,CB_PHONE_UI_UNCERTAIN,360);cb_phone_view_label(frame,CB_PHONE_UI_VERIFY_RESTART,400);}
   else cb_phone_view_label(frame,CB_PHONE_UI_RETRY,360);
  }
 }
 cb_phone_view_label(frame,CB_PHONE_UI_BACK,690);
}
