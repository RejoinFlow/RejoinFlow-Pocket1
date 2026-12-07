#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum {CB_NEARBY_CHUNK=24000,CB_NEARBY_HEADER=88,CB_NEARBY_MANIFEST_MAX=196608,
 CB_NEARBY_PAGE_MAX=60000,CB_NEARBY_WINDOW_MS=120000,CB_NEARBY_MAX_PEERS=4,CB_NEARBY_TITLE_BYTES=1856,CB_NEARBY_TITLE_CHUNK=128,
 CB_NEARBY_TITLE_PARTS=15,CB_NEARBY_TITLE_PACKET_MAX=231};
typedef struct {uint8_t op;uint32_t sequence,item,offset,total;uint16_t bytes;uint8_t digest[32];} cb_nearby_packet_t;
bool cb_nearby_sha(const void *,size_t,uint8_t[32]);
bool cb_nearby_hmac(const uint8_t key[32],const void *,size_t,uint8_t[32]);
bool cb_nearby_equal(const void *,const void *,size_t);
void cb_nearby_hex(const uint8_t *,size_t,char *);
bool cb_nearby_derive(const uint8_t shared[32],const uint8_t sender_nonce[16],
 const uint8_t receiver_nonce[16],const uint8_t manifest_hash[32],const uint8_t title_hash[32],uint8_t auth[32],char code[7],char psk[65]);
bool cb_nearby_header_encode(uint8_t[CB_NEARBY_HEADER],const cb_nearby_packet_t *,const uint8_t key[32]);
bool cb_nearby_header_decode(cb_nearby_packet_t *,const uint8_t[CB_NEARBY_HEADER],const uint8_t key[32]);

/* Selected-peer metadata only, never a book page. No confirmation until complete. */
bool cb_nearby_title_encode(uint8_t out[CB_NEARBY_TITLE_PACKET_MAX],size_t *bytes,bool sending,
 const uint8_t local_nonce[16],const uint8_t peer_nonce[16],const uint8_t title_hash[32],
 const uint8_t bitmap[CB_NEARBY_TITLE_BYTES],unsigned index,const uint8_t key[32]);
bool cb_nearby_title_accept(uint8_t bitmap[CB_NEARBY_TITLE_BYTES],uint16_t *parts,
 const uint8_t *packet,size_t bytes,bool peer_sending,const uint8_t peer_nonce[16],
 const uint8_t local_nonce[16],const uint8_t title_hash[32],const uint8_t key[32]);
bool cb_nearby_title_complete(const uint8_t bitmap[CB_NEARBY_TITLE_BYTES],uint16_t parts,const uint8_t hash[32]);
