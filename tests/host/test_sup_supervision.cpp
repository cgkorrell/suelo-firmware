#include "../../apps/SUP1/SupSupervisionPolicy.h"
#include <cassert>
#include "../../apps/SUP1/SupCommandPolicy.h"
#include <iostream>
#include <string>
int main(){using namespace suphealth;
 using namespace supcmd;
 struct NormCase {const char* input;const char* expected;};
 for(const auto& c: {NormCase{"  ReSeT   AwG1  AbCd1234  ","reset awg1 AbCd1234"},
   NormCase{"RESET AWG2 abc","reset awg2 abc"},NormCase{"  POLICY BOTH  ","policy both"},
   NormCase{"DISARM  ","disarm"},NormCase{"  ",""},NormCase{"OTA AUTO ON  ","ota auto on"},
   NormCase{"HEALTH CLEAR AWG1","health clear awg1"},NormCase{"HEALTH AWG2 192.168.1.172 AbC","health awg2 192.168.1.172 AbC"},
   NormCase{"LAN PEER 192.168.1.219 AbC","lan peer 192.168.1.219 AbC"},
   NormCase{"WIFI SSID  My WiFi ","wifi ssid  My WiFi "},NormCase{"WIFI PASSWORD ","wifi password "},
   NormCase{"MQTT PASSWORD PaSS WoRd ","mqtt password PaSS WoRd "},
   NormCase{"REBOOT ","reboot"},NormCase{"RESET AWG1 ","reset awg1"},
   NormCase{"FAULT CLEAR ","fault clear"},NormCase{"POLICY OFF ","policy off"}}){
   char line[256];strcpy(line,c.input);normalize(line);assert(!strcmp(line,c.expected));
 }
 char mqttText[256]{};
 for(const char* cmd:{"status","diag","help","reset awg1","reset awg2",
       "ota update","ota acknowledge","fan duty 50",
       "health clear awg1","schedule sim 50 300 100","wifi password Secret Value"}) {
   auto n=strlen(cmd);
   assert(copyMqtt((const uint8_t*)cmd,n,mqttText,sizeof mqttText));
   char usbText[256]{};strcpy(usbText,cmd);normalize(usbText);
   assert(!strcmp(mqttText,usbText));
 }
 const char* malformed="reset awg1\n";
 assert(!copyMqtt((const uint8_t*)malformed,strlen(malformed),mqttText,sizeof mqttText));
 assert(!copyMqtt((const uint8_t*)"",0,mqttText,sizeof mqttText));
 assert(!copyMqtt((const uint8_t*)"  ",2,mqttText,sizeof mqttText));
 assert(!copyMqtt((const uint8_t*)"stop\0reset",10,mqttText,sizeof mqttText));
 std::string oversized(256,'A');
 assert(!copyMqtt((const uint8_t*)oversized.data(),oversized.size(),mqttText,sizeof mqttText));

 assert(!resetBlocker(true,false,false,false,true,false));
 assert(!strcmp(resetBlocker(false,false,false,false,true,false),"hardware_init_failed"));
 assert(!strcmp(resetBlocker(true,true,false,false,true,false),"ota_interlock"));
 assert(!strcmp(resetBlocker(true,false,true,false,true,false),"reboot_pending"));
 assert(!strcmp(resetBlocker(true,false,false,true,true,false),"busy"));
 assert(!strcmp(resetBlocker(true,false,false,false,false,false),"contacts_not_resting"));
 assert(!strcmp(resetBlocker(true,false,false,false,true,true),"cooldown"));
 // Restoring contacts immediately restores readiness (no historical fault input).
 assert(!resetBlocker(true,false,false,false,true,false));
 assert(bootResult(false,true,true,true,false)==BootResult::RELAY_FAIL);
 assert(bootResult(true,false,true,true,false)==BootResult::UNVERIFIED);
 assert(bootResult(true,true,false,true,false)==BootResult::PENDING);
 assert(bootResult(true,true,true,false,false)==BootResult::PENDING);
 assert(bootResult(true,true,true,true,false)==BootResult::VERIFIED);
 assert(bootResult(true,true,true,false,true)==BootResult::TIMEOUT);assert(bootResult(true,true,true,true,true)==BootResult::TIMEOUT);
 assert(expired(10,UINT32_MAX-9,20));assert(!expired(9,UINT32_MAX-9,20));
 std::cout<<"PASS physical reset readiness, command normalization, MQTT/USB command parity, boot results, clock wrap\n";
}
