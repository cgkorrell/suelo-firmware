#pragma once
#include <Arduino.h>
namespace suelo {class FanDriver {public:void begin(int pin);bool benchDuty(unsigned percent);void release();void update();private:int gpio=-1;bool attached=false;uint32_t since=0;};}
