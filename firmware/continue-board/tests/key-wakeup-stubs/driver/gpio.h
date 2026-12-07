#pragma once
#include "esp_err.h"
typedef int gpio_int_type_t;
enum {GPIO_INTR_DISABLE,GPIO_INTR_POSEDGE,GPIO_INTR_NEGEDGE,GPIO_INTR_ANYEDGE,GPIO_INTR_LOW_LEVEL,GPIO_INTR_HIGH_LEVEL};
int gpio_intr_disable(int);
int gpio_intr_enable(int);
int gpio_set_intr_type(int,gpio_int_type_t);
int gpio_wakeup_enable(int,gpio_int_type_t);
