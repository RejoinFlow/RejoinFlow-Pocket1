#pragma once
#include "app.h"
bool cb_aux_take(void);
void cb_aux_give(void);
bool cb_aux_read(uint8_t,uint8_t,uint8_t *,size_t);
bool cb_aux_write(uint8_t,uint8_t,const uint8_t *,size_t);
bool cb_write_bytes(uint8_t,uint8_t,const uint8_t *,size_t);
bool cb_clock_start(void);
void cb_clock_sync(uint64_t,int,bool);
void cb_clock_sync_source(uint64_t,int,bool,const char *);
void cb_clock_status(cJSON *);
bool cb_haptic_start(void);
void cb_haptic_recording(bool);
void cb_haptic_continuous(bool enabled);
bool cb_haptic_sampling(void);
bool cb_haptic_motion_blocked(void);
void cb_haptic_finished(bool fault);
void cb_haptic_rejected(void);
void cb_haptic_status(cJSON *);

void cb_review_haptic(void);
void cb_review_light(void);
