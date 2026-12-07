#pragma once
typedef void *SemaphoreHandle_t;
#ifdef CB_TEST_LOCKS
int xSemaphoreTake(SemaphoreHandle_t,unsigned);
void xSemaphoreGive(SemaphoreHandle_t);
#else
static inline int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){(void)h;(void)ticks;return 1;}
static inline void xSemaphoreGive(SemaphoreHandle_t h){(void)h;}
#endif
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void){return (void *)1;}
