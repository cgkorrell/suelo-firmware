#pragma once
#include <Arduino.h>
#include <math.h>
namespace suelo {
struct Health { uint32_t ok=0, fail=0, lastGood=0; bool valid=false; void mark(bool good){valid=good;if(good){++ok;lastGood=millis();}else ++fail;} };
struct Reading { float value=NAN; Health health; void set(float v){value=v;health.mark(isfinite(v));} void invalidate(){set(NAN);} bool fresh(uint32_t maxAge) const {return health.valid && uint32_t(millis()-health.lastGood)<=maxAge;} };
}
