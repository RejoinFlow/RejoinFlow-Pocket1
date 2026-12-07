#pragma once
#include "../../key-wakeup-stubs/driver/gpio.h"
typedef void (*gpio_isr_t)(void *);
int gpio_get_level(int);
int gpio_install_isr_service(int);
int gpio_isr_handler_add(int,gpio_isr_t,void *);
