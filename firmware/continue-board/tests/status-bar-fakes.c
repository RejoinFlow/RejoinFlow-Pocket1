#include "app.h"
bool cb_time_known,cb_utc_offset_known;
int cb_utc_offset_minutes;
uint64_t cb_unix_ms,cb_sync_ms;
bool status_fake_power;
uint8_t status_fake_source,status_fake_direction;
bool cb_read(uint8_t a,uint8_t r,uint8_t *v,size_t n){
    if(!status_fake_power||a!=0x34||n!=1)return false;
    *v=r==0?status_fake_source:r==1?status_fake_direction:r==0xa4?78:0;return true;
}
bool cb_panel_picker(unsigned revision){(void)revision;return false;}

#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_cloud_ui_pending(void){return false;}
#endif
