#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
enum {CB_USB_LINE_NONE,CB_USB_LINE_READY,CB_USB_LINE_REJECTED};
typedef struct {char text[2049];size_t used;bool dropping;} cb_usb_line_t;
static inline void cb_usb_line_reset(cb_usb_line_t *line){memset(line,0,sizeof(*line));}
/* The caller consumes READY/REJECTED synchronously, then resets the buffer. */
static inline int cb_usb_line_byte(cb_usb_line_t *line,uint8_t byte){
 if(byte=='\n'){if(line->dropping)return CB_USB_LINE_REJECTED;if(line->used){line->text[line->used]=0;return CB_USB_LINE_READY;}return CB_USB_LINE_NONE;}
 if(byte=='\r'||line->dropping)return CB_USB_LINE_NONE;
 if(!byte||line->used>=sizeof(line->text)-1){line->dropping=true;memset(line->text,0,sizeof(line->text));line->used=0;return CB_USB_LINE_NONE;}
 line->text[line->used++]=(char)byte;return CB_USB_LINE_NONE;
}
