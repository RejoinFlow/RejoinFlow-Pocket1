#pragma once
#include <stdint.h>
void vTaskDelay(uint32_t);
void vTaskDelete(void *);
typedef void *TaskHandle_t;
static inline TaskHandle_t xTaskGetCurrentTaskHandle(void){return (void *)1;}
static inline void xTaskNotifyGive(TaskHandle_t h){(void)h;}
static inline unsigned ulTaskNotifyTake(int clear,unsigned timeout){(void)clear;vTaskDelay(timeout);return 0;}

static inline unsigned uxTaskGetStackHighWaterMark(TaskHandle_t h){(void)h;return 4096;}
