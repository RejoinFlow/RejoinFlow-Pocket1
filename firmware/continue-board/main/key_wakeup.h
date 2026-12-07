#pragma once
#include <stdbool.h>
/* Active-low keys and PMIC IRQ share their interrupt type with light-sleep wake. */
bool cb_key_wakeup_arm(int pin, bool low);
void cb_key_wakeup_mask(int pin);
