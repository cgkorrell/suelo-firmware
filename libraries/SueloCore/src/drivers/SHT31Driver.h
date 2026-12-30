#pragma once
#include <Wire.h>
#include "../Health.h"
namespace suelo {
class SHT31Driver {public: Reading temperature,humidity; void begin(TwoWire& wire,uint8_t address); void update(); bool measurementPending()const{return state!=0;} private: TwoWire* w=nullptr;uint8_t addr=0x44;uint32_t when=0;uint8_t state=0;bool command(uint16_t c);void fail();};
}
