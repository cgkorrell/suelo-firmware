#pragma once
#include <Arduino.h>
namespace suelo {class TippingBucketDriver {public:void begin(int pin);uint32_t count();private:static void IRAM_ATTR edge(void* arg);portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;volatile uint32_t tips=0,last=0;volatile bool seen=false;};}
