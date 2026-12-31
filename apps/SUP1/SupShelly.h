#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <services/SmallHttpBody.h>
#include <math.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include "SupShellyPolicy.h"
namespace supshelly {
constexpr const char* IP[3]={"192.168.0.41","192.168.0.42","192.168.0.43"};
constexpr const char* NAME[3]={"AWG1","AWG2","FAN"};
constexpr uint32_t POLL_MS=10000,FRESH_MS=30000;
struct Reading {
 bool valid=false,output=false;
 float watts=NAN,voltage=NAN,current=NAN,wh=NAN;
 uint32_t lastGood=0,successes=0,failures=0;
 int http=0;
 bool fresh(uint32_t now)const{return valid&&uint32_t(now-lastGood)<=FRESH_MS;}
};
// Known local RPC response fields only; no dynamic JSON document.
inline const char* field(const char* s,const char* key){
 char quoted[40];snprintf(quoted,sizeof quoted,"\"%s\"",key);
 const char* p=strstr(s,quoted);if(!p)return nullptr;
 p+=strlen(quoted);while(isspace((unsigned char)*p))++p;
 if(*p++!=':')return nullptr;
 while(isspace((unsigned char)*p))++p;
 return p;
}
inline bool number(const char* p,float& out){
 if(!p||!(*p=='-'||isdigit((unsigned char)*p)))return false;
 char* end=nullptr;float v=strtof(p,&end);
 if(end==p||!isfinite(v))return false;
 while(isspace((unsigned char)*end))++end;
 if(*end!=','&&*end!='}')return false;
 out=v;return true;
}
inline bool parse(const char* s,Reading& r){
 const char* p=field(s,"output");if(!p)return false;
 bool on=!strncmp(p,"true",4);
 if(!on&&strncmp(p,"false",5))return false;
 p+=on?4:5;while(isspace((unsigned char)*p))++p;
 if(*p!=','&&*p!='}')return false;
 const char* e=field(s,"aenergy");if(!e||*e!='{')return false;
 const char* total=field(e,"total");const char* close=strchr(e,'}');
 if(!total||!close||total>=close)return false;
 Reading next=r;
 if(!number(field(s,"apower"),next.watts)||!number(field(s,"voltage"),next.voltage)||
    !number(field(s,"current"),next.current)||!number(total,next.wh)||
    next.voltage<0||next.current<0||next.wh<0)return false;
 next.output=on;r=next;return true;
}
class Controller {
 struct Request {uint8_t device;bool on;};
 struct Result {uint8_t device;Reading reading;bool command,requested,confirmed;};
 QueueHandle_t requests=nullptr,results=nullptr;
 TaskHandle_t task=nullptr;
 Reading cache[3]{};
 bool pending[3]{};
 uint32_t lastAttempt=0;
 bool attempted=false;
 static void entry(void* p){static_cast<Controller*>(p)->run();}
 static bool get(unsigned i,const char* path,char* out,size_t cap,int& code){
  code=0;if(WiFi.status()!=WL_CONNECTED)return false;
  WiFiClient client;HTTPClient http;
  char url[112];snprintf(url,sizeof url,"http://%s%s",IP[i],path);
  http.setConnectTimeout(750);http.setTimeout(750);http.setReuse(false);
  if(!http.begin(client,url))return false;
  // HTTP/1.0 requests a non-chunked response. Bound body size and total read time.
  http.useHTTP10(true);
  code=http.GET();bool ok=false;
  if(code==200){
   int len=http.getSize();
   if(len>=-1&&len<static_cast<int>(cap)){
    suelo::SmallHttpBody body(len>=0?suelo::SmallHttpBody::LENGTH:suelo::SmallHttpBody::CLOSE,cap-1,len>=0?size_t(len):0);
    auto* stream=http.getStreamPtr();uint32_t at=millis();
    while(body.result()==suelo::SmallHttpBody::MORE&&uint32_t(millis()-at)<750){
     if(stream->available()){int c=stream->read();if(c>=0)body.feed(uint8_t(c));}
     else if(!http.connected()){body.eof();break;}
     else vTaskDelay(pdMS_TO_TICKS(5));
    }
    if(body.result()==suelo::SmallHttpBody::DONE&&body.size()<cap){memcpy(out,body.data(),body.size()+1);ok=true;}
   }
  }
  http.end();return ok;
 }
 void run(){
  Reading data[3]{};uint32_t last[3]{};bool seen[3]{};
  unsigned next=0;
  for(;;){
   Request req{};bool command=xQueueReceive(requests,&req,0)==pdPASS;
   unsigned i=command?req.device:next;
   if(!command){
    next=(next+1)%3;
    if(seen[i]&&uint32_t(millis()-last[i])<POLL_MS){vTaskDelay(pdMS_TO_TICKS(30));continue;}
   }
   seen[i]=true;last[i]=millis();
   char body[1025];int code=0;bool sent=true;
   if(command)sent=get(i,req.on?"/rpc/Switch.Set?id=0&on=true":"/rpc/Switch.Set?id=0&on=false",body,sizeof body,code);
   bool ok=get(i,"/rpc/Switch.GetStatus?id=0",body,sizeof body,code)&&parse(body,data[i]);
   auto& r=data[i];r.http=code;
   if(ok){r.valid=true;r.lastGood=millis();++r.successes;}else ++r.failures;
   Result result{uint8_t(i),r,command,req.on,command&&sent&&ok&&r.output==req.on};
   // Bounded result queue; never drop a command completion. Main loop drains it.
   while(xQueueSend(results,&result,pdMS_TO_TICKS(100))!=pdPASS){}
   vTaskDelay(pdMS_TO_TICKS(10));
  }
 }
public:
 bool begin(){
  requests=xQueueCreate(3,sizeof(Request));results=xQueueCreate(6,sizeof(Result));
  if(requests&&results&&xTaskCreate(entry,"sup_shelly",6144,this,1,&task)==pdPASS)return true;
  if(requests)vQueueDelete(requests);if(results)vQueueDelete(results);
  requests=results=nullptr;return false;
 }
 bool requestRelay(unsigned i,bool on){
  if(!task||i>=3||pending[i]||WiFi.status()!=WL_CONNECTED)return false;
  Request r{uint8_t(i),on};
  if(xQueueSend(requests,&r,0)!=pdPASS)return false;
  pending[i]=true;return true;
 }
 void service(Print& out){
  if(!results)return;
  Result r{};
  while(xQueueReceive(results,&r,0)==pdPASS){
   cache[r.device]=r.reading;
   if(r.command){pending[r.device]=false;out.printf("SHELLY %s requested=%s result=%s\n",NAME[r.device],r.requested?"ON":"OFF",r.confirmed?"CONFIRMED":"UNCONFIRMED");}
  }
 }
 void fan(bool wanted,uint32_t now){
  if(!cache[2].fresh(now)||cache[2].output==wanted||pending[2])return;
  if(attempted&&uint32_t(now-lastAttempt)<3000)return;
  attempted=true;lastAttempt=now;requestRelay(2,wanted);
 }
 const Reading& reading(unsigned i)const{return cache[i];}
 float totalPower(uint32_t now)const{
  float sum=0;for(const auto& r:cache){if(!r.fresh(now))return NAN;sum+=r.watts;}return sum;
 }
 void status(Print& out)const{
  uint32_t now=millis();
  for(unsigned i=0;i<3;i++){
   const auto& r=cache[i];bool fresh=r.fresh(now);
   out.printf("SHELLY %s ip=%s fresh=%d relay=%s W=%.1f Wh=%.3f V=%.1f A=%.3f\n",NAME[i],IP[i],fresh,fresh?(r.output?"ON":"OFF"):"UNKNOWN",fresh?r.watts:NAN,fresh?r.wh:NAN,fresh?r.voltage:NAN,fresh?r.current:NAN);
   out.printf("SHELLY %s age_ms=%lu ok=%lu fail=%lu http=%d pending=%d\n",NAME[i],(unsigned long)(r.valid?uint32_t(now-r.lastGood):UINT32_MAX),(unsigned long)r.successes,(unsigned long)r.failures,r.http,pending[i]);
  }
 }
};
}
