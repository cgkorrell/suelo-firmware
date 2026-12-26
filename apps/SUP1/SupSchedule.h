#pragma once
#include <stdint.h>
namespace supsite {
// Retain a selected eligible unit until the requested count or availability changes.
inline uint8_t select(unsigned count,uint8_t available,uint8_t previous,uint32_t seconds1,uint32_t seconds2){
 available&=3;if(!count)return 0;if(count>=2||available!=3)return available;
 if(previous==1||previous==2)return previous;
 return seconds1<=seconds2?1:2;
}
inline unsigned demand(bool valid,float t,float rh,float soc,float solar,float minT,float minRH,float soc1,float soc2,float solar1,float solar2){
 if(!valid||t<minT||rh<minRH||soc<soc1||solar<solar1)return 0;
 return soc>=soc2&&solar>=solar2?2:1;
}
inline bool startDue(bool sent,uint32_t now,uint32_t last){return !sent||uint32_t(now-last)>=10000;}
// Three sends at most, on fresh authenticated challenges during approximately 20 seconds.
inline bool commandRetryAllowed(unsigned attempts,uint32_t now,uint32_t first){return attempts<3&&uint32_t(now-first)<=22000;}
inline bool commandAckTimedOut(uint32_t now,uint32_t first){return uint32_t(now-first)>=32000;}
}
