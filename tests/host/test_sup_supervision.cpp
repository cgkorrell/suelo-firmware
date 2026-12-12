#include "../../apps/SUP1/SupSupervisionPolicy.h"
#include <cassert>
#include <iostream>
int main(){using namespace suphealth;
 RecoveryInputs good{true,true,true,true,true,true,true,true,true,true,true};assert(recoverySafe(good));
 bool RecoveryInputs::*fields[]={&RecoveryInputs::enabled,&RecoveryInputs::hardware,&RecoveryInputs::storage,&RecoveryInputs::otaIdle,&RecoveryInputs::disarmed,&RecoveryInputs::resting,&RecoveryInputs::stableRest,&RecoveryInputs::startup,&RecoveryInputs::clean,&RecoveryInputs::notMaintenance,&RecoveryInputs::noFlight};
 for(auto f:fields){auto x=good;x.*f=false;assert(!recoverySafe(x));}
 assert(recoverable("[SUP1] CONTACT_FAULT target=AWG2 reason=unexpected_actuation; local fault clear required"));
 assert(recoverable("[SUP1] CONTACT_FAULT target=AWG1 reason=unexpected_actuation; local fault clear required"));
 for(auto s:{"interrupted reset; inspect target","timer_or_gpio","failed_to_return_to_rest","unexpected_actuation",""})assert(!recoverable(s));
 assert(autoSafe(true,false,true,true,true,true,true,true,HealthState::RESTART_SAFE));
 for(int i=0;i<8;i++){bool a[]={true,false,true,true,true,true,true,true};a[i]=!a[i];assert(!autoSafe(a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7],HealthState::RESTART_SAFE));}
 for(auto s:{HealthState::NONE,HealthState::OK,HealthState::BUSY})assert(!autoSafe(true,false,true,true,true,true,true,true,s));
 assert(bootResult(false,true,true,true,false)==BootResult::RELAY_FAIL);
 assert(bootResult(true,false,true,true,false)==BootResult::UNVERIFIED);
 assert(bootResult(true,true,false,true,false)==BootResult::PENDING);
 assert(bootResult(true,true,true,false,false)==BootResult::PENDING);
 assert(bootResult(true,true,true,true,false)==BootResult::VERIFIED);
 assert(bootResult(true,true,true,false,true)==BootResult::TIMEOUT);assert(bootResult(true,true,true,true,true)==BootResult::TIMEOUT);
 assert(expired(10,UINT32_MAX-9,20));assert(!expired(9,UINT32_MAX-9,20));
 std::cout<<"PASS recovery interlocks, strict fault allowlist, one-shot watchdog predicates, boot results, clock wrap\n";
}
