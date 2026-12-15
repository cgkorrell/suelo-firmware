#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace suelo { namespace awgmqtt {
enum Command : uint8_t { INVALID, STATUS, DIAG, VERSION, MEMORY, ZAF_STATUS, AUTO_STATUS, OTA_STATUS,
                         ARM, POWER_ON, POWER_OFF, AUTO_ON, AUTO_OFF, STOP, OTA_CHECK, OTA_UPDATE, START, REBOOT, RESET };
inline const char* name(Command c) {
  static const char* const names[]={"invalid","status","diag","version","memory","zaf status","auto status","ota status",
                                    "zaf arm","zaf power on","zaf power off","auto on","auto off","stop","ota check","ota update","start","reboot","reset"};
  return unsigned(c)<=RESET?names[c]:names[0];
}
inline bool changes(Command c){return c>=ARM&&c<=RESET;}
struct Parsed {Command cmd=INVALID;char token[33]{};};
inline bool hexToken(const char* s,size_t n){
  if(n!=32)return false;
  for(size_t i=0;i<n;++i)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;
  return true;
}
inline Parsed parse(const char* p,size_t n){
  Parsed out{};
  if(!p||!n||n>64)return out;
  for(unsigned i=STATUS;i<=RESET;++i){
    auto c=Command(i);const char* s=name(c);size_t k=strlen(s);
    if(!changes(c)&&n==k&&!memcmp(p,s,k)){out.cmd=c;return out;}
    if(changes(c)&&n==k+33&&!memcmp(p,s,k)&&p[k]==' '&&hexToken(p+k+1,32)){
      out.cmd=c;memcpy(out.token,p+k+1,32);return out;
    }
  }
  return out;
}
struct Gate {
  static constexpr uint32_t TTL=120000;
  char token[33]{};uint32_t issued=0;
  void clear(){memset(token,0,sizeof token);}
  bool fresh(uint32_t now)const{return token[0]&&uint32_t(now-issued)<TTL;}
  void issue(const char* value,uint32_t now){clear();if(value&&strlen(value)==32&&hexToken(value,32)){memcpy(token,value,32);issued=now;}}
  bool consume(const Parsed& p,uint32_t now){
    if(!changes(p.cmd)||!fresh(now)||memcmp(p.token,token,32))return false;
    clear();return true;
  }
};
inline bool dispatchable(uint32_t now,uint32_t received,uint32_t session,uint32_t current,bool online,bool blocked){
  return online&&!blocked&&session==current&&uint32_t(now-received)<2000;
}
}}
