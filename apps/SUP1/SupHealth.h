#pragma once
#include <Arduino.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <esp_random.h>
#include <mbedtls/md.h>
#include "SupSupervisionPolicy.h"
namespace suphealth {
// Wire protocol: SUPH1 Q AWG2 <32 lowercase hex challenge>
// Response: SUPH1 R AWG2 <challenge> <32 hex boot id> <uptime seconds> <OK|BUSY|RESTART_SAFE> <64 hex HMAC-SHA256>
// HMAC covers the exact ASCII response prefix (before the last space).
inline bool hexOK(const char* s,size_t n){if(strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
inline void hexEncode(const uint8_t* b,size_t n,char* out){const char* h="0123456789abcdef";for(size_t i=0;i<n;i++){out[2*i]=h[b[i]>>4];out[2*i+1]=h[b[i]&15];}out[2*n]=0;}
inline bool hexKey(const char* s,uint8_t* out){if(!hexOK(s,64))return false;for(int i=0;i<32;i++){char p[3]={s[2*i],s[2*i+1],0};out[i]=uint8_t(strtoul(p,nullptr,16));}return true;}
inline void randomHex(char* out){uint8_t b[16];esp_fill_random(b,sizeof b);hexEncode(b,sizeof b,out);}
inline bool mac(const uint8_t* key,const char* text,char* out){uint8_t b[32];auto* md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);if(!md||mbedtls_md_hmac(md,key,32,(const unsigned char*)text,strlen(text),b)!=0)return false;hexEncode(b,32,out);return true;}
inline bool equalMac(const char* a,const char* b){unsigned diff=0;for(int i=0;i<64;i++)diff|=unsigned(a[i]^b[i]);return diff==0;}
inline const char* name(int ch){return ch==0?"AWG1":"AWG2";}
inline const char* stateName(HealthState s){switch(s){case HealthState::OK:return "OK";case HealthState::BUSY:return "BUSY";case HealthState::RESTART_SAFE:return "RESTART_SAFE";default:return "NONE";}}
inline const char* resultName(BootResult r){switch(r){case BootResult::PENDING:return "PENDING";case BootResult::VERIFIED:return "VERIFIED";case BootResult::TIMEOUT:return "TIMEOUT_UNVERIFIED";case BootResult::RELAY_FAIL:return "RELAY_FAIL";default:return "UNVERIFIED";}}
// Production state is independent of the existing reset-health state.
enum class Production { LEGACY, READY, STARTING, ON, STOPPING, STANDBY, OFF, UNAVAILABLE };
inline const char* productionName(Production p){switch(p){case Production::READY:return "READY";case Production::STARTING:return "STARTING";case Production::ON:return "ON";case Production::STOPPING:return "STOPPING";case Production::STANDBY:return "STANDBY";case Production::OFF:return "OFF";case Production::UNAVAILABLE:return "UNAVAILABLE";default:return "LEGACY";}}
inline Production productionState(const char* p){if(!strcmp(p,"READY"))return Production::READY;if(!strcmp(p,"STARTING"))return Production::STARTING;if(!strcmp(p,"ON"))return Production::ON;if(!strcmp(p,"STOPPING"))return Production::STOPPING;if(!strcmp(p,"STANDBY"))return Production::STANDBY;if(!strcmp(p,"OFF"))return Production::OFF;if(!strcmp(p,"UNAVAILABLE"))return Production::UNAVAILABLE;return Production::LEGACY;}
struct Target {
 IPAddress ip;uint8_t key[32]={};bool configured=false,seen=false,waiting=false;
 char challenge[33]={},boot[33]={},before[33]={};
 uint32_t sent=0,received=0,uptime=0,verifyAt=0,verifyAccepted=0,accepted=0,rejected=0;
 Production production=Production::LEGACY;uint32_t operatingSeconds=0,commandAccepted=0;
 uint8_t requests=0;HealthState state=HealthState::NONE;BootResult result=BootResult::UNVERIFIED;
};
class Monitor {
 WiFiUDP udp;bool bound=false;uint32_t bindAt=0;bool tried=false;unsigned next=0;uint32_t tick=0;bool started=false;
public:
 Target t[2];
 bool load(){Preferences p;if(!p.begin("sup1health",false))return false;for(int i=0;i<2;i++){char k[8];snprintf(k,sizeof k,"target%d",i);uint8_t b[36];if(p.getBytesLength(k)==sizeof b&&p.getBytes(k,b,sizeof b)==sizeof b){t[i].ip=IPAddress(b[0],b[1],b[2],b[3]);memcpy(t[i].key,b+4,32);t[i].configured=true;}}p.end();return true;}
 bool configure(int ch,const char* ip,const char* key){IPAddress a;uint8_t b[36];if(!a.fromString(ip)||a[0]==0||a[0]>=224||!hexKey(key,b+4))return false;for(int i=0;i<4;i++)b[i]=a[i];Preferences p;if(!p.begin("sup1health",false))return false;char k[8];snprintf(k,sizeof k,"target%d",ch);bool ok=p.putBytes(k,b,sizeof b)==sizeof b;p.end();if(ok){t[ch]=Target{};t[ch].ip=a;memcpy(t[ch].key,b+4,32);t[ch].configured=true;}return ok;}
 bool clear(int ch){Preferences p;if(!p.begin("sup1health",false))return false;char k[8];snprintf(k,sizeof k,"target%d",ch);bool ok=!p.isKey(k)||p.remove(k);p.end();if(ok)t[ch]=Target{};return ok;}
 bool fresh(int ch,uint32_t now)const{return t[ch].configured&&t[ch].seen&&!expired(now,t[ch].received,FRESH_MS)&&WiFi.status()==WL_CONNECTED;}
 void beforePulse(int ch,uint32_t now){auto& a=t[ch];a.before[0]=0;if(fresh(ch,now))memcpy(a.before,a.boot,sizeof a.before);a.result=BootResult::UNVERIFIED;a.requests=0;a.waiting=false;}
 void afterPulse(int ch,bool ok,uint32_t now){auto& a=t[ch];a.result=bootResult(ok,a.before[0]!=0,false,false,false);a.verifyAt=now;a.verifyAccepted=a.accepted;a.waiting=false;}
 void disconnect(){if(bound)udp.stop();bound=false;tried=false;for(auto& a:t){a.seen=false;a.waiting=false;a.requests=0;}}
 void service(uint32_t now){
  if(WiFi.status()!=WL_CONNECTED){disconnect();return;}
  if(!t[0].configured&&!t[1].configured)return;
  if(!bound){if(tried&&!expired(now,bindAt,5000))return;tried=true;bindAt=now;bound=udp.begin(42101)!=0;if(!bound)return;}
  for(int budget=0;budget<2;budget++){int n=udp.parsePacket();if(n<=0)break;char buf[256];IPAddress peer=udp.remoteIP();uint16_t port=udp.remotePort();int r=udp.read((uint8_t*)buf,sizeof(buf)-1);if(n!=r||r<=0||memchr(buf,0,r)||port!=42100)continue;buf[r]=0;accept(buf,peer,now);}
  for(auto& a:t){if(a.waiting&&expired(now,a.sent,5000)){a.waiting=false;a.requests=0;}}
  if(!started||expired(now,tick,5000)){started=true;tick=now;int ch=next++%2;auto& a=t[ch];if(a.configured){randomHex(a.challenge);char q[80];snprintf(q,sizeof q,"SUPH1 Q %s %s",name(ch),a.challenge);a.sent=now;a.waiting=udp.beginPacket(a.ip,42100)&&udp.write((const uint8_t*)q,strlen(q))==strlen(q)&&udp.endPacket();}}
 }
 // Use the existing authenticated heartbeat challenge once, not a new session or lease.
 bool request(int ch,bool start,uint32_t now){
  auto& a=t[ch];if(!bound||!fresh(ch,now)||a.waiting||a.production==Production::LEGACY||a.commandAccepted==a.accepted||expired(now,a.received,5000))return false;
  char body[128],tag[65],out[200];snprintf(body,sizeof body,"SUPH1 C %s %s %s %lu %s",name(ch),a.challenge,a.boot,(unsigned long)a.uptime,start?"start":"stop");
  if(!mac(a.key,body,tag))return false;
  int n=snprintf(out,sizeof out,"%s %s",body,tag);
  if(n<=0||size_t(n)>=sizeof out||!udp.beginPacket(a.ip,42100)||udp.write((const uint8_t*)out,size_t(n))!=size_t(n)||!udp.endPacket())return false;
  a.commandAccepted=a.accepted;return true;
 }
 void accept(char* buf,const IPAddress& peer,uint32_t now){
  char id[8],challenge[33],boot[33],uptimeText[12],state[16],tag[65],extra,prod[16],seconds[12];
  Production production=Production::LEGACY;uint32_t operatingSeconds=0;
  if(sscanf(buf,"SUPH1 R %7s %32s %32s %11s %15s %64s %c",id,challenge,boot,uptimeText,state,tag,&extra)!=6){
    if(sscanf(buf,"SUPH1 R %7s %32s %32s %11s %15s %15s %11s %64s %c",id,challenge,boot,uptimeText,state,prod,seconds,tag,&extra)!=8)return;
    production=productionState(prod);if(production==Production::LEGACY)return;
    uint64_t n=0;for(const char* p=seconds;*p;p++){if(*p<'0'||*p>'9')return;n=n*10+unsigned(*p-'0');}if(n>UINT32_MAX)return;operatingSeconds=uint32_t(n);
  }
  int ch=!strcmp(id,"AWG1")?0:!strcmp(id,"AWG2")?1:-1;if(ch<0)return;auto& a=t[ch];
  if(!a.configured||!(peer==a.ip)||!a.waiting||expired(now,a.sent,5000)||strcmp(challenge,a.challenge)||!hexOK(boot,32)||!hexOK(tag,64)){a.rejected++;return;}
  size_t un=strlen(uptimeText);if(!un||un>10){a.rejected++;return;}uint64_t u=0;for(size_t i=0;i<un;i++){if(uptimeText[i]<'0'||uptimeText[i]>'9'){a.rejected++;return;}u=u*10+(uptimeText[i]-'0');}if(u>UINT32_MAX){a.rejected++;return;}
  HealthState st=!strcmp(state,"OK")?HealthState::OK:!strcmp(state,"BUSY")?HealthState::BUSY:!strcmp(state,"RESTART_SAFE")?HealthState::RESTART_SAFE:HealthState::NONE;
  char* sep=strrchr(buf,' ');if(!sep||st==HealthState::NONE){a.rejected++;return;}*sep=0;char expected[65];if(!mac(a.key,buf,expected)||!equalMac(tag,expected)){a.rejected++;return;}
  bool same=fresh(ch,now)&&!strcmp(a.boot,boot);if(same&&u<a.uptime){a.rejected++;return;}
  a.requests=st==HealthState::RESTART_SAFE?(same&&a.state==st?uint8_t(a.requests<2?a.requests+1:2):1):0;
  a.waiting=false;a.seen=true;a.received=now;a.uptime=uint32_t(u);a.state=st;a.production=production;a.operatingSeconds=operatingSeconds;memcpy(a.boot,boot,33);a.accepted++;
 }
};
}
