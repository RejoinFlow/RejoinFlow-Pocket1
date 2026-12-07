#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "qrcodegen.h"
#define CB_PHONE_QR_BYTES qrcodegen_BUFFER_LEN_FOR_VERSION(10)
bool cb_phone_qr_encode(const char *hardware,const char *pop,uint8_t out[CB_PHONE_QR_BYTES]);
void cb_phone_qr_draw(uint8_t *frame,const uint8_t *qr);
/* Draw the public guide in a square, including the white four-module margin. */
bool cb_phone_wifi_guide_qr_draw(uint8_t *frame,unsigned x,unsigned y,unsigned side);
bool cb_phone_app_download_qr_draw(uint8_t *frame,unsigned x,unsigned y,unsigned side);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_phone_zhihu_question_qr_draw(uint8_t *frame,unsigned x,unsigned y,unsigned side,const char *question);
#endif
