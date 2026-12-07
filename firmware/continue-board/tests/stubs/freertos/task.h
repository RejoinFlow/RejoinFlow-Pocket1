#pragma once
#include <stdint.h>
void vTaskDelay(uint32_t);

int xTaskCreate(void (*)(void *),const char *,uint32_t,void *,unsigned,void **);

typedef void *TaskHandle_t;
static inline TaskHandle_t xTaskGetCurrentTaskHandle(void){return (void *)1;}
#ifdef CB_TEST_IMU_WAKE
typedef int BaseType_t;
#define pdFALSE 0
#define portYIELD_FROM_ISR() ((void)0)
void xTaskNotifyGive(TaskHandle_t);
void vTaskNotifyGiveFromISR(TaskHandle_t,BaseType_t *);
unsigned ulTaskNotifyTake(int,unsigned);
#else
static inline void xTaskNotifyGive(TaskHandle_t h){(void)h;}
static inline unsigned ulTaskNotifyTake(int clear,unsigned timeout){(void)clear;vTaskDelay(timeout);return 0;}
#endif

static inline unsigned uxTaskGetStackHighWaterMark(TaskHandle_t h){(void)h;return 4096;}
