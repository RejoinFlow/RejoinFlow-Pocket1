#include "raw_books.h"
#include <assert.h>
#include <string.h>
void cb_raw_scan_request(void){}
void cb_raw_shelf_opened(void){}
void cb_raw_local_step(void){}
void cb_raw_upload_step(void){}
bool cb_raw_upload_request(const char *name,const char *id,const char *rev){(void)name;(void)id;(void)rev;return false;}
const char *cb_raw_status(void){return "";}
const char *cb_raw_import_status(void){return "";}
const char *cb_raw_font_state(void){return "missing";}
bool cb_raw_position(const cb_frozen_reading_t *reading){(void)reading;return true;}
bool cb_raw_legacy_request(cb_media_t media,const cJSON *edition){(void)media;(void)edition;return false;}

#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_raw_sharp_font_ready(void){return false;}
bool cb_raw_native_title_locked(uint8_t *bitmap,const char *title){(void)bitmap;(void)title;return false;}
unsigned test_sharp_fonts_ready;
const char *test_sharp_recovery_text;
unsigned cb_raw_sharp_fonts_ready(void){return test_sharp_fonts_ready;}
unsigned cb_cloud_ui_typography(void){return 0;}
unsigned cb_raw_sharp_page_locked(uint8_t *frame,const uint8_t *original,const char *excerpt,
                                  unsigned typography,bool fullscreen,bool *custom,unsigned *awaiting){
    (void)frame;(void)original;(void)excerpt;(void)typography;(void)fullscreen;
    if(custom)*custom=false;
    if(awaiting)*awaiting=0;
    if(test_sharp_recovery_text){
        assert(!strcmp(excerpt,test_sharp_recovery_text));
        frame[124*66+4]=0x00;
        return 24;
    }
    return 0;
}
void cb_raw_sharp_font_invalidate_locked(void){}
#endif
