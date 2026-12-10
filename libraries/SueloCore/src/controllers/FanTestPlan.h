#pragma once
#include <stdint.h>
namespace suelo {
// A target every 60 s; 20 targets per stage. Never returns current speed.
struct FanTestPlan {
  static constexpr unsigned count=60;
  static constexpr uint32_t intervalMs=60000, durationMs=3600000;
  static unsigned stage(unsigned slot){return slot/20;}
  static int target(unsigned slot,int actual,uint32_t& seed){
    if(slot>=count||actual<0||actual>2)return -1;
    switch(stage(slot)){
      case 0:return (actual+1)%3;
      case 1:return actual==2?0:2;
      default:seed=1664525u*seed+1013904223u;return (actual+1+int((seed>>16)&1))%3;
    }
  }
  static bool due(uint32_t elapsed,unsigned slot){return slot<count&&elapsed<durationMs&&elapsed>=slot*intervalMs;}
};
}
