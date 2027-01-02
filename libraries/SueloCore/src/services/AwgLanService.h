#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "LanTelemetryProtocol.h"
namespace suelo {
// Optional low-priority AWG telemetry worker. No access to controller or actuator objects.
// Two independently keyed peers, each restricted to exact source IP and UDP port.
class AwgLanService {
 struct Peer {WiFiUDP udp;IPAddress ip;uint8_t key[32]={};bool configured=false,bound=false,tried=false;uint32_t lastBind=0,accepted=0,rejected=0;lanproto::CommandChallenge command;};
 struct Job {uint8_t peer,op;uint8_t bytes[36];};
 struct Info {bool configured=false,bound=false;uint8_t ip[4]={};uint32_t accepted=0,rejected=0;};
 struct QueuedRequest {lanproto::Request request;uint32_t at;};
 Peer peers[2];QueueHandle_t samples=nullptr,jobs=nullptr,infos=nullptr,requests=nullptr;TaskHandle_t task=nullptr;
 char id[8]={},version[40]={},ns[16]={},boot[33]={};uint32_t build=0;
 static const char* name(unsigned d){return d?"HMI":"SUP";}
 static const char* pref(unsigned d){return d?"hmi":"sup";}
 static void entry(void* p){static_cast<AwgLanService*>(p)->run();}
 void stop(Peer& p){if(p.bound)p.udp.stop();p.bound=false;p.tried=false;p.command.clear();}
 void load(){Preferences p;if(!p.begin(ns,true))return;for(unsigned d=0;d<2;d++){uint8_t b[36];if(p.getBytesLength(pref(d))==sizeof b&&p.getBytes(pref(d),b,sizeof b)==sizeof b&&b[0]&&b[0]<224){auto& q=peers[d];q.ip=IPAddress(b[0],b[1],b[2],b[3]);memcpy(q.key,b+4,32);q.configured=true;}}p.end();}
 void apply(const Job& j){auto& q=peers[j.peer];Preferences p;bool ok=false;if(p.begin(ns,false)){ok=j.op==1?p.putBytes(pref(j.peer),j.bytes,sizeof j.bytes)==sizeof j.bytes:!p.isKey(pref(j.peer))||p.remove(pref(j.peer));p.end();}
 if(ok){stop(q);q.configured=j.op==1;q.accepted=q.rejected=0;memset(q.key,0,sizeof q.key);if(q.configured){q.ip=IPAddress(j.bytes[0],j.bytes[1],j.bytes[2],j.bytes[3]);memcpy(q.key,j.bytes+4,32);}}
 Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN_CONFIG peer=%s result=%s\n",id,version,(unsigned long)build,name(j.peer),ok?"SAVED":"FAILED");}
 void service(unsigned d,const lanproto::Sample& s,uint32_t now){auto& q=peers[d];if((d==0&&!strcmp(id,"SUP1"))||!q.configured||WiFi.status()!=WL_CONNECTED){stop(q);return;}
 const uint16_t own=d?42200:42100, remote=d?42201:!strcmp(id,"PMON")?42102:42101;
 if(!q.bound){if(q.tried&&uint32_t(now-q.lastBind)<5000)return;q.tried=true;q.lastBind=now;q.bound=q.udp.begin(own)!=0;if(!q.bound)return;}
 int n=q.udp.parsePacket();if(n<=0)return;auto ip=q.udp.remoteIP();uint16_t port=q.udp.remotePort();char packet[200],nonce[33];int r=q.udp.read((uint8_t*)packet,sizeof packet);
 if(n!=r){q.rejected++;q.udp.stop();q.bound=false;q.lastBind=now;return;}
 if(r<=0||!(ip==q.ip)||port!=remote){q.rejected++;return;}
 if(!d&&r>8&&!memcmp(packet,"SUPH1 C ",8)){
  if(!strcmp(id,"PMON")){q.rejected++;return;}
  if(!lanproto::fresh(s,now)){q.rejected++;return;}
  auto request=q.command.consume(packet,size_t(r),id,boot,q.key,now);
  if(request==lanproto::Request::NONE||!requests){q.rejected++;return;}
  QueuedRequest job{request,now};if(xQueueSend(requests,&job,0)!=pdPASS)q.rejected++;return;
 }
 if(!lanproto::challenge(packet,size_t(r),(d||!strcmp(id,"PMON"))?"HMIT1":"SUPH1",id,nonce)){q.rejected++;return;}
 if(!lanproto::fresh(s,now))return; // Do not mask a stalled controller loop.
 char body[512],out[600];uint32_t up=uint32_t(esp_timer_get_time()/1000000);
 bool ok=(d||!strcmp(id,"PMON"))?lanproto::hmiBody(body,sizeof body,id,nonce,version,build,up,s,now):lanproto::healthBody(body,sizeof body,id,nonce,boot,up,s,now);
 if(!ok||!lanproto::sign(q.key,body,out,sizeof out)){q.rejected++;return;}
 size_t bytes=strlen(out);if(q.udp.beginPacket(ip,port)&&q.udp.write((const uint8_t*)out,bytes)==bytes&&q.udp.endPacket()){q.accepted++;if(!d&&strcmp(id,"PMON"))q.command.issue(nonce,now,up);}
 }
 void run(){load();lanproto::Sample s{};for(;;){Job j{};if(xQueueReceive(jobs,&j,0)==pdPASS){apply(j);memset(&j,0,sizeof j);}xQueuePeek(samples,&s,0);uint32_t now=millis();Info info[2]{};for(unsigned d=0;d<2;d++){service(d,s,now);auto& q=peers[d];info[d].configured=q.configured;info[d].bound=q.bound;for(int i=0;i<4;i++)info[d].ip[i]=q.ip[i];info[d].accepted=q.accepted;info[d].rejected=q.rejected;}xQueueOverwrite(infos,&info);vTaskDelay(pdMS_TO_TICKS(25));}}
public:
 bool begin(const char* device,const char* ver,uint32_t b){snprintf(id,sizeof id,"%s",device);snprintf(version,sizeof version,"%s",ver);snprintf(ns,sizeof ns,"awglan_%s",id);build=b;uint8_t rnd[16];esp_fill_random(rnd,sizeof rnd);lanproto::encode(rnd,sizeof rnd,boot);samples=xQueueCreate(1,sizeof(lanproto::Sample));jobs=xQueueCreate(1,sizeof(Job));infos=xQueueCreate(1,sizeof(Info)*2);if(strcmp(id,"SUP1")&&strcmp(id,"PMON"))requests=xQueueCreate(1,sizeof(QueuedRequest));if(samples&&jobs&&infos&&(!strcmp(id,"SUP1")||!strcmp(id,"PMON")||requests)&&xTaskCreatePinnedToCore(entry,"awg-lan",6144,this,tskIDLE_PRIORITY,&task,0)==pdPASS)return true;if(samples)vQueueDelete(samples);if(jobs)vQueueDelete(jobs);if(infos)vQueueDelete(infos);if(requests)vQueueDelete(requests);samples=jobs=infos=requests=nullptr;task=nullptr;return false;}
 lanproto::Request take(){QueuedRequest r{};if(!requests||xQueueReceive(requests,&r,0)!=pdPASS||uint32_t(millis()-r.at)>=2000)return lanproto::Request::NONE;return r.request;}
 void publish(const lanproto::Sample& s){if(samples)xQueueOverwrite(samples,&s);}
 bool configure(unsigned d,const char* ip,const char* key){if(!jobs||d>1||(d==0&&!strcmp(id,"SUP1")))return false;IPAddress a;Job j{};j.peer=d;j.op=1;if(!a.fromString(ip)||!a[0]||a[0]>=224||!lanproto::decodeKey(key,j.bytes+4))return false;for(int i=0;i<4;i++)j.bytes[i]=a[i];bool ok=xQueueSend(jobs,&j,0)==pdPASS;memset(&j,0,sizeof j);return ok;}
 bool clear(unsigned d){if(!jobs||d>1||(d==0&&!strcmp(id,"SUP1")))return false;Job j{};j.peer=d;j.op=2;return xQueueSend(jobs,&j,0)==pdPASS;}
 void status(Print& out=Serial){Info i[2]{};if(infos)xQueuePeek(infos,&i,0);for(unsigned d=0;d<2;d++)out.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN peer=%s configured=%d bound=%d ip=%u.%u.%u.%u accepted=%lu rejected=%lu boot=%s restart_request=DISABLED\n",id,version,(unsigned long)build,name(d),i[d].configured,i[d].bound,i[d].ip[0],i[d].ip[1],i[d].ip[2],i[d].ip[3],(unsigned long)i[d].accepted,(unsigned long)i[d].rejected,boot);}
};
}
