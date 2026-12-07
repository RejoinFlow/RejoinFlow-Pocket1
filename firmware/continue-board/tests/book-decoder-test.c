#include "book_decoder.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
int main(void){
 unsigned char source[52280],out[52281],compressed[60000];
 for(unsigned i=0;i<sizeof(source);i++)source[i]=(unsigned char)(i%97);
 uLongf n=sizeof(compressed);assert(compress2(compressed,&n,source,sizeof(source),9)==Z_OK);
 cb_book_decode_result_t result;
 assert(cb_book_decode(out,sizeof(source),compressed,n,&result));
 assert(!strcmp(result.stage,"done")&&result.input_bytes==n&&result.output_bytes==sizeof(source)&&!memcmp(out,source,sizeof(source)));
 assert(!cb_book_decode(out,sizeof(source),compressed,n-1,&result));
 compressed[n]=0;assert(!cb_book_decode(out,sizeof(source),compressed,n+1,&result)&&!strcmp(result.stage,"trailing_data"));
 compressed[n-1]^=1;assert(!cb_book_decode(out,sizeof(source),compressed,n,&result)&&!strcmp(result.stage,"checksum"));compressed[n-1]^=1;
 assert(!cb_book_decode(out,sizeof(source)+1,compressed,n,&result)&&!strcmp(result.stage,"output_length"));
 assert(!cb_book_decode(out,sizeof(source)-1,compressed,n,&result));
 assert(cb_book_decode(out,sizeof(source),compressed,n,&result));
 puts("PASS real tinfl: exact length, all input consumed, truncated/oversized/Adler rejection, workspace reused after failure");return 0;
}
