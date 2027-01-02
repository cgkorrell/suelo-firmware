#pragma once
#include <stdint.h>
namespace supshelly {
enum class Mode : uint8_t { OFF, ON, AUTO };
enum class Activity : uint8_t { IDLE, ACTIVE, UNKNOWN };
inline bool demand(Mode mode,Activity a,Activity b,bool previous){
 if(mode==Mode::ON)return true;
 if(mode==Mode::OFF)return false;
 if(a==Activity::ACTIVE||b==Activity::ACTIVE)return true;
 return (a==Activity::UNKNOWN||b==Activity::UNKNOWN)&&previous;
}
inline const char* modeName(Mode m){return m==Mode::AUTO?"AUTO":m==Mode::ON?"ON":"OFF";}
}
