#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_static_ink_decode(void *output,size_t expected,const void *input,size_t bytes);
#endif
typedef struct { const char *stage; size_t input_bytes,output_bytes; } cb_book_decode_result_t;
bool cb_book_decoder_init(void);
/* Called only by the display owner while holding the filesystem lock. */
bool cb_book_decode(void *output,size_t expected,const void *input,size_t bytes,cb_book_decode_result_t *result);
