#pragma once
#include <OneWire.h>
#include "../Health.h"
#include "../config/SensorRegistry.h"
namespace suelo {
class DS18B20Driver {public: Reading readings[6]; void begin(int pin,Bus bus,SensorRegistry& registry); void update(); void printInventory(Stream& out) const; bool observed(const uint8_t* rom) const; private: struct Probe {uint8_t rom[8];int role;bool powered;float temp;}; Probe probes[16];uint8_t count=0;OneWire wire;SensorRegistry* reg=nullptr;Bus bus=Bus::JTMP;uint32_t when=0;bool converting=false;bool clean=false;int8_t single=-1;void scan();void finish();void readProbe(Probe& p);void publish();bool startNext();};
}
