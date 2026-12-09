#include "GoogleSheetsService.h"
#include "HttpsTransport.h"
#include "../config/OTAConfig.h"
#include <Preferences.h>
#include <esp_random.h>
#include <cmath>
#include <cstring>
namespace suelo {
namespace {constexpr uint32_t MAGIC=0x53485401;}
bool GoogleSheetsService::validUrl(const char* s){const char* prefix="https://script.google.com/macros/s/";if(!s||strncmp(s,prefix,strlen(prefix)))return false;size_t n=strlen(s);if(n>=256||n<=strlen(prefix)+5||strcmp(s+n-5,"/exec"))return false;for(const char* p=s+strlen(prefix);p<s+n-5;++p)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-'))return false;return true;}
bool GoogleSheetsService::validKey(const char* s){if(!s||strlen(s)!=64)return false;for(;*s;++s)if(!((*s>='0'&&*s<='9')||(*s>='a'&&*s<='f')))return false;return true;}
bool GoogleSheetsService::begin(const char* device,ConnectivityService& net){
  if(!device||strlen(device)>=sizeof id)return false;strcpy(id,device);snprintf(ns,sizeof ns,"sheet_%s",id);network=&net;
  snprintf(boot,sizeof boot,"%08lx%08lx",(unsigned long)esp_random(),(unsigned long)esp_random());
  Preferences p;if(p.begin(ns,true)){if(p.getBytesLength("cfg")==sizeof config)p.getBytes("cfg",&config,sizeof config);p.end();}
  bool valid=config.magic==MAGIC&&memchr(config.url,0,sizeof config.url)&&memchr(config.key,0,sizeof config.key)&&validUrl(config.url)&&validKey(config.key);
  if(!valid){memset(&config,0,sizeof config);return true;}staged=config;
  queue=xQueueCreate(CAP,sizeof(CloudSample));if(!queue)return false;
  eventQueue=xQueueCreate(1,sizeof(CloudOtaEvent));if(!eventQueue){vQueueDelete(queue);queue=nullptr;return false;}
  if(xTaskCreatePinnedToCore(entry,"suelo-cloud",12288,this,tskIDLE_PRIORITY,&task,0)!=pdPASS){vQueueDelete(queue);vQueueDelete(eventQueue);queue=nullptr;eventQueue=nullptr;return false;}
  ready=true;return true;
}
bool GoogleSheetsService::stageUrl(const char* v){if(!validUrl(v))return false;strcpy(staged.url,v);return true;}
bool GoogleSheetsService::stageKey(const char* v){if(!validKey(v))return false;strcpy(staged.key,v);return true;}
bool GoogleSheetsService::save(){if(inFlight.load()||force.load()||automatic.load())return false;if(!validUrl(staged.url)||!validKey(staged.key))return false;staged.magic=MAGIC;Preferences p;if(!p.begin(ns,false))return false;bool ok=p.putBytes("cfg",&staged,sizeof staged)==sizeof staged;p.end();if(ok)pendingReboot=true;return ok;}
bool GoogleSheetsService::enable(){if(!ready||pendingReboot)return false;automatic.store(true);return true;}
void GoogleSheetsService::disable(){automatic.store(false);force.store(false);}
bool GoogleSheetsService::enqueue(CloudSample s,bool test){if(!ready||pendingReboot||(!test&&!automatic.load()))return false;if(!network->clockSynced()||!ConnectivityService::utc(s.utc,sizeof s.utc)){++unsynced;return false;}s.seq=++seq;if(xQueueSend(queue,&s,0)!=pdPASS){++lost;return false;}if(test)force.store(true);return true;}
bool GoogleSheetsService::enqueueEvent(const CloudOtaEvent& event){if(!ready||!eventQueue||!event.token||!event.outcome)return false;return xQueueOverwrite(eventQueue,&event)==pdPASS;}
void GoogleSheetsService::entry(void* v){static_cast<GoogleSheetsService*>(v)->run();}
void GoogleSheetsService::run(){
  CloudSample batch[BATCH];unsigned n=0;uint32_t next=millis(),nextEvent=millis();
  for(;;){vTaskDelay(pdMS_TO_TICKS(250));if((!automatic.load()&&!force.load())||!network->connected()||!network->clockSynced())continue;
    CloudOtaEvent event{};
    if(automatic.load()&&eventQueue&&xQueuePeek(eventQueue,&event,0)==pdPASS&&event.token!=ackEvent.load()&&event.token!=discardedEvent.load()&&int32_t(millis()-nextEvent)>=0&&HttpsTransport::tryAcquire()){
      inFlight.store(true);++eventTries;bool ok=event.token!=discardedEvent.load()&&sendEvent(event);HttpsTransport::release();inFlight.store(false);
      if(ok)ackEvent.store(event.token);else ++eventFails;nextEvent=millis()+(ok?1000:30000);continue;
    }
    if(int32_t(millis()-next)<0)continue;
    if(!n){unsigned depth=uxQueueMessagesWaiting(queue);if(!depth)continue;if(!force.load()&&depth<BATCH&&accepted.load()!=0)continue;
      while(n<BATCH&&xQueueReceive(queue,&batch[n],0)==pdPASS)++n;pending.store(n);}
    if(!n||!HttpsTransport::tryAcquire())continue;inFlight.store(true);++attempts;heapBefore.store(ESP.getFreeHeap());bool ok=send(batch,n);HttpsTransport::release();heapAfter.store(ESP.getFreeHeap());minHeap.store(ESP.getMinFreeHeap());inFlight.store(false);
    if(ok){accepted.fetch_add(n);n=0;pending.store(0);if(uxQueueMessagesWaiting(queue)==0)force.store(false);next=millis()+1000;}
    else{++failures;next=millis()+30000;}
  }
}
bool GoogleSheetsService::send(const CloudSample* b,unsigned n){
  String payload;if(!payload.reserve(6000)){lastHttp.store(-110);return false;}
  payload="{\"v\":2,\"key\":\"";payload+=config.key;payload+="\",\"device\":\"";payload+=id;payload+="\",\"firmware\":\"";payload+=OTAConfig::VERSION;payload+="\",\"build\":";payload+=(unsigned long)OTAConfig::BUILD;payload+=",\"rows\":[";
  char part[100];char rowId[48];
  for(unsigned i=0;i<n;++i){if(i)payload+=',';snprintf(rowId,sizeof rowId,"%s-%s-%lu",id,boot,(unsigned long)b[i].seq);
    snprintf(part,sizeof part,"[\"%s\",\"%s\",%lu",rowId,b[i].utc,(unsigned long)b[i].uptime);payload+=part;
    for(float v:b[i].values){payload+=',';if(isfinite(v)){snprintf(part,sizeof part,"%.3f",double(v));payload+=part;}else payload+="null";}snprintf(part,sizeof part,",%u,%u]",unsigned(b[i].systemState),unsigned(b[i].otaState));payload+=part;
  }payload+="]}";
  snprintf(part,sizeof part,"OK:%s:%u",rowId,n);return post(payload,part);
}
bool GoogleSheetsService::sendEvent(const CloudOtaEvent& e){
  char eventId[64],part[300],expected[80];snprintf(eventId,sizeof eventId,"%s-ota-%08lx-%lu",id,(unsigned long)e.token,(unsigned long)e.targetBuild);
  String payload="{\"v\":2,\"key\":\"";payload+=config.key;payload+="\",\"device\":\"";payload+=id;
  snprintf(part,sizeof part,"\",\"event\":[\"%s\",\"%s\",\"%s\",%lu,%lu,%u,%ld]}",eventId,e.started,e.finished,(unsigned long)e.sourceBuild,(unsigned long)e.targetBuild,unsigned(e.outcome),(long)e.error);payload+=part;
  snprintf(expected,sizeof expected,"OK:%s:1",eventId);return post(payload,expected);
}
bool GoogleSheetsService::post(const String& payload,const char* expected){
  String response,location;int code=HttpsTransport::request(config.url,payload.c_str(),response,location);
  if(code==302||code==303){if(!location.startsWith("https://script.googleusercontent.com/macros/echo?")||location.length()>4096){lastHttp.store(-103);return false;}String ignored;code=HttpsTransport::request(location.c_str(),nullptr,response,ignored);}
  lastHttp.store(code);return code==200&&response==expected;
}
void GoogleSheetsService::printStatus(){Serial.printf("SHEETS_EVENTS attempts=%lu failures=%lu ack_token=%08lx\n",(unsigned long)eventTries.load(),(unsigned long)eventFails.load(),(unsigned long)ackEvent.load());Serial.printf("SHEETS configured=%d enabled=%d pending_reboot=%d queue=%u pending=%lu dropped=%lu unsynced=%lu acked=%lu attempts=%lu failures=%lu in_flight=%d http=%d heap_before=%lu heap_after=%lu min_heap=%lu\n",ready,automatic.load(),pendingReboot,queue?(unsigned)uxQueueMessagesWaiting(queue):0,(unsigned long)pending.load(),(unsigned long)lost.load(),(unsigned long)unsynced.load(),(unsigned long)accepted.load(),(unsigned long)attempts.load(),(unsigned long)failures.load(),inFlight.load(),lastHttp.load(),(unsigned long)heapBefore.load(),(unsigned long)heapAfter.load(),(unsigned long)minHeap.load());}
}
