#pragma once
#include <Arduino.h>
#include <WiFiUdp.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_random.h>
#include <services/LanTelemetryProtocol.h>
namespace supsite {
class PmonFeed {
  WiFiUDP udp;IPAddress ip;uint8_t key[32]{};bool configured=false,bound=false,waiting=false,seen=false;
  char nonce[33]{};uint32_t sent=0,received=0,last=0,bindAt=0,accepted=0,rejected=0;
  static float field(const char* p,const char* name,int lo,int hi,float divisor=1){
    char needle[40];snprintf(needle,sizeof needle," %s=",name);const char* a=strstr(p,needle);if(!a)return NAN;a+=strlen(needle);char* end=nullptr;long v=strtol(a,&end,10);if(end==a||(*end&&*end!=' ')||v<lo||v>hi)return NAN;return float(v)/divisor;
  }
  void clearSample(){seen=false;soc=solar=load=known=NAN;complete=false;provisional=false;}
public:
  float soc=NAN,solar=NAN,load=NAN,known=NAN;bool complete=false,provisional=false;
  bool fresh(uint32_t now)const{return seen&&uint32_t(now-received)<15000;}
  void begin(){Preferences p;uint8_t b[36];if(p.begin("suppmon",true)){if(p.getBytesLength("peer")==sizeof b&&p.getBytes("peer",b,sizeof b)==sizeof b&&b[0]&&b[0]<224){ip=IPAddress(b[0],b[1],b[2],b[3]);memcpy(key,b+4,32);configured=true;}p.end();}}
  bool configure(const char* addr,const char* secret){IPAddress a;uint8_t b[36];if(!a.fromString(addr)||!a[0]||a[0]>=224||!suelo::lanproto::decodeKey(secret,b+4))return false;for(int i=0;i<4;i++)b[i]=a[i];Preferences p;bool ok=p.begin("suppmon",false);if(ok){ok=p.putBytes("peer",b,sizeof b)==sizeof b;p.end();}if(ok){ip=a;memcpy(key,b+4,32);configured=true;waiting=false;clearSample();}memset(b,0,sizeof b);return ok;}
  void status(Print& out){uint32_t now=millis();out.printf("PMON configured=%d ip=%s fresh=%d accepted=%lu rejected=%lu age_ms=%lu soc=%.1f solar_w=%.1f known_solar_w=%.1f complete=%d load_w=%.1f provisional=%d\n",configured,ip.toString().c_str(),fresh(now),(unsigned long)accepted,(unsigned long)rejected,(unsigned long)(seen?now-received:UINT32_MAX),soc,solar,known,complete,load,provisional);}
  void service(uint32_t now){
    if(!configured||WiFi.status()!=WL_CONNECTED){if(bound)udp.stop();bound=waiting=false;clearSample();return;}
    if(seen&&!fresh(now))clearSample();
    // Distinct client port; existing SUP health monitor owns 42101.
    if(!bound){if(uint32_t(now-bindAt)<5000)return;bindAt=now;bound=udp.begin(42102)!=0;if(!bound)return;}
    int n=udp.parsePacket();
    if(n>0){char msg[600]{};auto source=udp.remoteIP();auto port=udp.remotePort();int r=udp.read((uint8_t*)msg,sizeof msg-1);
      bool ok=r==n&&r>0&&source==ip&&port==42100&&waiting&&uint32_t(now-sent)<5000&&!memchr(msg,0,r);
      char prefix[64];snprintf(prefix,sizeof prefix,"HMIT1 R PMON %s device=PMON ",nonce);
      char* sep=ok?strrchr(msg,' '):nullptr;char signedMsg[600],tag[65];
      if(!sep||strncmp(msg,prefix,strlen(prefix))||!suelo::lanproto::hex(sep+1,64))ok=false;
      if(ok){memcpy(tag,sep+1,65);*sep=0;ok=suelo::lanproto::sign(key,msg,signedMsg,sizeof signedMsg);if(ok){const char* expected=strrchr(signedMsg,' ');unsigned diff=0;for(unsigned i=0;i<64;i++)diff|=unsigned(tag[i]^expected[1+i]);ok=!diff;}}
      if(ok&&field(msg,"schema",1,1)==1){soc=field(msg,"soc_pct10",0,1000,10);complete=field(msg,"solar_complete",0,1)==1;solar=complete?field(msg,"solar_w",0,1000000):NAN;known=field(msg,"known_solar_w",0,1000000);load=field(msg,"load_w",0,1000000);provisional=field(msg,"load_provisional",0,1)==1;received=now;seen=true;waiting=false;++accepted;}else ++rejected;
    }
    if(uint32_t(now-last)>=3000){last=now;uint8_t raw[16];esp_fill_random(raw,sizeof raw);suelo::lanproto::encode(raw,sizeof raw,nonce);char msg[80];snprintf(msg,sizeof msg,"HMIT1 Q PMON %s",nonce);sent=now;waiting=udp.beginPacket(ip,42100)&&udp.write((const uint8_t*)msg,strlen(msg))==strlen(msg)&&udp.endPacket();}
  }
};
}
