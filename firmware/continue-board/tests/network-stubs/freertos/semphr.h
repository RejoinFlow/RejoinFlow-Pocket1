#pragma once
typedef void *SemaphoreHandle_t;
int xSemaphoreTake(SemaphoreHandle_t,unsigned);
void xSemaphoreGive(SemaphoreHandle_t);