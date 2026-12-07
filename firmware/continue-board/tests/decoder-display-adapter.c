#define cb_book_decode cb_book_decode_real
#include "../main/book_decoder.c"
#undef cb_book_decode
bool reader_fail_decode;
bool cb_book_decode(void *out,size_t size,const void *in,size_t bytes,cb_book_decode_result_t *result){
 if(reader_fail_decode){*result=(cb_book_decode_result_t){.stage="decompress"};return false;}
 return cb_book_decode_real(out,size,in,bytes,result);
}
