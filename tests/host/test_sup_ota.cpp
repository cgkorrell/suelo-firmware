#include "../../apps/SUP1/SupOtaPolicy.h"
#include "services/OtaManifest.h"
#include <cassert>
#include <string>
#include <iostream>
int main(){
 using namespace supota;
 SafetyInputs good{true,true,true,false,false,false,true,true,false,false,true};
 assert(safe(good));
 bool SafetyInputs::*fields[]={&SafetyInputs::hardwareOK,&SafetyInputs::storageOK,&SafetyInputs::otaStorageOK,&SafetyInputs::feedbackFault,&SafetyInputs::pulseActive,&SafetyInputs::inFlight,&SafetyInputs::contactsResting,&SafetyInputs::configClean,&SafetyInputs::maintenance,&SafetyInputs::rebootPending,&SafetyInputs::startupReady};
 for(auto f:fields){auto bad=good;bad.*f=!(bad.*f);assert(!safe(bad));}
 assert(!resetBlocked(false,false,false,true));
 assert(resetBlocked(true,false,false,true));assert(resetBlocked(false,true,false,true));assert(resetBlocked(false,false,true,true));assert(resetBlocked(false,false,false,false));
 std::string manifest="schema=1\ntarget=SUP1\nversion=0.4.4\nbuild=40401\nfile=SUP1_0.4.4.bin\nsize=1200000\nsha256="+std::string(64,'a')+"\n";
 suelo::OtaManifest m;
 assert(suelo::parseOtaManifest(manifest.data(),manifest.size(),"SUP1",1966080,m));assert(m.build==40401&&m.build>40301&&m.build<50005);
 assert(!suelo::parseOtaManifest(manifest.data(),manifest.size(),"AWG1",1966080,m));
 assert(!suelo::parseOtaManifest(manifest.data(),manifest.size(),"SUP1",1000000,m));
 std::cout<<"PASS SUP1: safety predicates, reset lockouts, separate build range, target and slot validation\n";
}
