#include "nearby_protocol.h"
#include "mbedtls/sha256.h"
#include <string.h>
#include <stdio.h>
bool cb_nearby_sha(const void *p,size_t n,uint8_t out[32]){return mbedtls_sha256(p,n,out,0)==0;}
bool cb_nearby_equal(const void *a,const void *b,size_t n){const uint8_t *x=a,*y=b;uint8_t d=0;for(size_t i=0;i<n;i++)d|=x[i]^y[i];return d==0;}
void cb_nearby_hex(const uint8_t *in,size_t n,char *out){static const char hex[]="0123456789abcdef";for(size_t i=0;i<n;i++){out[2*i]=hex[in[i]>>4];out[2*i+1]=hex[in[i]&15];}out[2*n]=0;}
bool cb_nearby_hmac(const uint8_t key[32],const void *data,size_t n,uint8_t out[32]){
 uint8_t pad[64],inner[32];mbedtls_sha256_context c;mbedtls_sha256_init(&c);
 for(size_t i=0;i<64;i++)pad[i]=(i<32?key[i]:0)^0x36;
 bool ok=mbedtls_sha256_starts(&c,0)==0&&mbedtls_sha256_update(&c,pad,64)==0&&mbedtls_sha256_update(&c,data,n)==0&&mbedtls_sha256_finish(&c,inner)==0;
 mbedtls_sha256_free(&c);mbedtls_sha256_init(&c);
 for(size_t i=0;i<64;i++)pad[i]=(i<32?key[i]:0)^0x5c;
 ok=ok&&mbedtls_sha256_starts(&c,0)==0&&mbedtls_sha256_update(&c,pad,64)==0&&mbedtls_sha256_update(&c,inner,32)==0&&mbedtls_sha256_finish(&c,out)==0;
 mbedtls_sha256_free(&c);memset(pad,0,sizeof(pad));memset(inner,0,sizeof(inner));return ok;
}
static void put32(uint8_t *p,uint32_t x){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(x>>(24-8*i));}
static uint32_t get32(const uint8_t *p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
bool cb_nearby_derive(const uint8_t shared[32],const uint8_t sn[16],const uint8_t rn[16],const uint8_t mh[32],const uint8_t th[32],uint8_t auth[32],char code[7],char psk[65]){
 uint8_t input[120]={0},root[32],value[32];memcpy(input,"Continue-nearby-v2",18);memcpy(input+24,sn,16);memcpy(input+40,rn,16);memcpy(input+56,mh,32);memcpy(input+88,th,32);
 bool ok=cb_nearby_hmac(shared,input,sizeof(input),root)&&cb_nearby_hmac(root,"CBNB-auth",9,auth)&&cb_nearby_hmac(root,"WPA2-PSK",8,value);
 if(ok)cb_nearby_hex(value,32,psk);
 ok=ok&&cb_nearby_hmac(root,"six-digit-SAS",13,value);if(ok)snprintf(code,7,"%06u",(unsigned)(get32(value)%1000000));
 memset(root,0,sizeof(root));memset(value,0,sizeof(value));return ok;
}
bool cb_nearby_header_encode(uint8_t out[CB_NEARBY_HEADER],const cb_nearby_packet_t *p,const uint8_t key[32]){
 if(!p||p->op<1||p->op>4||p->bytes>CB_NEARBY_CHUNK||!p->sequence)return false;
 memset(out,0,CB_NEARBY_HEADER);memcpy(out,"CBNB",4);out[4]=1;out[5]=p->op;out[6]=(uint8_t)(p->bytes>>8);out[7]=(uint8_t)p->bytes;
 put32(out+8,p->sequence);put32(out+12,p->item);put32(out+16,p->offset);put32(out+20,p->total);memcpy(out+24,p->digest,32);
 return cb_nearby_hmac(key,out,56,out+56);
}
bool cb_nearby_header_decode(cb_nearby_packet_t *p,const uint8_t in[CB_NEARBY_HEADER],const uint8_t key[32]){
 uint8_t mac[32];if(memcmp(in,"CBNB",4)||in[4]!=1||!cb_nearby_hmac(key,in,56,mac)||!cb_nearby_equal(mac,in+56,32))return false;
 cb_nearby_packet_t result={.op=in[5],.bytes=(uint16_t)((in[6]<<8)|in[7]),.sequence=get32(in+8),.item=get32(in+12),.offset=get32(in+16),.total=get32(in+20)};memcpy(result.digest,in+24,32);
 if(result.op<1||result.op>4||result.bytes>CB_NEARBY_CHUNK||!result.sequence)return false;
 *p=result;return true;
}

bool cb_nearby_title_encode(uint8_t out[CB_NEARBY_TITLE_PACKET_MAX],size_t *bytes,bool sending,
 const uint8_t local[16],const uint8_t peer[16],const uint8_t hash[32],
 const uint8_t bitmap[CB_NEARBY_TITLE_BYTES],unsigned index,const uint8_t key[32]){
 if(index>=CB_NEARBY_TITLE_PARTS)return false;
 size_t offset=index*CB_NEARBY_TITLE_CHUNK,n=CB_NEARBY_TITLE_BYTES-offset;
 if(n>CB_NEARBY_TITLE_CHUNK)n=CB_NEARBY_TITLE_CHUNK;
 memcpy(out,"NBT2",4);out[4]=sending;memcpy(out+5,local,16);memcpy(out+21,peer,16);
 memcpy(out+37,hash,32);out[69]=(uint8_t)index;out[70]=(uint8_t)n;memcpy(out+71,bitmap+offset,n);
 *bytes=71+n+32;return cb_nearby_hmac(key,out,71+n,out+71+n);
}
bool cb_nearby_title_accept(uint8_t bitmap[CB_NEARBY_TITLE_BYTES],uint16_t *parts,
 const uint8_t *p,size_t n,bool peer_sending,const uint8_t peer[16],const uint8_t local[16],
 const uint8_t hash[32],const uint8_t key[32]){
 if(n<103||n>CB_NEARBY_TITLE_PACKET_MAX||memcmp(p,"NBT2",4)||p[4]!=(uint8_t)peer_sending||
  memcmp(p+5,peer,16)||memcmp(p+21,local,16)||memcmp(p+37,hash,32)||p[69]>=CB_NEARBY_TITLE_PARTS)return false;
 size_t offset=p[69]*CB_NEARBY_TITLE_CHUNK,expected=CB_NEARBY_TITLE_BYTES-offset;
 if(expected>CB_NEARBY_TITLE_CHUNK)expected=CB_NEARBY_TITLE_CHUNK;
 uint8_t mac[32];if(p[70]!=expected||n!=103+expected||!cb_nearby_hmac(key,p,n-32,mac)||!cb_nearby_equal(mac,p+n-32,32))return false;
 memcpy(bitmap+offset,p+71,expected);*parts|=(uint16_t)(1u<<p[69]);return true;
}
bool cb_nearby_title_complete(const uint8_t bitmap[CB_NEARBY_TITLE_BYTES],uint16_t parts,const uint8_t hash[32]){
 uint8_t actual[32];return parts==((1u<<CB_NEARBY_TITLE_PARTS)-1)&&cb_nearby_sha(bitmap,CB_NEARBY_TITLE_BYTES,actual)&&cb_nearby_equal(actual,hash,32);
}
