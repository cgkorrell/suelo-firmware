#pragma once
// Local Tuya 3.3, adapted from the Marin rig's AES/CRC/readback code.
// TCP is kept off the native ZAF heartbeat loop by one small request worker.
#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <mbedtls/aes.h>
#include <vector>
#include <algorithm>
#include <ctype.h>
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "../controllers/PumpPolicy.h"
namespace suelo {
class AwgPump {
  using Bytes=std::vector<uint8_t>;
  struct Config {
    uint32_t magic=0x50554d31;
    char ip[16]{},id[64]{},key[17]{};
    uint8_t timerDp=0,enabled=0,tested=0;
    PumpLimits limits{};
    bool valid()const{
      IPAddress addr;
      return magic==0x50554d31&&memchr(ip,0,sizeof ip)&&memchr(id,0,sizeof id)&&memchr(key,0,sizeof key)&&
        addr.fromString(ip)&&strlen(id)>=16&&strlen(key)==16&&timerDp>=2&&enabled<=1&&tested<=1&&(!enabled||tested)&&limits.valid();
    }
  };
  struct Reply {bool ok=false,on=false;int timer=-1;};
  struct Request {PumpPolicy::Action action;uint32_t seconds;Config cfg;};
  struct Result {PumpPolicy::Action action;Reply reply;};
  Config cfg{};
  PumpPolicy p;
  char ns[16]{},defaultIp[16]{};
  QueueHandle_t jobs=nullptr,done=nullptr;
  TaskHandle_t task=nullptr;
  uint32_t seq=1;
  static uint32_t be(const uint8_t* b){return uint32_t(b[0])<<24|uint32_t(b[1])<<16|uint32_t(b[2])<<8|b[3];}
  static void append(Bytes& v,uint32_t n){for(int s=24;s>=0;s-=8)v.push_back(uint8_t(n>>s));}
  static uint32_t crc(const uint8_t* data,size_t n){
    uint32_t c=0xffffffffUL;
    for(size_t i=0;i<n;++i){c^=data[i];for(int j=0;j<8;++j)c=(c>>1)^((c&1)?0xedb88320UL:0UL);}
    return c^0xffffffffUL;
  }
  static bool aes(const Config& c,const Bytes& in,bool enc,Bytes& out){
    Bytes data=in;
    if(enc){uint8_t n=16-data.size()%16;data.insert(data.end(),n,n);}
    else if(data.empty()||data.size()%16)return false;
    out.resize(data.size());
    mbedtls_aes_context ctx;mbedtls_aes_init(&ctx);
    auto key=reinterpret_cast<const unsigned char*>(c.key);
    int err=enc?mbedtls_aes_setkey_enc(&ctx,key,128):mbedtls_aes_setkey_dec(&ctx,key,128);
    for(size_t i=0;!err&&i<data.size();i+=16)err=mbedtls_aes_crypt_ecb(&ctx,enc?MBEDTLS_AES_ENCRYPT:MBEDTLS_AES_DECRYPT,data.data()+i,out.data()+i);
    mbedtls_aes_free(&ctx);
    if(err)return false;
    if(!enc){
      uint8_t pad=out.back();if(!pad||pad>16||pad>out.size())return false;
      for(size_t i=out.size()-pad;i<out.size();++i)if(out[i]!=pad)return false;
      out.resize(out.size()-pad);
    }
    return true;
  }
  Bytes packet(const Config& c,uint32_t cmd,const String& json){
    Bytes plain(json.c_str(),json.c_str()+json.length()),cipher,payload;
    if(!aes(c,plain,true,cipher))return {};
    if(cmd!=0x0a){const uint8_t ver[15]={'3','.','3'};payload.insert(payload.end(),ver,ver+15);}
    payload.insert(payload.end(),cipher.begin(),cipher.end());
    Bytes b;append(b,0x55aa);append(b,seq++);append(b,cmd);append(b,payload.size()+8);
    b.insert(b.end(),payload.begin(),payload.end());append(b,crc(b.data(),b.size()));append(b,0xaa55);return b;
  }
  static bool exact(WiFiClient& c,uint8_t* buf,size_t n,uint32_t start){
    size_t got=0;
    while(got<n&&uint32_t(millis()-start)<1800){
      int avail=c.available();
      if(avail>0){int k=c.read(buf+got,std::min(size_t(avail),n-got));if(k>0)got+=size_t(k);}
      else if(!c.connected())break;
      else delay(5);
    }
    return got==n;
  }
  static bool frame(WiFiClient& client,Bytes& payload,uint32_t at){
    uint8_t h[16];if(!exact(client,h,sizeof h,at)||be(h)!=0x55aa)return false;
    uint32_t len=be(h+12);if(len<8||len>2048)return false;
    Bytes rest(len);if(!exact(client,rest.data(),len,at)||be(rest.data()+len-4)!=0xaa55)return false;
    Bytes check(h,h+16);check.insert(check.end(),rest.begin(),rest.end()-8);
    if(crc(check.data(),check.size())!=be(rest.data()+len-8))return false;
    if(len>=12&&be(rest.data())==0)payload.assign(rest.begin()+4,rest.end()-8);
    else payload.clear();
    return true;
  }
  static Reply decode(const Config& c,Bytes payload){
    if(payload.size()>=15&&payload[0]=='3'&&payload[1]=='.'&&payload[2]=='3')payload.erase(payload.begin(),payload.begin()+15);
    Bytes clear;if(!aes(c,payload,false,clear))return {};
    auto first=std::find(clear.begin(),clear.end(),uint8_t('{'));if(first==clear.end())return {};
    String body;for(auto i=first;i!=clear.end();++i)body+=char(*i);
    JsonDocument doc;if(deserializeJson(doc,body)||!doc["dps"]["1"].is<bool>())return {};
    char dp[4];snprintf(dp,sizeof dp,"%u",unsigned(c.timerDp));
    auto v=doc["dps"][dp];
    return {true,doc["dps"]["1"].as<bool>(),v.is<int>()?v.as<int>():-1};
  }
  Reply transact(const Config& c,uint32_t cmd,const String& json){
    if(WiFi.status()!=WL_CONNECTED)return {};
    WiFiClient client;if(!client.connect(c.ip,6668,1000))return {};
    Bytes pkt=packet(c,cmd,json);
    if(pkt.empty()||client.write(pkt.data(),pkt.size())!=pkt.size()){client.stop();return {};}
    Reply r;uint32_t at=millis();
    for(int i=0;i<3;++i){Bytes b;if(!frame(client,b,at))break;r=decode(c,b);if(r.ok)break;}
    client.stop();return r;
  }
  static String prefix(const Config& c,bool query){
    String id(c.id),s="{";
    if(query)s+="\"gwId\":\""+id+"\",";
    s+="\"devId\":\""+id+"\",\"uid\":\""+id+"\",\"t\":\""+String((unsigned long)time(nullptr))+"\"";return s;
  }
  Reply query(const Config& c){
    Reply r=transact(c,0x0a,prefix(c,true)+"}");
    if(r.ok&&r.timer>=0)return r;
    Reply alt=transact(c,0x0d,prefix(c,false)+",\"dps\":{\"1\":null,\""+String(c.timerDp)+"\":null}}");
    return alt.ok?alt:r;
  }
  Reply execute(const Request& r){
    const Config& c=r.cfg;
    if(r.action==PumpPolicy::QUERY)return query(c);
    bool on=r.action==PumpPolicy::ON;
    String json=prefix(c,false)+",\"dps\":{\"1\":"+String(on?"true":"false")+
      ",\""+String(c.timerDp)+"\":"+String(on?r.seconds:0)+"}}";
    transact(c,0x07,json);delay(150);
    // A command ACK is advisory. An independent encrypted status confirms state.
    return query(c);
  }
  static void entry(void* arg){static_cast<AwgPump*>(arg)->run();}
  void run(){
    for(;;){Request r{};if(xQueueReceive(jobs,&r,portMAX_DELAY)!=pdPASS)continue;
      Result result{r.action,execute(r)};memset(r.cfg.key,0,sizeof r.cfg.key);
      xQueueSend(done,&result,portMAX_DELAY);}
  }
  bool worker(){
    if(task)return true;
    jobs=xQueueCreate(1,sizeof(Request));done=xQueueCreate(1,sizeof(Result));
    if(jobs&&done&&xTaskCreate(entry,"awg_pump",6144,this,1,&task)==pdPASS)return true;
    if(jobs)vQueueDelete(jobs);if(done)vQueueDelete(done);jobs=done=nullptr;return false;
  }
  bool save(const Config& c){
    Preferences pref;if(!pref.begin(ns,false))return false;
    bool ok=pref.putBytes("cfg",&c,sizeof c)==sizeof c;pref.end();return ok;
  }
  bool apply(const Config& c){if(!save(c))return false;cfg=c;p.limits=c.limits;p.enabled=c.enabled;return true;}
  bool submit(PumpPolicy::Action a,uint32_t now){
    if(!worker())return false;
    Request r{a,p.testing?10:p.limits.maxS,cfg};
    if(xQueueSend(jobs,&r,0)!=pdPASS)return false;
    p.sent(now);return true;
  }
public:
  void begin(const char* device){
    snprintf(ns,sizeof ns,"pump_%s",device);
    snprintf(defaultIp,sizeof defaultIp,"192.168.0.%s",!strcmp(device,"AWG1")?"44":"45");
    Preferences pref;Config stored{};
    if(pref.begin(ns,true)){if(pref.getBytesLength("cfg")==sizeof stored)pref.getBytes("cfg",&stored,sizeof stored);pref.end();}
    if(stored.valid()){cfg=stored;p.limits=cfg.limits;p.enabled=cfg.enabled;p.tested=cfg.tested;}
  }
  bool configured()const{return cfg.valid();}
  bool holdAccounting()const{return configured()&&p.hold;}
  bool safeForTare()const{return !configured()||p.idleOff();}
  template<class SaveBaseline> void service(bool valid,float ml,bool baseline,bool pause,SaveBaseline persist){
    if(!configured())return;
    uint32_t now=millis();Result r{};
    if(done&&xQueueReceive(done,&r,0)==pdPASS){
      auto before=p.state;p.complete(r.action,now,r.reply.ok,r.reply.on,r.reply.timer);
      if(r.action!=PumpPolicy::QUERY||before!=p.state)
        Serial.printf("PUMP action=%u ok=%d relay=%d timer=%d state=%s reason=%s\n",unsigned(r.action),r.reply.ok,r.reply.on,r.reply.timer,PumpPolicy::name(p.state),p.reason);
    }
    auto a=p.step(now,valid,ml,baseline,pause);
    if(a==PumpPolicy::NONE)return;
    if(a==PumpPolicy::ON&&!p.testing&&!persist()){
      p.hold=false;p.stop("BASELINE_SAVE_FAILED",true);return;
    }
    if(!submit(a,now)&&a==PumpPolicy::ON){p.hold=false;p.stop("WORKER_UNAVAILABLE",true);}
  }
  void status(Print& out)const{
    out.printf("PUMP configured=%d ip=%s protocol=3.3 auto=%d state=%s relay_known=%d relay_on=%d timer_dp=%u timer_known=%d tested=%d reason=%s\n",configured(),configured()?cfg.ip:defaultIp,p.enabled,PumpPolicy::name(p.state),p.known,p.relay,unsigned(cfg.timerDp),p.timerKnown,p.tested,p.reason);
    out.printf("PUMP_LIMITS start_ml=%lu stop_ml=%lu max_s=%lu accounting_hold=%d\n",(unsigned long)p.limits.startMl,(unsigned long)p.limits.stopMl,(unsigned long)p.limits.maxS,p.hold);
  }
  void command(const char* c,Print& out,bool pause){
    if(!strcmp(c,"status")){status(out);return;}
    if(!strcmp(c,"off")){
      if(!configured()){out.println("PUMP not configured");return;}
      Config next=cfg;next.enabled=0;bool ok=apply(next);p.enabled=false;p.stop("OPERATOR_OFF");
      out.println(ok?"PUMP disabled; OFF requested":"PUMP disabled in RAM; save failed; OFF requested");return;
    }
    if(pause){out.println("PUMP unavailable during OTA");return;}
    if(!strncmp(c,"configure ",10)){
      // Explicit provisioning through existing USB or authenticated MQTT command path; never echo credentials.
      if(configured()&&(p.enabled||!p.idleOff())){out.println("PUMP configure: disable and verify OFF first");return;}
      Config next{};unsigned dp=0;char extra;
      if(sscanf(c+10,"%15s %63s %16s %u %c",next.ip,next.id,next.key,&dp,&extra)!=4||dp<2||dp>255){out.println("PUMP configure rejected");return;}
      next.timerDp=uint8_t(dp);
      for(const char* q=next.id;*q;++q)if(!isalnum(static_cast<unsigned char>(*q))&&*q!='-'&&*q!='_'){out.println("PUMP configure rejected");return;}
      if(!next.valid()||!apply(next)){out.println("PUMP configure rejected");return;}
      p=PumpPolicy{};p.limits=next.limits;out.println("PUMP configured; auto disabled; verifying OFF");return;
    }
    if(!configured()){out.println("PUMP not configured; provision via USB or private MQTT");return;}
    if(!strcmp(c,"test")){
      out.println(p.test(millis())?"PUMP 10-second local timer test requested; motor must be disconnected":"PUMP test rejected; need disabled, confirmed OFF and timer DP");return;
    }
    if(!strcmp(c,"auto")){
      if(!p.idleOff()||!p.tested||!p.timerKnown){out.println("PUMP auto rejected: confirm OFF and pass disconnected-load timer test");return;}
      Config next=cfg;next.enabled=1;next.tested=1;
      if(apply(next)){p.fault=false;p.state=PumpPolicy::CHECK_OFF;p.reason="AUTO";out.println("PUMP auto enabled (persistent)");}
      else out.println("PUMP save failed");return;
    }
    if(!strncmp(c,"limits ",7)){
      Config next=cfg;unsigned long start,stop,seconds;char extra;
      if(p.enabled||!p.idleOff()||sscanf(c+7,"%lu %lu %lu %c",&start,&stop,&seconds,&extra)!=3||start>25000||stop>24000||seconds>120){out.println("PUMP limits rejected; disable first");return;}
      next.limits={uint32_t(start),uint32_t(stop),uint32_t(seconds)};
      out.println(next.limits.valid()&&apply(next)?"PUMP limits saved":"PUMP limits rejected");return;
    }
    out.println("pump status | off | test | auto | limits START_ML STOP_ML MAX_S | configure IP ID KEY TIMER_DP (private MQTT or USB; never retain)");
  }
};
}
