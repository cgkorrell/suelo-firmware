#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
namespace suelo {
// Separate versioned NVS key; raw sensor drivers and calibration history unchanged.
struct TemperatureOffsets {
  enum Channel { EVAP, HOT, EARTH, INLET, OUTLET, COUNT };
  float values[COUNT]={};
  static constexpr float limit=5.f;
  static const char* name(unsigned i){static const char* const names[]={"EVAP_INLET","COMP_OUTLET","EARTH_TUBE_OUTLET","SHT_INLET_C","SHT_OUTLET_C"};return i<COUNT?names[i]:"UNKNOWN";}
  static int channel(const char* n){for(unsigned i=0;i<COUNT;++i)if(!strcmp(n,name(i)))return int(i);return -1;}
  static bool allowed(float v){return isfinite(v)&&fabsf(v)<=limit;}
  bool valid()const{for(float v:values)if(!allowed(v))return false;return true;}
  bool set(unsigned i,float v){if(i>=COUNT||!allowed(v))return false;values[i]=v;return true;}
  float apply(unsigned i,float raw)const{return i<COUNT&&isfinite(raw)?raw+values[i]:NAN;}
};
}
