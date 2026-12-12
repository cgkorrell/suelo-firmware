#include "../../apps/HMI1/HmiTelemetry.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace hmi;
int main(){Sample a,b;std::string sup="device=SUP1 version=0.5.0 build=50001 armed=0 remote=0 ready=0 blocked=disarmed token=TEST_SECRET ttl_s=120 mask=0 fault=0 lifetime_awg1=0 lifetime_awg2=10 uptime_s=100 last=BOOT: outputs inactive";
 assert(parse(0,sup.c_str(),sup.size(),100,a));assert(a.build==50001&&a.fault==0&&a.resets[1]==10&&!strcmp(a.state,"DISARMED"));assert(!parse(1,sup.c_str(),sup.size(),100,b));assert(!parse(0,sup.c_str(),0,100,b));
 Feed mqtt,lan;mqtt.ingest(a,false);assert(!mqtt.fresh(100));b=a;b.uptime++;b.received=15100;mqtt.ingest(b,false);assert(mqtt.fresh(15100));assert(!mqtt.fresh(60101));lan.ingest(a,true);assert(select(lan,mqtt,15100)==&lan.sample);assert(select(lan,mqtt,55000)==&mqtt.sample);mqtt.offline=true;assert(!select(lan,mqtt,55000));mqtt.clear();assert(!mqtt.fresh(15100));
 std::string awg="schema=1 device=AWG2 version=0.5.0 build=50005 uptime_s=40 state=PRODUCING temp_c10=-51 rh_pct10=699 water_ml_today=1820";assert(parse(2,awg.c_str(),awg.size(),200,a));assert(a.temp10==-51&&a.rh10==699&&a.waterMl==1820);assert(a.solarW==INT32_MIN);assert(!parse(3,awg.c_str(),awg.size(),200,b));awg+=" soc_pct10=9999";assert(parse(2,awg.c_str(),awg.size(),200,a)&&a.soc10==INT32_MIN);
 std::string invalid="schema=1 device=AWG2 version=0.5.0 build=4294967296 uptime_s=40 state=OK";assert(!parse(2,invalid.c_str(),invalid.size(),200,b));a.received=UINT32_MAX-100;lan.ingest(a,true);assert(lan.fresh(100));
 std::cout<<"PASS HMI telemetry parsing, target check, missing/range fields, retained baseline, stale timeout, offline, LAN preference, timer wrap\n";
}
