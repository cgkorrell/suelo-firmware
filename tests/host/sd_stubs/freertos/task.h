#pragma once
#include "FreeRTOS.h"
#include <Arduino.h>
inline int xTaskCreatePinnedToCore(void(*)(void*),const char*,uint32_t,void*,int,TaskHandle_t* handle,int){*handle=reinterpret_cast<void*>(1);return pdPASS;}
inline int xTaskNotify(TaskHandle_t,uint32_t,int){return pdPASS;}
inline int xTaskNotifyWait(uint32_t,uint32_t,uint32_t*,uint32_t){return pdPASS;}
inline void vTaskDelay(uint32_t ticks){fakeMillis+=ticks;}

inline uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t){return 4096;}
