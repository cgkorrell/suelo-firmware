#pragma once
#include <HX711.h>
#include "../Health.h"
namespace suelo {class HX711Driver {public: Reading grams; Health health; long raw=0;void begin(int dat,int clk);void update();bool tare();bool calibrate(float mass);bool calibrated()const{return zeroed&&scale!=0;}bool busy()const{return job!=0;} private:HX711 hx;uint8_t job=0,n=0;int64_t sum=0;double zero=0,scale=0,known=0;bool zeroed=false;uint32_t started=0,last=0;};}
