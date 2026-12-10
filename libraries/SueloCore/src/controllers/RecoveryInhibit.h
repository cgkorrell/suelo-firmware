#pragma once
#include <stdint.h>
namespace suelo {
// Applies at first known native status after ESP boot or a stale-status episode.
// Not an independent electrical interlock: physical compressor state is not measured.
class RecoveryInhibit {
public:
  enum State : uint8_t { WAIT_STATUS, PENDING, SAFE, FAILED };
  enum Action : uint8_t { NONE, INHIBIT, MUTE };
  State state=WAIT_STATUS;
  uint32_t requestedAt=0;
  bool ready() const {return state==SAFE;}
  // Observe the loss even while AUTO owns the link, but never compete for actuators.
  void observeLoss(bool valid){if(!valid&&state==SAFE)state=WAIT_STATUS;}
  Action tick(uint32_t now,bool valid,bool on,bool relay,bool inhibited,bool busy,bool muted){
    observeLoss(valid);
    const bool safe=valid&&!relay&&(!on||inhibited);
    if(state==FAILED)return NONE;
    if(state==SAFE)return NONE;
    if(state==PENDING){
      if(safe&&!busy){state=SAFE;return NONE;}
      if(!valid||!busy||now-requestedAt>=10000){state=FAILED;return MUTE;}
      return NONE;
    }
    if(!valid||busy||muted)return NONE;
    if(safe){state=SAFE;return NONE;}
    state=PENDING;requestedAt=now;return INHIBIT;
  }
  void reject(){state=FAILED;}
  static const char* name(State s){switch(s){case SAFE:return "CLEAR";case PENDING:return "INHIBIT_PENDING";case FAILED:return "FAILED";default:return "WAIT_STATUS";}}
};
}
