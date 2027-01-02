#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "AwgMqttPolicy.h"
#include "ConnectivityService.h"
#include "HttpsTransport.h"

namespace suelo {
// MQTT/TLS is owned by a separate worker on the Arduino loop core. Only the AWG loop
// can dispatch an actuator command; no controller pointers cross this boundary.
class AwgMqttService {
public:
  struct Snapshot {uint32_t at=0;bool valid=false,blocked=false;char text[900]{};};
  struct Request {char command[awgmqtt::COMMAND_CAPACITY]{};uint32_t at=0,session=0;};
private:
  struct Credentials {char user[96]{},pass[128]{};};
  struct Result {bool dispatched;uint32_t session;};
  struct Output {char text[384]{};bool diagnostic=false;};
  Credentials cfg{};
  char id[8]{},version[32]{},ns[16]{},clientId[24]{};
  char cmdTopic[64]{},statusTopic[64]{},eventTopic[64]{},diagTopic[64]{},responseTopic[64]{},availTopic[64]{};
  uint32_t build=0;
  ConnectivityService* net=nullptr;
  const char* brokerCa=nullptr;
  QueueHandle_t snapshots=nullptr,requests=nullptr,results=nullptr,outputs=nullptr;
  TaskHandle_t task=nullptr;
  std::atomic<bool> online{false},disabled{false},suspended{false};
  std::atomic<uint32_t> session{0},attempts{0},outputDropped{0};
  enum Phase : uint8_t { PH_IDLE, PH_WAIT_SNAPSHOT, PH_WAIT_MAINTENANCE, PH_WAIT_WIFI, PH_WAIT_LEASE, PH_CONNECTING, PH_CONNECT_FAILED, PH_SUBSCRIBE_FAILED, PH_AVAIL_FAILED, PH_ONLINE, PH_LINK_LOST, PH_STATUS_FAILED, PH_DISABLED };
  std::atomic<Phase> phase{PH_IDLE};
  std::atomic<int> lastMqttState{0},lastTlsError{0};
  static const char* phaseName(Phase p){
    static const char* const names[]={"IDLE","WAIT_SNAPSHOT","WAIT_MAINTENANCE","WAIT_WIFI","WAIT_LEASE","CONNECTING","CONNECT_FAILED","SUBSCRIBE_FAILED","AVAIL_FAILED","ONLINE","LINK_LOST","STATUS_FAILED","DISABLED"};
    return unsigned(p)<=PH_DISABLED?names[p]:"UNKNOWN";
  }
  void connectionFailure(Phase p){
    char detail[128]{};int code=tls.lastError(detail,sizeof detail);detail[sizeof detail-1]=0;
    lastMqttState.store(mqtt.state());lastTlsError.store(code);phase.store(p);
    Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu MQTT_FAIL phase=%s attempt=%lu mqtt_state=%d tls=%d detail=%s heap=%lu\n",id,version,(unsigned long)build,phaseName(p),(unsigned long)attempts.load(),lastMqttState.load(),code,detail,(unsigned long)ESP.getFreeHeap());
  }
  // PubSubClient 2.8 busy-polls available() during CONNECT. On the
  // network worker this can starve the idle task and trip the watchdog.
  class MqttTlsClient : public WiFiClientSecure {
  public:
    int available() override {
      const int n=WiFiClientSecure::available();
      if(n<=0)vTaskDelay(1);
      return n;
    }
  };
  MqttTlsClient tls;
  PubSubClient mqtt{tls};
  Snapshot latest{};
  uint32_t lastTry=0,lastStatus=0;
  bool tried=false,dirty=true;
  static constexpr const char* HOST="a6961f6a.aka.us-east-1.emqxsl.com";
  static void entry(void* arg){static_cast<AwgMqttService*>(arg)->run();}
  static bool validField(const char* s,size_t cap){
    size_t n=strnlen(s,cap);if(!n||n==cap)return false;
    for(size_t i=0;i<n;++i)if((unsigned char)s[i]<=32||(unsigned char)s[i]>126)return false;
    return true;
  }
  static void namespaceFor(char* out,size_t n,const char* device){snprintf(out,n,"awgmqtt_%s",device);}
  bool load(){
    Preferences p;if(!p.begin(ns,true))return false;
    bool ok=p.getBytesLength("credentials")==sizeof cfg&&p.getBytes("credentials",&cfg,sizeof cfg)==sizeof cfg;
    p.end();return ok&&validField(cfg.user,sizeof cfg.user)&&validField(cfg.pass,sizeof cfg.pass);
  }
  bool fresh(uint32_t now)const{return latest.valid&&uint32_t(now-latest.at)<2500;}
  bool ready(uint32_t now)const{return online.load()&&!disabled.load()&&!suspended.load()&&fresh(now)&&!latest.blocked;}
  void identity(char* out,size_t n,const char* suffix){
    snprintf(out,n,"DEVICE=%s VERSION=%s BUILD=%lu %s",id,version,(unsigned long)build,suffix);
  }
  void event(const char* result){
    char out[160],detail[96];snprintf(detail,sizeof detail,"MQTT_COMMAND result=%s",result);
    identity(out,sizeof out,detail);mqtt.publish(eventTopic,out,false);
  }
  void lose(bool graceful){
    online.store(false);session.fetch_add(1);
    if(graceful&&mqtt.connected()&&mqtt.publish(availTopic,"offline",true))mqtt.disconnect();
    tls.stop();HttpsTransport::mqttReleased();dirty=true;
  }
  void onMessage(char* topic,uint8_t* bytes,unsigned n){
    if(strcmp(topic,cmdTopic))return;
    Request r{};uint32_t now=millis();
    if(!awgmqtt::parse(reinterpret_cast<const char*>(bytes),n,r.command,sizeof r.command)){
      event("REJECTED_SYNTAX");return;
    }
    if(!ready(now)){event("REJECTED_NOT_READY");return;}
    r.at=now;r.session=session.load();
    if(xQueueSend(requests,&r,0)!=pdPASS)event("REJECTED_QUEUE_BUSY");
    else{dirty=true;event("QUEUED");}
  }
  bool sendStatus(uint32_t now){
    char out[1000];
    if(fresh(now))snprintf(out,sizeof out,"%s",latest.text);
    else identity(out,sizeof out,"\nStatus: N/A (waiting for fresh measurements)");
    lastStatus=now;dirty=false;
    return mqtt.publish(statusTopic,out,true);
  }
  void run(){
    if(brokerCa)tls.setCACert(brokerCa);else tls.setInsecure();tls.setHandshakeTimeout(8);
    mqtt.setServer(HOST,8883);mqtt.setKeepAlive(30);mqtt.setSocketTimeout(5);
    mqtt.setCallback([this](char* topic,uint8_t* bytes,unsigned n){onMessage(topic,bytes,n);});
    if(!mqtt.setBufferSize(1024)){disabled.store(true);Serial.println("AWG MQTT buffer unavailable; control unaffected");}
    for(;;){
      xQueuePeek(snapshots,&latest,0);
      uint32_t now=millis();
      bool pause=HttpsTransport::mqttPauseRequested();
      bool allowed=!pause&&!disabled.load()&&!suspended.load()&&fresh(now)&&!latest.blocked&&net->connected()&&(!brokerCa||net->clockSynced());
      if(!allowed){
        if(disabled.load())phase.store(PH_DISABLED);
        else if(suspended.load()||latest.blocked)phase.store(PH_WAIT_MAINTENANCE);
        else if(pause)phase.store(PH_WAIT_LEASE);
        else if(!fresh(now))phase.store(PH_WAIT_SNAPSHOT);
        else phase.store(PH_WAIT_WIFI);
        if(online.load()||mqtt.connected()){lose(true);if(pause)tried=false;}
      }
      else if(!mqtt.connected()){
        if(online.load())lose(false);
        if(!tried||uint32_t(now-lastTry)>=20000){
          if(!HttpsTransport::tryAcquireMqtt())phase.store(PH_WAIT_LEASE);
          else{
            tried=true;lastTry=now;attempts.fetch_add(1);phase.store(PH_CONNECTING);
            // Same direct connection sequence as SUP1 and the standalone AWG2 probe.
            tls.stop();if(brokerCa)tls.setCACert(brokerCa);else tls.setInsecure();tls.setHandshakeTimeout(8);
            bool ok=mqtt.connect(clientId,cfg.user,cfg.pass,availTopic,1,true,"offline",true);
            HttpsTransport::release();
            if(!ok){connectionFailure(PH_CONNECT_FAILED);lose(false);}
            else if(!mqtt.subscribe(cmdTopic,1)){connectionFailure(PH_SUBSCRIBE_FAILED);lose(false);}
            else if(!mqtt.publish(availTopic,"online",true)){connectionFailure(PH_AVAIL_FAILED);lose(false);}
            else{
              session.fetch_add(1);lastMqttState.store(0);lastTlsError.store(0);phase.store(PH_ONLINE);online.store(true);dirty=true;
              Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu MQTT_CONNECTED attempt=%lu\n",id,version,(unsigned long)build,(unsigned long)attempts.load());
            }
          }
        }
      }else{
        if(!mqtt.loop()){connectionFailure(PH_LINK_LOST);lose(false);}
        else{
          Result r{};
          if(xQueueReceive(results,&r,0)==pdPASS&&r.session==session.load()){
            event(r.dispatched?"DISPATCHED":"REJECTED_EXPIRED_OR_BLOCKED");dirty=true;
          }
          Output output{};
          if(outputs&&xQueueReceive(outputs,&output,0)==pdPASS){
            if(!mqtt.publish(output.diagnostic?diagTopic:responseTopic,output.text,false)){
              connectionFailure(PH_STATUS_FAILED);lose(false);
            }
          }
          now=millis();
          if(mqtt.connected()&&(dirty||uint32_t(now-lastStatus)>=5000)){if(!sendStatus(now)){connectionFailure(PH_STATUS_FAILED);lose(false);}}
        }
      }
      vTaskDelay(pdMS_TO_TICKS(25));
    }
  }
public:
  // Configuration is local only and applies on reboot. No credential echo.
  static bool configure(const char* device,const char* args){
    Credentials c{};char extra;
    bool ok=sscanf(args,"%95s %127s %c",c.user,c.pass,&extra)==2&&validField(c.user,sizeof c.user)&&validField(c.pass,sizeof c.pass);
    if(ok){char ns[16];namespaceFor(ns,sizeof ns,device);Preferences p;ok=p.begin(ns,false);if(ok){ok=p.putBytes("credentials",&c,sizeof c)==sizeof c;p.end();}}
    memset(&c,0,sizeof c);return ok;
  }
  static bool clear(const char* device){
    char ns[16];namespaceFor(ns,sizeof ns,device);Preferences p;
    if(!p.begin(ns,false))return false;bool ok=!p.isKey("credentials")||p.remove("credentials");p.end();return ok;
  }
  bool begin(const char* device,const char* ver,uint32_t b,ConnectivityService& network,const char* ca=nullptr){
    snprintf(id,sizeof id,"%s",device);snprintf(version,sizeof version,"%s",ver);build=b;net=&network;brokerCa=ca;
    namespaceFor(ns,sizeof ns,device);
    if(!load()){memset(&cfg,0,sizeof cfg);return true;} // unconfigured: no worker or TLS connection
    const char* lower=!strcmp(device,"AWG1")?"awg1":!strcmp(device,"AWG2")?"awg2":!strcmp(device,"PMON")?"pmon":!strcmp(device,"BMON")?"bmon":nullptr;
    if(!lower)return false;
    snprintf(clientId,sizeof clientId,"suelo-rancho-%s",lower);
    snprintf(cmdTopic,sizeof cmdTopic,"suelo/rancho/%s/cmd",lower);
    snprintf(statusTopic,sizeof statusTopic,"suelo/rancho/%s/status",lower);
    snprintf(eventTopic,sizeof eventTopic,"suelo/rancho/%s/event",lower);
    snprintf(diagTopic,sizeof diagTopic,"suelo/rancho/%s/diag",lower);
    snprintf(responseTopic,sizeof responseTopic,"suelo/rancho/%s/response",lower);
    snprintf(availTopic,sizeof availTopic,"suelo/rancho/%s/availability",lower);
    snapshots=xQueueCreate(1,sizeof(Snapshot));requests=xQueueCreate(1,sizeof(Request));results=xQueueCreate(1,sizeof(Result));outputs=xQueueCreate(8,sizeof(Output));
    if(snapshots&&requests&&results&&outputs&&xTaskCreatePinnedToCore(entry,"awg-mqtt",8192,this,1,&task,1)==pdPASS)return true;
    if(snapshots)vQueueDelete(snapshots);if(requests)vQueueDelete(requests);if(results)vQueueDelete(results);if(outputs)vQueueDelete(outputs);
    snapshots=requests=results=outputs=nullptr;task=nullptr;memset(&cfg,0,sizeof cfg);return false;
  }
  void off(){disabled.store(true);session.fetch_add(1);}
  void suspend(bool value){suspended.store(value);}
  bool active()const{return task!=nullptr;}
  void publish(const Snapshot& s){if(snapshots)xQueueOverwrite(snapshots,&s);}
  bool take(Request& r,bool blocked){
    if(!requests||xQueueReceive(requests,&r,0)!=pdPASS)return false;
    if(awgmqtt::dispatchable(millis(),r.at,r.session,session.load(),online.load()&&!disabled.load()&&!suspended.load(),blocked))return true;
    finish(r,false);return false;
  }
  void finish(const Request& r,bool dispatched){if(results){Result result{dispatched,r.session};xQueueOverwrite(results,&result);}}
  // Called only by the AWG loop. MQTT publishing remains in the network worker.
  // Pacing is driven by the AWG controller loop, never by blocking this queue.
  unsigned responseSpaces()const{return outputs?unsigned(uxQueueSpacesAvailable(outputs)):0;}
  bool reply(const char* text,bool diagnostic){
    if(!outputs||!text||!text[0])return false;
    Output o{};snprintf(o.text,sizeof o.text,"%s",text);o.diagnostic=diagnostic;
    if(xQueueSend(outputs,&o,0)==pdPASS)return true;
    outputDropped.fetch_add(1);return false;
  }
  void status(Print& out=Serial){
    out.printf("DEVICE=%s VERSION=%s BUILD=%lu MQTT configured=%d enabled=%d online=%d stack_free=%lu phase=%s attempts=%lu mqtt_state=%d tls=%d\n",id,version,(unsigned long)build,int(active()),int(active()&&!disabled.load()),int(online.load()),(unsigned long)(task?uxTaskGetStackHighWaterMark(task):0),phaseName(phase.load()),(unsigned long)attempts.load(),lastMqttState.load(),lastTlsError.load());
    out.printf("MQTT output_dropped=%lu reply_queue_free=%u/%u\n",(unsigned long)outputDropped.load(),responseSpaces(),8U);
  }
};
}
