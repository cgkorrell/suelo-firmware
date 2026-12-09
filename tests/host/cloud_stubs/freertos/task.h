#pragma once
#include <freertos/FreeRTOS.h>
#include <Arduino.h>
inline void (*tickHook)()=nullptr;
inline int xTaskCreatePinnedToCore(void(*)(void*),const char*,uint32_t,void*,int,TaskHandle_t* handle,int){*handle=reinterpret_cast<void*>(1);return pdPASS;}
inline uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t){return 4096;}
inline void vTaskDelay(uint32_t ticks){fakeMillis+=ticks;if(tickHook)tickHook();}
