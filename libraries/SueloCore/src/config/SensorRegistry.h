#pragma once
#include <Arduino.h>
namespace suelo {
enum class Role:uint8_t { EvapInlet, CompOutlet, EarthOutlet, EarthInlet, Earth60, Earth120, Count };
enum class Bus:uint8_t { JTMP, JFAN };
struct Binding { Role role; Bus bus; uint8_t rom[8]; };
extern const Binding factoryBindings[];
extern const size_t factoryBindingCount;
const char* roleName(Role r);
// Overrides are per physical device, not shared across machines. An override
// replaces the factory aliases for that role; no guessed assignments.
class SensorRegistry {
 public: bool load(const char* device); bool assign(Role role, Bus bus, const uint8_t* rom); bool clear(Role role);
 int resolve(Bus bus,const uint8_t* rom) const;
 private: char ns[16]={}; Binding overrides[6]={}; bool used[6]={};
};
}
