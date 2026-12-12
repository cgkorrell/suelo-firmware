#pragma once
// Optional AWG-side companion. Not instantiated by existing AWG builds.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <mbedtls/md.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace suelo {
class SupHealthResponder {
  WiFiUDP udp; IPAddress sup; uint8_t key[32]={}; char device[8]={},ns[16]={},boot[33]={};
  bool configured=false,bound=false,tried=false,request=false;uint32_t bindAt=0,requestAt=0;
  static bool hexOK(const char* s,size_t n){if(strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
  static void encode(const uint8_t* b,size_t n,char* out){const char* h="0123456789abcdef";for(size_t i=0;i<n;i++){out[2*i]=h[b[i]>>4];out[2*i+1]=h[b[i]&15];}out[2*n]=0;}
  void stop(){if(bound)udp.stop();bound=false;tried=false;request=false;}
public:
  void begin(const char* id){snprintf(device,sizeof device,"%s",id);snprintf(ns,sizeof ns,"suphealth_%s",id);uint8_t b[16];esp_fill_random(b,sizeof b);encode(b,sizeof b,boot);Preferences p;if(p.begin(ns,false)){uint8_t stored[36];if(p.getBytesLength("peer")==sizeof stored&&p.getBytes("peer",stored,sizeof stored)==sizeof stored){sup=IPAddress(stored[0],stored[1],stored[2],stored[3]);memcpy(key,stored+4,32);configured=true;}p.end();}}
  bool configure(const char* ip,const char* hex){IPAddress addr;uint8_t b[36];if(!addr.fromString(ip)||addr[0]==0||addr[0]>=224||!hexOK(hex,64))return false;for(int i=0;i<4;i++)b[i]=addr[i];for(int i=0;i<32;i++){char h[3]={hex[2*i],hex[2*i+1],0};b[i+4]=uint8_t(strtoul(h,nullptr,16));}Preferences p;if(!p.begin(ns,false))return false;bool ok=p.putBytes("peer",b,sizeof b)==sizeof b;p.end();if(ok){stop();sup=addr;memcpy(key,b+4,32);configured=true;}return ok;}
  bool clear(){Preferences p;if(!p.begin(ns,false))return false;bool ok=!p.isKey("peer")||p.remove("peer");p.end();if(ok){stop();configured=false;memset(key,0,sizeof key);}return ok;}
  bool requestRestart(bool safe){if(!configured||!safe)return false;request=true;requestAt=millis();return true;}
  void cancel(){request=false;}
  void status(){Serial.printf("SUP_HEALTH device=%s configured=%d bound=%d peer=%s boot=%s request=%d\n",device,configured,bound,configured?sup.toString().c_str():"NONE",boot,request);}
  // Caller must derive safe from confirmed standby (not stale), no control ownership or maintenance.
  void service(bool busy,bool safe){
    uint32_t now=millis();if(!safe||busy||uint32_t(now-requestAt)>=60000)request=false;
    if(!configured||WiFi.status()!=WL_CONNECTED){stop();return;}
    if(!bound){if(tried&&uint32_t(now-bindAt)<5000)return;tried=true;bindAt=now;bound=udp.begin(42100)!=0;if(!bound)return;}
    int n=udp.parsePacket();if(n<=0)return;IPAddress peer=udp.remoteIP();uint16_t port=udp.remotePort();char q[96];int r=udp.read((uint8_t*)q,sizeof q-1);if(n!=r||r<=0||memchr(q,0,r)||!(peer==sup)||port!=42101)return;q[r]=0;
    char id[8],nonce[33],extra;if(sscanf(q,"SUPH1 Q %7s %32s %c",id,nonce,&extra)!=2||strcmp(id,device)||!hexOK(nonce,32))return;
    char body[160],tag[65],out[230];snprintf(body,sizeof body,"SUPH1 R %s %s %s %lu %s",device,nonce,boot,(unsigned long)(esp_timer_get_time()/1000000),busy?"BUSY":request&&safe?"RESTART_SAFE":"OK");
    uint8_t raw[32];auto* md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);if(!md||mbedtls_md_hmac(md,key,32,(const unsigned char*)body,strlen(body),raw)!=0)return;encode(raw,sizeof raw,tag);snprintf(out,sizeof out,"%s %s",body,tag);
    if(udp.beginPacket(peer,port)){udp.write((const uint8_t*)out,strlen(out));udp.endPacket();}
  }
};
}
