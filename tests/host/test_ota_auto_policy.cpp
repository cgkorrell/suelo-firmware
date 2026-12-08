#include "services/OtaAutoPolicy.h"
#include <cassert>
#include <cstdio>
using suelo::OtaAutoInputs;using suelo::canAutoInstall;
int main(){
 const OtaAutoInputs standby{true,true,true,true,true,false,false,false,false,false,true,true,true,false,false,false,false,false};
 assert(canAutoInstall(standby));
 // Every prerequisite and every blocking flag must independently prevent automatic entry.
 bool OtaAutoInputs::*required[]={&OtaAutoInputs::optedIn,&OtaAutoInputs::polling,&OtaAutoInputs::installerIdle,&OtaAutoInputs::online,&OtaAutoInputs::clockSynced,&OtaAutoInputs::newer,&OtaAutoInputs::statusValid,&OtaAutoInputs::powerKnown};
 for(auto field:required){auto s=standby;s.*field=false;assert(!canAutoInstall(s));}
 bool OtaAutoInputs::*blocked[]={&OtaAutoInputs::maintenance,&OtaAutoInputs::bootPending,&OtaAutoInputs::faultLatched,&OtaAutoInputs::storageFault,&OtaAutoInputs::eventPending,&OtaAutoInputs::zafBusy,&OtaAutoInputs::hxBusy};
 for(auto field:blocked){auto s=standby;s.*field=true;assert(!canAutoInstall(s));}
 auto active=standby;active.powerOn=true;assert(!canAutoInstall(active));active.armed=true;assert(canAutoInstall(active));active.armed=false;active.inhibited=true;assert(canAutoInstall(active));
 puts("PASS automatic OTA policy: 19 cases, including opt-in, stale/no newer manifest, pending journal, failure latch and active ZAF readiness");
}
