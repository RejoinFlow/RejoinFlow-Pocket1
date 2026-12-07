#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"
#include "hardware_test_board.h"
/* Only audited local modules call these. Writes are never forwarded from USB registers. */
bool ht_read(uint8_t address, uint8_t reg, uint8_t *values, size_t count);
bool ht_write(uint8_t address, uint8_t reg, uint8_t value);
bool ht_rail(unsigned rail, bool on);
/* V3 screen supply: on = DCDC5 3.3V + enable, then EPD_PWR_CTL high; off = reverse, restoring the DCDC5 setpoint. */
bool ht_epd_power(bool on);
/* EPD_PWR_CTL driven low and DCDC5 enable (0x80 bit4) read back as 0. */
bool ht_epd_power_off_verified(void);
/* Reserve an exclusive output. kind >= 5 is for audited extension workers. */
bool ht_begin_output(int kind, unsigned timeout_ms);
bool ht_cancelled(void);
void ht_finish_output(void);
bool ht_reply(int id, const char *op, bool ok, cJSON *data, const char *error);
void ht_motor_test(int id, const cJSON *args);
void ht_epd_test(int id, const cJSON *args);
void ht_tf_test(int id, const cJSON *args);
