#include "../../apps/HMI1/HmiTelemetry.h"
#include "../../apps/HMI1/HmiUi.h"
#include "../../apps/HMI1/HmiStyle.h"
#include "../../apps/HMI1/HmiIcons.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace hmi;
int main(){Sample a,b;std::string sup="device=SUP1 version=0.5.0 build=50001 armed=0 remote=0 ready=0 blocked=disarmed token=TEST_SECRET ttl_s=120 mask=0 fault=0 lifetime_awg1=0 lifetime_awg2=10 uptime_s=100 last=BOOT: outputs inactive";
 assert(parse(0,sup.c_str(),sup.size(),100,a));assert(a.build==50001&&a.fault==0&&a.resets[1]==10&&!strcmp(a.state,"DISARMED"));assert(!parse(1,sup.c_str(),sup.size(),100,b));assert(!parse(0,sup.c_str(),0,100,b));
 Feed mqtt,lan;mqtt.ingest(a,false);assert(!mqtt.fresh(100));b=a;b.uptime++;b.received=15100;mqtt.ingest(b,false);assert(mqtt.fresh(15100));assert(!mqtt.fresh(60101));lan.ingest(a,true);assert(select(lan,mqtt,15100)==&lan.sample);assert(select(lan,mqtt,55000)==&mqtt.sample);mqtt.offline=true;assert(!select(lan,mqtt,55000));mqtt.clear();assert(!mqtt.fresh(15100));
 std::string awg="schema=1 device=AWG2 version=0.5.0 build=50005 uptime_s=40 state=PRODUCING temp_c10=-51 rh_pct10=699 water_ml_today=1820";assert(parse(2,awg.c_str(),awg.size(),200,a));assert(a.temp10==-51&&a.rh10==699&&a.waterMl==1820);assert(a.solarW==INT32_MIN);assert(!parse(3,awg.c_str(),awg.size(),200,b));awg+=" soc_pct10=9999";assert(parse(2,awg.c_str(),awg.size(),200,a)&&a.soc10==INT32_MIN);
 std::string invalid="schema=1 device=AWG2 version=0.5.0 build=4294967296 uptime_s=40 state=OK";assert(!parse(2,invalid.c_str(),invalid.size(),200,b));a.received=UINT32_MAX-100;lan.ingest(a,true);assert(lan.fresh(100));
 // Legacy AWG2 remains compatible; optional fields are individually validated.
 std::string legacy="schema=1 device=AWG2 version=0.6.2 build=60201 uptime_s=40 state=UNKNOWN temp_c10=44 rh_pct10=910";
 assert(parse(2,legacy.c_str(),legacy.size(),100,a));assert(a.temp10==44&&a.rh10==910&&a.waterMl==INT32_MIN&&a.hxGrams==INT32_MIN&&a.outletTemp10==INT32_MIN);
 std::string expanded=legacy+" outlet_c10=53 outlet_rh_pct10=800 dew_c10=31 evap_c10=-25 comp_c10=400 earth_c10=123 hx_g=0 rssi_dbm=-57";
 assert(parse(2,expanded.c_str(),expanded.size(),101,b));assert(b.outletTemp10==53&&b.outletRh10==800&&b.dew10==31&&b.evap10==-25&&b.comp10==400&&b.earth10==123&&b.hxGrams==0&&b.rssi==-57&&b.waterMl==INT32_MIN);
 expanded=legacy+" outlet_rh_pct10=1001 hx_g=-1000001 rssi_dbm=5";assert(parse(2,expanded.c_str(),expanded.size(),102,b));assert(b.outletRh10==INT32_MIN&&b.hxGrams==INT32_MIN&&b.rssi==INT32_MIN);
 assert(parse(0,sup.c_str(),sup.size(),100,a)&&a.resetValid[0]&&a.resetValid[1]);std::string noResets="device=SUP1 version=0.5.0 build=50001 uptime_s=100 armed=0 remote=0 mask=0 fault=0";assert(parse(0,noResets.c_str(),noResets.size(),100,a)&&!a.resetValid[0]&&!a.resetValid[1]);
 assert(linkState(false,true,false,false,false)==Link::UNCONFIGURED);assert(linkState(true,true,false,false,false)==Link::WAITING);assert(linkState(true,true,true,true,false)==Link::FRESH);assert(linkState(true,true,false,true,false)==Link::STALE);assert(linkState(true,false,false,true,false)==Link::OFFLINE);assert(linkState(true,true,false,true,true)==Link::OFFLINE);
 for(const char* state:{"STARTING","STOPPING","RUNNING"}){
  std::string m=std::string("schema=1 device=AWG2 version=0.8.13 build=81301 uptime_s=41 state=")+state;
  assert(parse(2,m.c_str(),m.size(),203,a)&&!strcmp(a.state,state));
 }
 assert(equipmentTone("STARTING")==Tone::WARN&&equipmentTone("STOPPING")==Tone::WARN);
 assert(equipmentTone("UNKNOWN")==Tone::WARN&&equipmentTone("BUSY")==Tone::WARN&&equipmentTone("FAULT")==Tone::BAD&&equipmentTone("STANDBY")==Tone::WARN&&equipmentTone("RUNNING")==Tone::GOOD&&equipmentTone("DEFROST")==Tone::CYCLE&&equipmentTone("OFF")==Tone::NEUTRAL);
 assert(touchPage(HOME,20,54)==AWG1_DETAIL&&touchPage(HOME,300,54)==AWG2_DETAIL&&touchPage(HOME,20,180)==POWER&&touchPage(HOME,300,180)==SUP_DETAIL);
 assert(touchPage(HOME,240,54)==HOME&&touchPage(HOME,300,150)==HOME&&touchPage(WATER,20,80)==WATER&&touchPage(WATER,20,180)==AWG1_DETAIL&&touchPage(WATER,20,182)==WATER&&touchPage(WATER,20,200)==AWG2_DETAIL&&touchPage(AWG2_DETAIL,10,280)==HOME&&touchPage(SYSTEM,25,190)==SUP_SYSTEM&&navPage(SUP_DETAIL)==HOME);
 assert(touchPage(HOME,8,54)==HOME&&touchPage(HOME,470,200)==HOME&&touchPage(HOME,300,250)==HOME);
 assert(touchPage(SYSTEM,15,55)==AWG1_SYSTEM&&touchPage(SYSTEM,300,55)==AWG2_SYSTEM);
 assert(touchPage(SYSTEM,15,170)==SUP_SYSTEM&&touchPage(SYSTEM,300,170)==HMI_SYSTEM);
 assert(touchPage(SYSTEM,20,222)==SYSTEM&&touchPage(SYSTEM,145,230)==SYSTEM&&touchPage(SYSTEM,258,230)==SYSTEM);
 assert(touchPage(SYSTEM,370,230)==OTA_MENU&&touchPage(SYSTEM,459,254)==OTA_MENU);
 assert(touchPage(SYSTEM,240,90)==SYSTEM&&touchPage(SYSTEM,240,175)==SYSTEM&&touchPage(SYSTEM,466,225)==SYSTEM);
 assert(touchPage(AWG1_SYSTEM,400,60)==SYSTEM&&touchPage(AWG2_SYSTEM,400,60)==SYSTEM);
 assert(touchPage(SUP_SYSTEM,400,60)==SYSTEM&&touchPage(HMI_SYSTEM,400,60)==SYSTEM);
 assert(systemDevice(AWG1_SYSTEM)==1&&systemDevice(AWG2_SYSTEM)==2&&systemDevice(SUP_SYSTEM)==0&&systemDevice(HMI_SYSTEM)==4);
 assert(navPage(AWG1_SYSTEM)==SYSTEM&&navPage(AWG2_SYSTEM)==SYSTEM&&navPage(SUP_SYSTEM)==SYSTEM&&navPage(HMI_SYSTEM)==SYSTEM);
 assert(touchPage(OTA_MENU,400,70)==SYSTEM&&touchPage(OTA_MENU,25,175)==OTA_MENU&&touchPage(OTA_MENU,25,230)==OTA_MENU);
 assert(touchPage(OTA_MENU,425,272)==SYSTEM&&navPage(OTA_MENU)==SYSTEM);
 for(int i=0;i<5;i++)assert(touchPage(AWG2_DETAIL,10+92*i,260)==i);
 assert(touchPage(AWG2_DETAIL,469,299)==SYSTEM&&touchPage(AWG2_DETAIL,470,299)==AWG2_DETAIL&&touchPage(AWG2_DETAIL,10,300)==AWG2_DETAIL);
 assert(icons::SIZE==28&&icons::COUNT==9);
 for(int i=0;i<icons::COUNT;i++){unsigned n=0;for(int y=0;y<icons::SIZE;y++)for(int x=0;x<icons::SIZE;x++)n+=icons::coverage(i,x,y);assert(n>100);}
 assert(icons::coverage(-1,0,0)==0&&icons::coverage(9,0,0)==0);
 assert(style::bars(false,-20)==0&&style::bars(true,-50)==4&&style::bars(true,-51)==3&&style::bars(true,-65)==3&&style::bars(true,-66)==2&&style::bars(true,-75)==2&&style::bars(true,-76)==1);
 assert(style::blend(0xffff,0,0)==0&&style::blend(0xffff,0,4)==0xffff&&style::blend(0xffff,0,2)!=0&&style::blend(0xffff,0,2)!=0xffff);
 const char* u="Español °C —";assert(style::next(u)=='E');while(*u&&*u!=' ')style::next(u);assert(style::next(u)==' '&&style::next(u)==0xb0&&style::next(u)=='C'&&style::next(u)==' '&&style::next(u)==0x2014&&!*u);
 assert(style::glyph(0xf1).base=='n'&&style::glyph(0xf1).accent=='~'&&style::glyph(0xe9).base=='e'&&style::glyph(0x2014).accent=='w');
 std::cout<<"PASS HMI telemetry parsing, target check, missing/range fields, retained baseline, stale timeout, offline, LAN preference, timer wrap, legacy/optional fields, reset validity, status colors, touch routing, RSSI boundaries, RGB565 blending, UTF-8\n";
}
