#pragma once
#include <stdint.h>
#include <limits.h>
namespace suelo {
// Calibrated grams are approximately mL for the reservoir water. Counters are
// updated from settled weight changes, never from every noisy HX sample.
struct AwgWaterAccounting {
  static constexpr uint32_t MAGIC=0x57415431; // WAT1
  uint32_t magic=MAGIC;
  int32_t baselineGrams=INT32_MIN;
  uint32_t producedMl=0,transferredMl=0;
  uint64_t poweredSeconds=0,compressorSeconds=0;
  bool valid()const{return magic==MAGIC&&producedMl<=4000000000UL&&transferredMl<=4000000000UL;}
  static void accumulate(uint32_t& total,uint32_t amount){
    total=UINT32_MAX-total<amount?UINT32_MAX:total+amount;
  }
  // The caller supplies a sample at most once every ~10 seconds after HX settles.
  // A threshold crossing needs two readings; the second must be consistent.
  int32_t pendingGrams=INT32_MIN;
  uint32_t pendingAt=0;
  bool observe(int32_t grams,uint32_t now,uint32_t& produced,uint32_t& transferred){
    produced=transferred=0;
    if(grams< -1000000||grams>1000000)return false;
    if(baselineGrams==INT32_MIN){baselineGrams=grams;return true;}
    int64_t delta=int64_t(grams)-baselineGrams;
    if(delta<25&&delta> -200){pendingGrams=INT32_MIN;return false;}
    if(pendingGrams==INT32_MIN){pendingGrams=grams;pendingAt=now;return false;}
    if(uint32_t(now-pendingAt)<5000)return false;
    int64_t tolerance=30+(delta<0?-delta:delta)/20;
    int64_t movement=int64_t(grams)-pendingGrams;
    if(movement< -tolerance||movement>tolerance){pendingGrams=grams;pendingAt=now;return false;}
    pendingGrams=INT32_MIN;baselineGrams=grams;
    if(delta>0){produced=uint32_t(delta);accumulate(producedMl,produced);}
    else{transferred=uint32_t(-delta);accumulate(transferredMl,transferred);}
    return true;
  }
  // Volatile observation state never forms part of the persisted record.
};
} // namespace suelo
