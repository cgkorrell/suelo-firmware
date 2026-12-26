#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <esp_random.h>
#include <mbedtls/md.h>
#include "HmiTelemetry.h"
namespace hmi {
inline bool hex(const char* s,size_t n){if(strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
inline void encode(const uint8_t* b,size_t n,char* out){const char* h="0123456789abcdef";for(size_t i=0;i<n;i++){out[i*2]=h[b[i]>>4];out[i*2+1]=h[b[i]&15];}out[n*2]=0;}
inline bool hmac(const uint8_t* key,const char* s,char* tag){uint8_t b[32];auto md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);if(!md||mbedtls_md_hmac(md,key,32,(const unsigned char*)s,strlen(s),b))return false;encode(b,32,tag);return true;}
class Local {
  struct Peer {bool configured=false,waiting=false;IPAddress ip;uint8_t key[32]={};char nonce[33]={};uint32_t sent=0,accepted=0,rejected=0;};
  Peer peers[DEVICES];WiFiUDP udp;bool bound=false;uint32_t lastBind=0,last=0;unsigned next=0;
  bool persist(int d,const uint8_t* b){Preferences p;if(!p.begin("hmi1lan",false))return false;char k[8];snprintf(k,sizeof k,"peer%d",d);bool ok=b?p.putBytes(k,b,36)==36:(!p.isKey(k)||p.remove(k));p.end();return ok;}
public:
  Feed feed[DEVICES];
  void load(){Preferences p;if(!p.begin("hmi1lan",true))return;for(int d=0;d<DEVICES;d++){char k[8];snprintf(k,sizeof k,"peer%d",d);uint8_t b[36];if(p.getBytesLength(k)==36&&p.getBytes(k,b,36)==36){auto& q=peers[d];q.ip=IPAddress(b[0],b[1],b[2],b[3]);memcpy(q.key,b+4,32);q.configured=true;}}p.end();}
  bool configure(int d,const char* ip,const char* key){IPAddress addr;uint8_t b[36];if(d<0||d>=DEVICES||!addr.fromString(ip)||!addr[0]||addr[0]>=224||!hex(key,64))return false;for(int i=0;i<4;i++)b[i]=addr[i];for(int i=0;i<32;i++){char c[3]={key[2*i],key[2*i+1],0};b[4+i]=uint8_t(strtoul(c,nullptr,16));}if(!persist(d,b))return false;peers[d]=Peer{};peers[d].configured=true;peers[d].ip=addr;memcpy(peers[d].key,b+4,32);feed[d].clear();return true;}
  bool clear(int d){if(d<0||d>=DEVICES||!persist(d,nullptr))return false;peers[d]=Peer{};feed[d].clear();return true;}
  bool configured(int d)const{return d>=0&&d<DEVICES&&peers[d].configured;}IPAddress peerAddress(int d)const{return configured(d)?peers[d].ip:IPAddress();}uint32_t accepted(int d)const{return peers[d].accepted;}uint32_t rejected(int d)const{return peers[d].rejected;}
  void service(uint32_t now){if(WiFi.status()!=WL_CONNECTED){if(bound)udp.stop();bound=false;for(int i=0;i<DEVICES;i++){peers[i].waiting=false;feed[i].clear();}return;}bool any=false;for(auto& p:peers)any|=p.configured;if(!any)return;if(!bound){if(now-lastBind<5000)return;lastBind=now;bound=udp.begin(42201)!=0;if(!bound)return;}
    for(int i=0;i<3;i++){int n=udp.parsePacket();if(n<=0)break;IPAddress ip=udp.remoteIP();uint16_t port=udp.remotePort();char b[1024];int r=udp.read((uint8_t*)b,sizeof b-1);if(r!=n||r<=0||memchr(b,0,r)||port!=42200)continue;b[r]=0;char id[12],nonce[33];int offset=0;if(sscanf(b,"HMIT1 R %11s %32s %n",id,nonce,&offset)!=2||offset<=0)continue;int d=-1;for(int j=0;j<DEVICES;j++)if(!strcmp(id,names[j]))d=j;if(d<0)continue;auto& q=peers[d];char* sep=strrchr(b,' ');if(!q.configured||!(ip==q.ip)||!q.waiting||now-q.sent>=5000||strcmp(q.nonce,nonce)||!sep||sep<=b+offset||!hex(sep+1,64)){q.rejected++;continue;}char tag[65];memcpy(tag,sep+1,65);*sep=0;char expected[65];unsigned diff=0;if(!hmac(q.key,b,expected)){q.rejected++;continue;}for(int k=0;k<64;k++)diff|=unsigned(tag[k]^expected[k]);Sample s;if(diff||!parse(d,b+offset,strlen(b+offset),now,s)){q.rejected++;continue;}q.waiting=false;q.accepted++;feed[d].ingest(s,true);}
    if(now-last>=2500){last=now;int d=-1;for(int i=0;i<DEVICES;i++){int j=next++%DEVICES;if(peers[j].configured){d=j;break;}}if(d<0)return;auto& q=peers[d];uint8_t raw[16];esp_fill_random(raw,sizeof raw);encode(raw,16,q.nonce);char msg[80];snprintf(msg,sizeof msg,"HMIT1 Q %s %s",names[d],q.nonce);q.sent=now;q.waiting=udp.beginPacket(q.ip,42200)&&udp.write((const uint8_t*)msg,strlen(msg))==strlen(msg)&&udp.endPacket();}
  }
};
}
