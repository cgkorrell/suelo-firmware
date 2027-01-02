#pragma once
// Shared authenticated LAN telemetry and explicit SUP production requests.
#include <stdint.h>
#include <stddef.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <mbedtls/md.h>
namespace suelo { namespace lanproto {
inline bool hex(const char* s,size_t n){if(!s||strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
inline void encode(const uint8_t* b,size_t n,char* out){const char* h="0123456789abcdef";for(size_t i=0;i<n;i++){out[2*i]=h[b[i]>>4];out[2*i+1]=h[b[i]&15];}out[2*n]=0;}
inline bool decodeKey(const char* s,uint8_t* out){if(!hex(s,64))return false;for(size_t i=0;i<32;i++){auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};out[i]=uint8_t(digit(s[i*2])*16+digit(s[i*2+1]));}return true;}
inline bool challenge(const char* q,size_t n,const char* protocol,const char* device,char nonce[33]){
 char prefix[40];int k=snprintf(prefix,sizeof prefix,"%s Q %s ",protocol,device);
 if(!q||k<=0||size_t(k)>=sizeof prefix||n!=size_t(k)+32||memcmp(q,prefix,k))return false;
 memcpy(nonce,q+k,32);nonce[32]=0;return hex(nonce,32);
}
inline bool sign(const uint8_t* key,const char* body,char* out,size_t cap){
 uint8_t raw[32];char tag[65];auto md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
 if(!md||mbedtls_md_hmac(md,key,32,(const unsigned char*)body,strlen(body),raw))return false;
 encode(raw,32,tag);int n=snprintf(out,cap,"%s %s",body,tag);return n>0&&size_t(n)<cap;
}
// A command must match the last successfully answered challenge for this boot.
// Exact canonical packet + constant-time HMAC comparison; no parser ambiguity.
enum class Production : uint8_t { LEGACY, READY, STARTING, ON, STOPPING, STANDBY, OFF, UNAVAILABLE };
inline const char* productionName(Production p){switch(p){case Production::READY:return "READY";case Production::STARTING:return "STARTING";case Production::ON:return "ON";case Production::STOPPING:return "STOPPING";case Production::STANDBY:return "STANDBY";case Production::OFF:return "OFF";case Production::UNAVAILABLE:return "UNAVAILABLE";default:return "LEGACY";}}
enum class Request : uint8_t { NONE, START, STOP };
struct CommandChallenge {
 char nonce[33]{};uint32_t at=0,uptime=0;bool available=false,issued=false;
 void clear(){available=false;}
 // At most one command challenge per response uptime second; duplicate queries cannot rearm it.
 void issue(const char* n,uint32_t now,uint32_t up){if(issued&&up==uptime)return;clear();if(hex(n,32)){memcpy(nonce,n,33);at=now;uptime=up;available=issued=true;}}
 Request consume(const char* packet,size_t len,const char* id,const char* boot,const uint8_t* key,uint32_t now){
  if(!available||uint32_t(now-at)>=5000||!packet)return Request::NONE;
  for(auto r:{Request::START,Request::STOP}){
   char body[128],expected[200];int n=snprintf(body,sizeof body,"SUPH1 C %s %s %s %lu %s",id,nonce,boot,(unsigned long)uptime,r==Request::START?"start":"stop");
   if(n<=0||size_t(n)>=sizeof body||!sign(key,body,expected,sizeof expected)||len!=strlen(expected))continue;
   unsigned diff=0;for(size_t i=0;i<len;i++)diff|=unsigned(uint8_t(packet[i])^uint8_t(expected[i]));
   if(!diff){clear();return r;}
  }
  return Request::NONE;
 }
};
constexpr int32_t MISSING=INT32_MIN;
struct Sample {int32_t soc10=MISSING,solarW=MISSING,knownSolarW=MISSING,loadW=MISSING;bool solarComplete=false,loadProvisional=false;uint32_t at=0;bool valid=false,standby=false,fault=false,equipmentKnown=false;int32_t temp10=MISSING,rh10=MISSING,hxGrams=MISSING,outlet10=MISSING,outletRh10=MISSING,dew10=MISSING,evap10=MISSING,comp10=MISSING,earth10=MISSING,rssi=MISSING; bool supArmed=false,supRemote=false,supWatchdog=false,supCountsValid=false; uint8_t supMask=0; uint32_t supResets[2]={},supAge[2]={UINT32_MAX,UINT32_MAX}; uint8_t supHealth[2]={0,0};Production production=Production::LEGACY;uint32_t operatingSeconds=0; const char* displayState=nullptr; int32_t earthIn10=MISSING,earth60_10=MISSING,earth120_10=MISSING,fanDuty=MISSING,scheduleMode=MISSING,desiredAwgs=MISSING,runningAwgs=MISSING;int32_t fanSpeed=MISSING,reservoirMl=MISSING,waterTotalMl=MISSING,water24hMl=MISSING,waterTransferredMl=MISSING,rate5mMlh=MISSING,rate1hMlh=MISSING,rate24hMlh=MISSING,sessionSeconds=MISSING,lifetimeCompSeconds=MISSING;};
inline bool fresh(const Sample& s,uint32_t now){return s.valid&&uint32_t(now-s.at)<=3000;}
inline const char* healthState(const Sample& s,uint32_t now){return fresh(s,now)&&s.equipmentKnown&&s.standby&&!s.fault?"OK":"BUSY";}
inline bool healthBody(char* out,size_t cap,const char* id,const char* nonce,const char* boot,uint32_t up,const Sample& s,uint32_t now){
 int n=snprintf(out,cap,"SUPH1 R %s %s %s %lu %s",id,nonce,boot,(unsigned long)up,healthState(s,now));
 if(n<=0||size_t(n)>=cap)return false;
 if(s.production!=Production::LEGACY){int x=snprintf(out+n,cap-size_t(n)," %s %lu",productionName(fresh(s,now)?s.production:Production::UNAVAILABLE),(unsigned long)s.operatingSeconds);return x>0&&size_t(x)<cap-size_t(n);}
 return true;
}
inline bool hmiBody(char* out,size_t cap,const char* id,const char* nonce,const char* version,uint32_t build,uint32_t up,const Sample& s,uint32_t now){
 if(!strcmp(id,"SUP1")){
  if(!fresh(s,now))return false;
  int n=snprintf(out,cap,"HMIT1 R SUP1 %s device=SUP1 version=%s build=%lu uptime_s=%lu armed=%d remote=%d mask=%u fault=%d hb1=%u hb2=%u hb_age1_ms=%lu hb_age2_ms=%lu watchdog=%d",nonce,version,(unsigned long)build,(unsigned long)up,s.supArmed,s.supRemote,unsigned(s.supMask),s.fault,unsigned(s.supHealth[0]),unsigned(s.supHealth[1]),(unsigned long)s.supAge[0],(unsigned long)s.supAge[1],s.supWatchdog);
  if(n<=0||size_t(n)>=cap)return false;
  if(s.supCountsValid){int x=snprintf(out+n,cap-n," lifetime_awg1=%lu lifetime_awg2=%lu",(unsigned long)s.supResets[0],(unsigned long)s.supResets[1]);if(x<0||size_t(x)>=cap-size_t(n))return false;n+=x;}
  struct Metric {const char* key;int32_t value;};
  const Metric fields[]={{"plenum_c10",s.temp10},{"plenum_rh10",s.rh10},{"earth_in_c10",s.earthIn10},{"earth60_c10",s.earth60_10},{"earth120_c10",s.earth120_10},{"fan_duty",s.fanDuty},{"schedule",s.scheduleMode},{"desired",s.desiredAwgs},{"running_count",s.runningAwgs}};
  for(const auto& m:fields){if(m.value==MISSING)continue;int x=snprintf(out+n,cap-n," %s=%ld",m.key,(long)m.value);if(x<0||size_t(x)>=cap-size_t(n))return false;n+=x;}
  return true;
 }
 bool f=fresh(s,now);const char* state=!f?"UNKNOWN":s.fault?"FAULT":!s.equipmentKnown?"UNKNOWN":s.displayState?s.displayState:s.standby?"STANDBY":"BUSY";
 int n=snprintf(out,cap,"HMIT1 R %s %s device=%s version=%s build=%lu uptime_s=%lu schema=1 state=%s",id,nonce,id,version,(unsigned long)build,(unsigned long)up,state);
 if(n<0||size_t(n)>=cap)return false;
 if(f&&s.temp10>=-600&&s.temp10<=1000){int x=snprintf(out+n,cap-n," temp_c10=%ld",(long)s.temp10);if(x<0||size_t(x)>=cap-size_t(n))return false;n+=x;}
 if(f&&s.rh10>=0&&s.rh10<=1000){int x=snprintf(out+n,cap-n," rh_pct10=%ld",(long)s.rh10);if(x<0||size_t(x)>=cap-size_t(n))return false;n+=x;}
 if(f){
  struct Metric {const char* key;int32_t value,lo,hi;};
  const Metric fields[]={{"soc_pct10",s.soc10,0,1000},{"solar_w",s.solarW,0,1000000},{"known_solar_w",s.knownSolarW,0,1000000},{"load_w",s.loadW,0,1000000},{"hx_g",s.hxGrams,-1000000,1000000},{"outlet_c10",s.outlet10,-600,1000},{"outlet_rh_pct10",s.outletRh10,0,1000},{"dew_c10",s.dew10,-1000,1000},{"evap_c10",s.evap10,-1000,1500},{"comp_c10",s.comp10,-1000,1500},{"earth_c10",s.earth10,-1000,1500},{"rssi_dbm",s.rssi,-127,0},{"fan_speed",s.fanSpeed,0,2},{"reservoir_ml",s.reservoirMl,0,2147483647},{"water_ml_total",s.waterTotalMl,0,2147483647},{"water_ml_24h",s.water24hMl,0,2147483647},{"water_transferred_ml",s.waterTransferredMl,0,2147483647},{"rate_5m_mlh",s.rate5mMlh,0,2147483647},{"rate_1h_mlh",s.rate1hMlh,0,2147483647},{"rate_24h_mlh",s.rate24hMlh,0,2147483647},{"session_s",s.sessionSeconds,0,2147483647},{"lifetime_comp_s",s.lifetimeCompSeconds,0,2147483647}};
  for(const auto& m:fields){if(m.value<m.lo||m.value>m.hi)continue;int x=snprintf(out+n,cap-n," %s=%ld",m.key,(long)m.value);if(x<0||size_t(x)>=cap-size_t(n))return false;n+=x;}
 }
 if(f&&!strcmp(id,"PMON")){int x=snprintf(out+n,cap-n," solar_complete=%d load_provisional=%d",s.solarComplete,s.loadProvisional);if(x<0||size_t(x)>=cap-size_t(n))return false;}
 // Daily production is not measured by this source. Never send invented water_ml_today.
 return true;
}
}}
