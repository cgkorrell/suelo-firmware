#include "../../apps/SUP1/SupSupervisionPolicy.h"
#include <cassert>
#include "../../apps/SUP1/SupCommandPolicy.h"
#include <iostream>
int main(){using namespace suphealth;
 using namespace supcmd;
 for(uint32_t mask=0;mask<4;++mask){
   assert(targetAllowed(mask,0)==bool(mask&1));assert(targetAllowed(mask,1)==bool(mask&2));
   assert(!targetAllowed(mask,-1)&&!targetAllowed(mask,2));
 }
 assert(!targetAllowed(4,0)&&!targetAllowed(UINT32_MAX,1));
 assert(policyMask("policy off")==0&&policyMask("policy awg1")==1&&policyMask("policy awg2")==2&&policyMask("policy both")==3);
 assert(policyMask("policy both extra")==-1&&policyMask("policy awg3")==-1);
 struct NormCase {const char* input;const char* expected;};
 for(const auto& c: {NormCase{"  ReSeT   AwG1  AbCd1234  ","reset awg1 AbCd1234"},
   NormCase{"RESET AWG2 abc","reset awg2 abc"},NormCase{"  POLICY BOTH  ","policy both"},
   NormCase{"DISARM  ","disarm"},NormCase{"  ",""},NormCase{"OTA AUTO ON  ","ota auto on"},
   NormCase{"HEALTH CLEAR AWG1","health clear awg1"},NormCase{"HEALTH AWG2 192.168.1.172 AbC","health awg2 192.168.1.172 AbC"},
   NormCase{"LAN PEER 192.168.1.219 AbC","lan peer 192.168.1.219 AbC"},
   NormCase{"WIFI SSID  My WiFi ","wifi ssid  My WiFi "},NormCase{"WIFI PASSWORD ","wifi password "},
   NormCase{"MQTT PASSWORD PaSS WoRd ","mqtt password PaSS WoRd "},
   NormCase{"REBOOT AbC ","reboot AbC"},NormCase{"FAULT CLEAR AbC ","fault clear AbC"},
   NormCase{"POLICY OFF AbC ","policy off AbC"},NormCase{"POLICY AWG2 AbC ","policy awg2 AbC"}}){
   char line[256];strcpy(line,c.input);normalize(line);assert(!strcmp(line,c.expected));
 }
 const char* token=nullptr;
 assert(resetTarget("reset awg1 AbC",token)==0&&!strcmp(token,"AbC"));
 assert(strcmp(token,"abc")); // case-sensitive token, unlike command words
 assert(resetTarget("reset awg2 abc",token)==1&&!strcmp(token,"abc"));
 for(auto s:{"reset awg1","reset awg10 abc","reset awg3 abc","resetboth abc","reset awg2x abc"})assert(resetTarget(s,token)==-1&&!token);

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
 std::cout<<"PASS target policy, command normalization, reset parsing, recovery interlocks, strict fault allowlist, one-shot watchdog predicates, boot results, clock wrap\n";
}
