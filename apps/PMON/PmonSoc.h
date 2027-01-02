#pragma once
#include "EP48100Pace.h"
#include <math.h>

namespace pmon {
struct BankEstimate {
  float soc=NAN;
  unsigned peers=0;
  bool capped=false;
};
// Use only fresh, decoded 16-cell packs. Small over-full readings have
// been observed on the field battery; retain raw Ah in diagnostics.
// Reject grossly inconsistent capacity rather than presenting a false full pack.
inline bool usableSoc(const ep48100::Analog& a, bool fresh) {
  return fresh && a.valid && a.cellCount==16 && a.fullCentiAh>0 &&
    uint32_t(a.remainingCentiAh)*100u <= uint32_t(a.fullCentiAh)*110u;
}
inline float boundedSoc(const ep48100::Analog& a) {
  return a.remainingCentiAh>a.fullCentiAh ? 100.0f : a.socPct();
}
inline BankEstimate estimate(const ep48100::Analog& a, bool freshA,
                            const ep48100::Analog& b, bool freshB) {
  BankEstimate result;
  uint32_t remain=0, full=0;
  const ep48100::Analog* packs[]={&a,&b};
  const bool fresh[]={freshA,freshB};
  for(unsigned i=0;i<2;++i) {
    const auto& p=*packs[i];
    if(!usableSoc(p,fresh[i])) continue;
    ++result.peers;
    result.capped |= p.remainingCentiAh>p.fullCentiAh;
    remain += p.remainingCentiAh>p.fullCentiAh ? p.fullCentiAh : p.remainingCentiAh;
    full += p.fullCentiAh;
  }
  if(full) result.soc=100.0f*remain/full;
  return result;
}
inline const char* source(const BankEstimate& s) {
  return s.peers==2 ? "DUAL_BMS" : s.peers==1 ? "SINGLE_BMS_ESTIMATE" : "UNAVAILABLE";
}
}
