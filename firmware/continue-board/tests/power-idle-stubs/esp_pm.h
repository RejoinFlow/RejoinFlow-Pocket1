#pragma once
#include <stdbool.h>
#include "esp_err.h"
typedef struct {int count,type;} *esp_pm_lock_handle_t;
typedef struct {int max_freq_mhz,min_freq_mhz;bool light_sleep_enable;} esp_pm_config_t;
#define ESP_PM_NO_LIGHT_SLEEP 1
#define ESP_PM_CPU_FREQ_MAX 2
int esp_pm_lock_create(int,int,const char *,esp_pm_lock_handle_t *);
int esp_pm_lock_acquire(esp_pm_lock_handle_t);
int esp_pm_lock_release(esp_pm_lock_handle_t);
int esp_pm_configure(const esp_pm_config_t *);
