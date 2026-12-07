#pragma once
#include "app.h"
void cb_tools_init(void);
void cb_tools_cloud_shake(bool);
void cb_tools_cloud_knock(bool);
bool cb_tools_knock_enabled(void);
bool cb_tools_knock_allowed_locked(void);
void cb_tools_config(const cJSON *);
void cb_tools_status(cJSON *);
bool cb_tools_key(const char *,bool);
void cb_tools_motion(const double [3],const double [3]);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_tools_motion_reset(void);
#endif
bool cb_tools_motion_polling(void);
bool cb_tools_shake_allowed_locked(void);
bool cb_navigation_send(const char *,bool);

bool cb_navigation_remote(const char *,bool);
void cb_key_remote(const char *,bool);
bool cb_tools_controller_active(void);

void cb_tools_exit(void);
void cb_tools_dictation_started_locked(void);
unsigned cb_tools_view(void);
void cb_tools_frame(uint8_t *,unsigned);
void cb_tools_chord_init(bool left,bool right,uint64_t now);
/* Bits 0/1 suppress only the participating left/right press, including this
   scan's trailing release event. A later press on either side is independent. */
unsigned cb_tools_chord(bool left,bool right,uint64_t now);
