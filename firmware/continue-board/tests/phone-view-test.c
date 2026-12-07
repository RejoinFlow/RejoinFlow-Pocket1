/* Actual view/header and actual ASCII glyph routine. No BLE, PoP or device. */
#include "../main/record_ui.h"
static void observed_ascii(uint8_t *,const char *,unsigned,unsigned);
#define cb_ui_ascii_text observed_ascii
#include "../main/phone_setup_view.h"
#undef cb_ui_ascii_text
#include <assert.h>
SemaphoreHandle_t cb_lock=(void *)1;
atomic_bool cb_audio_unsaved;
uint64_t cb_now(void){return 1000;}
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){(void)h;(void)ticks;return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){(void)h;}
static char parts[3][65];static unsigned part_count;
static void observed_ascii(uint8_t *frame,const char *text,unsigned x,unsigned y){
 if(y==316||y==350||y==384){assert(part_count<3);snprintf(parts[part_count++],65,"%s",text);}
 cb_ui_ascii_text(frame,text,x,y);
}
void cb_phone_qr_draw(uint8_t *frame,const uint8_t *qr){(void)frame;(void)qr;assert(!"Public fixtures never carry a setup QR or PoP");}
int main(int argc,char **argv){
 uint8_t guarded[CB_FRAME_BYTES+2];char ssid[33];for(unsigned i=0;i<32;i+=2){ssid[i]=(char)0xc2;ssid[i+1]=(char)0xa2;}ssid[32]=0;
 memset(guarded,0xa5,sizeof(guarded));cb_phone_setup_view(guarded+1,1,"Continue-a1b2c3","001122a1b2c3",ssid,NULL,false);
 assert(guarded[0]==0xa5&&guarded[CB_FRAME_BYTES+1]==0xa5&&part_count==3);
 assert(strlen(parts[0])==28&&strlen(parts[1])==28&&strlen(parts[2])==8);
 char joined[65];snprintf(joined,sizeof(joined),"%.28s%.28s%.8s",parts[0],parts[1],parts[2]);for(unsigned i=0;i<64;i+=4)assert(!memcmp(joined+i,"c2a2",4));
 for(unsigned phase=0;phase<7;phase++){
  part_count=0;cb_phone_setup_view(guarded+1,phase,"Continue-a1b2c3","001122a1b2c3","Sample Wi-Fi",NULL,phase==5);
  assert(guarded[0]==0xa5&&guarded[CB_FRAME_BYTES+1]==0xa5);
  if(argc==2){char path[512];snprintf(path,sizeof(path),"%s/phone-phase-%u.bin",argv[1],phase);FILE *out=fopen(path,"wb");assert(out&&fwrite(guarded+1,1,CB_FRAME_BYTES,out)==CB_FRAME_BYTES);fclose(out);}
 }
 puts("PASS phone view: all7 phase bounds, full32-byte UTF8hex28/28/8; actual glyphs, no QR/PoP/password fixture");return 0;
}
