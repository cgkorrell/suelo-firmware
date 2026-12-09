#pragma once
#include <cstdint>
using TaskHandle_t=void*;
constexpr int pdPASS=1,tskIDLE_PRIORITY=0,eSetValueWithOverwrite=0;
constexpr uint32_t portMAX_DELAY=UINT32_MAX;
inline uint32_t pdMS_TO_TICKS(uint32_t ms){return ms;}
