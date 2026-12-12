#pragma once
#include <stdint.h>
#include <string.h>
namespace suphealth {
constexpr uint32_t REST_MS=5000, FRESH_MS=25000, VERIFY_MS=180000;
inline bool expired(uint32_t now,uint32_t at,uint32_t interval){return uint32_t(now-at)>=interval;}
inline bool recoverable(const char* reason){
 return reason && (!strcmp(reason,"[SUP1] CONTACT_FAULT target=AWG1 reason=unexpected_actuation; local fault clear required") || !strcmp(reason,"[SUP1] CONTACT_FAULT target=AWG2 reason=unexpected_actuation; local fault clear required"));
}
struct RecoveryInputs {bool enabled,hardware,storage,otaIdle,disarmed,resting,stableRest,startup,clean,notMaintenance,noFlight;};
inline bool recoverySafe(const RecoveryInputs& x){return x.enabled&&x.hardware&&x.storage&&x.otaIdle&&x.disarmed&&x.resting&&x.stableRest&&x.startup&&x.clean&&x.notMaintenance&&x.noFlight;}
enum class HealthState { NONE, OK, BUSY, RESTART_SAFE };
inline bool autoSafe(bool opted,bool spent,bool fresh,bool twoRequests,bool policy,bool armed,bool network,bool interlocks,HealthState state){return opted&&!spent&&fresh&&twoRequests&&policy&&armed&&network&&interlocks&&state==HealthState::RESTART_SAFE;}
enum class BootResult { UNVERIFIED, PENDING, VERIFIED, TIMEOUT, RELAY_FAIL };
inline BootResult bootResult(bool relayOK,bool knownBefore,bool freshAfter,bool differentBoot,bool timedOut){if(!relayOK)return BootResult::RELAY_FAIL;if(!knownBefore)return BootResult::UNVERIFIED;if(timedOut)return BootResult::TIMEOUT;if(freshAfter&&differentBoot)return BootResult::VERIFIED;return BootResult::PENDING;}
}
