#pragma once
#include <Arduino.h>
namespace suelo {class FanDriver {public:void begin(int pin);bool benchDuty(unsigned percent);bool manualDuty(unsigned percent);void release();bool available()const{return gpio>=0;}bool active()const{return attached;}unsigned duty()const{return lastDuty;}void update();private:int gpio=-1;bool attached=false,hold=false;unsigned lastDuty=0;uint32_t since=0;};}
