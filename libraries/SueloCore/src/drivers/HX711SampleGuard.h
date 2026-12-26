#pragma once
#include <stdint.h>
namespace suelo {
// Reject absent post-read busy transition and invalid or repeatedly stuck codes.
// Read cadence belongs to HX711Driver; recovery never changes tare or scale.
class HX711SampleGuard {
public:
  enum Result { ACCEPT, SENTINEL, NO_BUSY_EDGE, STUCK };
  static constexpr uint32_t stuckCount=32;
  Result accept(int32_t raw,bool busyAfter){
    if(!busyAfter)return NO_BUSY_EDGE;
    if(raw==-1||raw==-8388608||raw==8388607)return SENTINEL;
    if(haveRaw&&raw==previous){if(++same>=stuckCount)return STUCK;}else{same=1;previous=raw;haveRaw=true;}
    return ACCEPT;
  }
  void reset(){haveRaw=false;same=0;}
private:
  bool haveRaw=false;uint32_t same=0;int32_t previous=0;
};
}
