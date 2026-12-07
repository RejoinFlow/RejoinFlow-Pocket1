#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef int gpio_mode_t;
#define GPIO_MODE_INPUT 1
#define GPIO_MODE_OUTPUT 2
#define GPIO_MODE_INPUT_OUTPUT 3
typedef struct { uint64_t pin_bit_mask; gpio_mode_t mode; int pull_up_en,pull_down_en,intr_type; } gpio_config_t;
esp_err_t gpio_config(const gpio_config_t *);
esp_err_t gpio_set_level(int,uint32_t);
int gpio_get_level(int);
esp_err_t gpio_set_direction(int,gpio_mode_t);
#ifdef CB_TEST_IMU_WAKE
#define ESP_INTR_FLAG_IRAM 1
#define ESP_ERR_INVALID_STATE 0x103
#define GPIO_INTR_HIGH_LEVEL 5
#define GPIO_PULLDOWN_ENABLE 1
esp_err_t gpio_sleep_sel_dis(int);
esp_err_t gpio_install_isr_service(int);
esp_err_t gpio_isr_handler_add(int,void (*)(void *),void *);
esp_err_t gpio_intr_enable(int);
esp_err_t gpio_intr_disable(int);
esp_err_t gpio_wakeup_enable(int,int);
esp_err_t gpio_wakeup_disable(int);
esp_err_t gpio_set_intr_type(int,int);
#endif
