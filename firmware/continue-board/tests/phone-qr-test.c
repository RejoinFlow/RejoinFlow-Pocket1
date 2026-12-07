#include "phone_qr.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static bool is_white(const uint8_t *frame,unsigned x,unsigned y){
 return (frame[y*66+x/8]&(0x80u>>(x%8)))!=0;
}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool zhihu_link(uint8_t *frame,unsigned x,unsigned y,unsigned side){
 return cb_phone_zhihu_question_qr_draw(frame,x,y,side,"2111846080329543938");
}
#endif
static void public_link(uint8_t *frame,const char *url,
                        bool (*draw)(uint8_t *,unsigned,unsigned,unsigned),unsigned x,unsigned y){
 enum { SIDE=172,TEST_BYTES=qrcodegen_BUFFER_LEN_FOR_VERSION(4) };
 uint8_t expected[TEST_BYTES],scratch[TEST_BYTES];
 assert(qrcodegen_encodeText(url,scratch,expected,qrcodegen_Ecc_MEDIUM,1,4,qrcodegen_Mask_AUTO,true));
 memset(frame,0,528*792/8);
 assert(!draw(NULL,x,y,SIDE));
 assert(!draw(frame,528,y,SIDE));
 assert(!draw(frame,x,792-SIDE+1,SIDE));
 assert(!draw(frame,x,y,36));
 for(unsigned i=0;i<528*792/8;i++)assert(!frame[i]);
 assert(draw(frame,x,y,SIDE));
 unsigned size=(unsigned)qrcodegen_getSize(expected),modules=size+8,scale=SIDE/modules;
 unsigned inset=(SIDE-modules*scale)/2,left=x+inset,top=y+inset;
 for(unsigned y=0;y<792;y++)for(unsigned x=0;x<528;x++){
  bool white=false;
  if(x>=left&&x<left+modules*scale&&y>=top&&y<top+modules*scale){
   int mx=(int)((x-left)/scale)-4,my=(int)((y-top)/scale)-4;
   white=!qrcodegen_getModule(expected,mx,my);
  }
  assert(is_white(frame,x,y)==white);
 }
}
int main(int argc,char **argv){
 uint8_t qr[CB_PHONE_QR_BYTES],*frame=malloc(528*792/8+32);assert(frame);
 assert(!cb_phone_qr_encode("invalid","0123456789abcdef0123456789abcdef",qr));
 assert(!cb_phone_qr_encode("aabbccddeeff","bad",qr));
 assert(cb_phone_qr_encode("aabbccddeeff","0123456789abcdef0123456789abcdef",qr));
 memset(frame,0xff,528*792/8+32);cb_phone_qr_draw(frame+16,qr);
 for(unsigned i=0;i<16;i++)assert(frame[i]==255&&frame[16+528*792/8+i]==255);
 if(argc>1){FILE *out=fopen(argv[1],"wb");assert(out);fprintf(out,"P5\n528 792\n255\n");for(unsigned y=0;y<792;y++)for(unsigned x=0;x<528;x++)fputc((frame[16+y*66+x/8]&(0x80u>>(x%8)))?255:0,out);assert(!fclose(out));}
 public_link(frame+16,"https://app.rejoinflow.com/connect/wifi",cb_phone_wifi_guide_qr_draw,292,415);
 public_link(frame+16,"https://app.rejoinflow.com/download",cb_phone_app_download_qr_draw,296,576);
#ifdef CB_BOARD_V3_NON_TOUCH
 public_link(frame+16,"https://www.zhihu.com/question/2111846080329543938",zhihu_link,104,242);
 assert(!cb_phone_zhihu_question_qr_draw(frame+16,104,242,172,"211/answer/123"));
 assert(!cb_phone_zhihu_question_qr_draw(frame+16,104,242,172,"21118460803295439381118460803"));
#endif
 for(unsigned i=0;i<16;i++)assert(frame[i]==255&&frame[16+528*792/8+i]==255);
 free(frame);puts("Device QR encoding and frame bounds passed");return 0;
}
