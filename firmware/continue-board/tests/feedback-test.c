#include "policy.h"
#include "feedback.generated.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void){
 unsigned char frame[CB_FRAME_BYTES+2];
 for(unsigned i=0;i<sizeof(cb_feedback_images)/sizeof(*cb_feedback_images);i++){
  memset(frame,0xa5,sizeof(frame));cb_feedback_frame(frame+1,cb_feedback_images[i].key);
  assert(frame[0]==0xa5&&frame[sizeof(frame)-1]==0xa5);
  for(unsigned n=1;n<=CB_FEEDBACK_Y*66;n++)assert(frame[n]==0xa5);
  uint32_t hash=2166136261u;
  for(unsigned n=0;n<CB_FEEDBACK_BYTES;n++)hash=(hash^frame[1+CB_FEEDBACK_Y*66+n])*16777619u;
  assert(hash==cb_feedback_images[i].expected_fnv);
 }
 const char *groups[]={"MAIN","AI","MORE"};const unsigned counts[]={5,2,8};
 for(unsigned group=0;group<3;group++)for(unsigned choice=0;choice<counts[group];choice++){
  char notice[32];snprintf(notice,sizeof(notice),"MENU %s %u",groups[group],choice);
  memset(frame,0xa5,sizeof(frame));cb_feedback_frame(frame+1,notice);
  assert(frame[0]==0xa5&&frame[sizeof(frame)-1]==0xa5);
  for(unsigned n=1;n<=142*66;n++)assert(frame[n]==0xa5);
  /* Every menu keeps its outer margins white, including selected rows. */
  for(unsigned y=142;y<792;y++)for(unsigned x=0;x<5;x++){
   assert(frame[1+y*66+x]==255);assert(frame[1+y*66+65-x]==255);
  }
 }
 /* More's eighth item scrolls into the final content row, above the footer. */
 memset(frame,255,sizeof(frame));cb_feedback_frame(frame+1,"MENU MORE 7");
 unsigned selected_ink=0;for(unsigned y=594;y<648;y++)if(frame[1+y*66+5]!=255)selected_ink++;
 assert(selected_ink==54);
 puts("PASS compressed Chinese notices match every original bitmap and preserve frame bounds");
}
