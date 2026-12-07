#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "cJSON.h"
void cb_imu_task(void *);
void cb_imu_status(cJSON *);
void cb_imu_diagnostics_status(cJSON *);
typedef struct {
    const char *state;
    unsigned sequence;
    int64_t age_ms;
    double accel[3], gyro[3], pitch, roll;
    bool ready, tilt;
} cb_imu_view_t;
void cb_imu_view_locked(cb_imu_view_t *);
void cb_imu_retry(unsigned);
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_imu_leave_standby(void);
/* The display worker publishes when previously shown ink is parked and can wake. */
void cb_imu_set_display_parked(bool parked);
bool cb_display_motion_wake(void);
uint32_t cb_imu_home_input_epoch(void);
#endif
/* An epoch ties a sampled gesture to the same eligible Home on the key task. */
uint32_t cb_imu_record_window(void);
void cb_imu_queue_record(uint32_t epoch);
void cb_imu_cancel_gesture(void);
