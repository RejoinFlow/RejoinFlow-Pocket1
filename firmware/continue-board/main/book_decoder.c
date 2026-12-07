#include "book_decoder.h"
#include "miniz.h"
#include <stdlib.h>
#if defined(CB_BOARD_V3_NON_TOUCH) && defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#endif
static tinfl_decompressor *workspace;
bool cb_book_decoder_init(void){
    if(!workspace)workspace=calloc(1,sizeof(*workspace));
    return workspace!=NULL;
}
bool cb_book_decode(void *output,size_t expected,const void *input,size_t bytes,cb_book_decode_result_t *result){
    *result=(cb_book_decode_result_t){.stage="allocation"};
    if(!output||!input||!bytes||!expected||!cb_book_decoder_init())return false;
    tinfl_init(workspace);
    size_t consumed=bytes,produced=expected;
    /* The ROM mem_to_mem helper allocates 11056 bytes on the caller stack.
       Its low-level counterpart uses our retained heap workspace instead. */
    tinfl_status status=tinfl_decompress(workspace,input,&consumed,output,output,&produced,
        TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    result->input_bytes=consumed;result->output_bytes=produced;
    result->stage=status==TINFL_STATUS_ADLER32_MISMATCH?"checksum":status!=TINFL_STATUS_DONE?"decompress":
        consumed!=bytes?"trailing_data":produced!=expected?"output_length":"done";
    return status==TINFL_STATUS_DONE&&consumed==bytes&&produced==expected;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_static_ink_decode(void *output,size_t expected,const void *input,size_t bytes){
    /* The display task can draw while the reader owns its decoder. Keep the
       separate workspace off the task's stack and out of internal RAM. */
    static tinfl_decompressor *decoder;
#ifdef ESP_PLATFORM
    if(!decoder)decoder=heap_caps_malloc(sizeof(*decoder),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    if(!decoder)decoder=malloc(sizeof(*decoder));
#endif
    if(!decoder)return false;
    tinfl_init(decoder);
    size_t consumed=bytes,produced=expected;
    return tinfl_decompress(decoder,input,&consumed,output,output,&produced,
        TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF)==TINFL_STATUS_DONE&&
        consumed==bytes&&produced==expected;
}
#endif
