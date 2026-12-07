#pragma once
#include <stdint.h>
#define ESP_OK 0
typedef struct esp_timer *esp_timer_handle_t;
typedef struct {
    void (*callback)(void *);
    int dispatch_method;
    const char *name;
} esp_timer_create_args_t;
enum { ESP_TIMER_TASK };
int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *timer);
int esp_timer_start_once(esp_timer_handle_t timer, uint64_t delay);
int esp_timer_stop(esp_timer_handle_t timer);
int esp_timer_delete(esp_timer_handle_t timer);
