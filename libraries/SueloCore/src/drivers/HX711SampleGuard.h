#pragma once
#include <stdint.h>
namespace suelo {
// Require a conversion-ready transition, plausible cadence and non-sentinel data.
// An isolated -1 can be a legal ADC word; for this calibrated application reject
// it conservatively. Repeated identical non-sentinel codes are suspicious, not
// proof of electrical failure. Never change tare or scale on recovery.
class HX711SampleGuard {
public:
  enum Result { ACCEPT, SENTINEL, NO_BUSY_EDGE, TOO_FAST, STUCK };
  static constexpr uint32_t minPeriodUs=10000, stuckCount=32;
  Result accept(int32_t raw,uint32_t nowUs,bool busyAfter){
    bool fast=seen&&uint32_t(nowUs-lastUs)<minPeriodUs;
    seen=true;lastUs=nowUs;
    if(!busyAfter)return NO_BUSY_EDGE;
    if(fast)return TOO_FAST;
    if(raw==-1||raw==-8388608||raw==8388607)return SENTINEL;
    if(haveRaw&&raw==previous){if(++same>=stuckCount)return STUCK;}else{same=1;previous=raw;haveRaw=true;}
    return ACCEPT;
  }
  void reset(){seen=false;haveRaw=false;same=0;}
private:
  bool seen=false,haveRaw=false;uint32_t lastUs=0,same=0;int32_t previous=0;
};
}
