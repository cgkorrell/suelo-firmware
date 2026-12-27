#pragma once
#include <stdint.h>
#include <string.h>
namespace suphealth {
constexpr uint32_t FRESH_MS=25000, VERIFY_MS=180000;
inline bool expired(uint32_t now,uint32_t at,uint32_t interval){return uint32_t(now-at)>=interval;}
// Physical readiness only; reboot verification and persistent counters are diagnostic.
inline const char* resetBlocker(bool hardware,bool ota,bool reboot,bool active,bool resting,bool cooldown){
 if(!hardware)return "hardware_init_failed";
 if(ota)return "ota_interlock";
 if(reboot)return "reboot_pending";
 if(active)return "busy";
 if(!resting)return "contacts_not_resting";
 if(cooldown)return "cooldown";
 return nullptr;
}
enum class HealthState { NONE, OK, BUSY, RESTART_SAFE };
enum class BootResult { UNVERIFIED, PENDING, VERIFIED, TIMEOUT, RELAY_FAIL };
inline BootResult bootResult(bool relayOK,bool knownBefore,bool freshAfter,bool differentBoot,bool timedOut){if(!relayOK)return BootResult::RELAY_FAIL;if(!knownBefore)return BootResult::UNVERIFIED;if(timedOut)return BootResult::TIMEOUT;if(freshAfter&&differentBoot)return BootResult::VERIFIED;return BootResult::PENDING;}
}
