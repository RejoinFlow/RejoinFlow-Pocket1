#include "phone_qr.h"
#include "phone_setup_contract.generated.h"
#include "zhihu_explore.h"
#include <stdio.h>
#include <string.h>
enum {QR_CANVAS_WIDTH=528,QR_CANVAS_HEIGHT=792,QR_STRIDE=66,QR_MARGIN=4};
static bool hex(const char *s,unsigned length){if(!s||strlen(s)!=length)return false;for(unsigned i=0;i<length;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
bool cb_phone_qr_encode(const char *hardware,const char *pop,uint8_t out[CB_PHONE_QR_BYTES]){
 if(!out||!hex(hardware,12)||!hex(pop,32))return false;
 char link[224];uint8_t scratch[CB_PHONE_QR_BYTES];
 int n=snprintf(link,sizeof(link),"%s%s%s#setup=1&pop=%s",CB_PHONE_PWA_ORIGIN,CB_PHONE_ENTRY_PREFIX,hardware,pop);
 bool ok=n>0&&(size_t)n<sizeof(link)&&qrcodegen_encodeText(link,scratch,out,qrcodegen_Ecc_MEDIUM,1,10,qrcodegen_Mask_AUTO,true);
 memset(link,0,sizeof(link));memset(scratch,0,sizeof(scratch));return ok;
}
static void draw_qr(uint8_t *frame,const uint8_t *qr,unsigned x,unsigned y,unsigned size,unsigned scale){
 unsigned modules=size+2*QR_MARGIN;
 for(unsigned my=0;my<modules;my++)for(unsigned mx=0;mx<modules;mx++){
  bool dark=mx>=QR_MARGIN&&my>=QR_MARGIN&&mx<size+QR_MARGIN&&my<size+QR_MARGIN&&
            qrcodegen_getModule(qr,(int)mx-QR_MARGIN,(int)my-QR_MARGIN);
  for(unsigned sy=0;sy<scale;sy++)for(unsigned sx=0;sx<scale;sx++){
   unsigned px=x+mx*scale+sx,py=y+my*scale+sy;
   uint8_t *pixel=&frame[py*QR_STRIDE+px/8],mask=(uint8_t)(0x80u>>(px%8));
   if(dark)*pixel&=(uint8_t)~mask;else *pixel|=mask;
  }
 }
}
void cb_phone_qr_draw(uint8_t *frame,const uint8_t *qr){
 if(!frame||!qr)return;
 unsigned size=(unsigned)qrcodegen_getSize(qr);if(size<21||size>57)return;
 unsigned modules=size+2*QR_MARGIN,scale=320/modules;if(scale>6)scale=6;
 draw_qr(frame,qr,(QR_CANVAS_WIDTH-modules*scale)/2,252,size,scale);
}
static bool draw_public_link(uint8_t *frame,unsigned x,unsigned y,unsigned side,const char *url){
 enum { PUBLIC_MAX_VERSION=4, PUBLIC_BYTES=qrcodegen_BUFFER_LEN_FOR_VERSION(PUBLIC_MAX_VERSION) };
 if(!frame||x>=QR_CANVAS_WIDTH||y>=QR_CANVAS_HEIGHT||
    side>QR_CANVAS_WIDTH-x||side>QR_CANVAS_HEIGHT-y)return false;
 uint8_t qr[PUBLIC_BYTES],scratch[PUBLIC_BYTES];
 if(!qrcodegen_encodeText(url,scratch,qr,qrcodegen_Ecc_MEDIUM,1,PUBLIC_MAX_VERSION,qrcodegen_Mask_AUTO,true))return false;
 unsigned size=(unsigned)qrcodegen_getSize(qr),modules=size+2*QR_MARGIN,scale=side/modules;
 if(scale<2)return false;
 unsigned inset=(side-modules*scale)/2;
 draw_qr(frame,qr,x+inset,y+inset,size,scale);
 return true;
}
bool cb_phone_wifi_guide_qr_draw(uint8_t *frame,unsigned x,unsigned y,unsigned side){
 return draw_public_link(frame,x,y,side,CB_PHONE_WIFI_GUIDE_URL);
}
bool cb_phone_app_download_qr_draw(uint8_t *frame,unsigned x,unsigned y,unsigned side){
 return draw_public_link(frame,x,y,side,CB_PHONE_APP_DOWNLOAD_URL);
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_phone_zhihu_question_qr_draw(uint8_t *frame,unsigned x,unsigned y,unsigned side,const char *question){
 if(!cb_zhihu_question_id(question))return false;
 static const char prefix[]="https://www.zhihu.com/question/";
 char url[sizeof(prefix)+CB_ZHIHU_ID-1];
 snprintf(url,sizeof(url),"%s%s",prefix,question);
 return draw_public_link(frame,x,y,side,url);
}
#endif
