#include "usb_command_line.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 cb_usb_line_t line={0};for(unsigned i=0;i<2048;i++)assert(cb_usb_line_byte(&line,'a')==CB_USB_LINE_NONE);
 assert(cb_usb_line_byte(&line,'\n')==CB_USB_LINE_READY&&strlen(line.text)==2048);cb_usb_line_reset(&line);
 for(unsigned i=0;i<2049;i++)assert(cb_usb_line_byte(&line,'s')==CB_USB_LINE_NONE);
 const char *suffix="wifi profiles";for(size_t i=0;i<strlen(suffix);i++)assert(cb_usb_line_byte(&line,(uint8_t)suffix[i])==CB_USB_LINE_NONE);
 assert(cb_usb_line_byte(&line,'\n')==CB_USB_LINE_REJECTED&&!line.text[0]);cb_usb_line_reset(&line);
 assert(cb_usb_line_byte(&line,'x')==CB_USB_LINE_NONE);assert(cb_usb_line_byte(&line,0)==CB_USB_LINE_NONE);assert(cb_usb_line_byte(&line,'\n')==CB_USB_LINE_REJECTED);cb_usb_line_reset(&line);
 const char *good="wifi-profiles\r\n";int result=0;for(size_t i=0;i<strlen(good);i++)result=cb_usb_line_byte(&line,(uint8_t)good[i]);assert(result==CB_USB_LINE_READY&&!strcmp(line.text,"wifi-profiles"));cb_usb_line_reset(&line);
 assert(cb_usb_line_byte(&line,'\n')==CB_USB_LINE_NONE);puts("PASS USB line: 2048-byte bound, overflow/NUL rejection without suffix execution, CRLF, reset and secret-buffer clearing");return 0;
}
