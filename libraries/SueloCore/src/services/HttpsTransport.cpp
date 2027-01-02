#include "HttpsTransport.h"
#include "ServiceLog.h"
#include "SmallHttpBody.h"
#include <HTTPClient.h>
#include <cstring>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <NetworkClientSecure.h>
#include <esp_heap_caps.h>
namespace suelo {
namespace {
SemaphoreHandle_t lease=nullptr;
std::atomic<bool> sdWaiting{false},mqttTls{false},otaPriorityRequested{false};
std::atomic<uint32_t> httpsRequestedAt{0};
std::atomic<bool> httpsRequested{false};
constexpr uint32_t NO_DATA_MS=12000,TOTAL_BODY_MS=30000;
int readBody(HTTPClient& http,String& response,size_t limit){
  String encoding=http.header("Transfer-Encoding");encoding.trim();
  const bool chunked=encoding.equalsIgnoreCase("chunked");
  if(encoding.length()&&!chunked&&!encoding.equalsIgnoreCase("identity"))return -120;
  const int length=http.getSize();
  SmallHttpBody parser(chunked?SmallHttpBody::CHUNKED:length>=0?SmallHttpBody::LENGTH:SmallHttpBody::CLOSE,limit,length>=0?size_t(length):0);
  auto* stream=http.getStreamPtr();if(!stream&&parser.result()==SmallHttpBody::MORE)return -121;
  uint8_t buffer[256];uint32_t start=millis(),last=start;
  while(parser.result()==SmallHttpBody::MORE){
    vTaskDelay(1);
    if(millis()-start>=TOTAL_BODY_MS)return -122;
    if(millis()-last>=NO_DATA_MS)return -123;
    int available=stream->available();
    if(available<=0){if(!http.connected()){parser.eof();break;}continue;}
    size_t want=size_t(available);if(want>sizeof buffer)want=sizeof buffer;
    int n=stream->read(buffer,want);if(n<0)return -124;if(!n)continue;
    last=millis();
    for(int i=0;i<n&&parser.result()==SmallHttpBody::MORE;++i)parser.feed(buffer[i]);
  }
  switch(parser.result()){
    case SmallHttpBody::DONE: response=parser.data();return response.length()==parser.size()?200:-128;
    case SmallHttpBody::TOO_LARGE:return -125;
    case SmallHttpBody::TRUNCATED:return -126;
    default:return -127;
  }
}
}
bool HttpsTransport::begin(){if(!lease)lease=xSemaphoreCreateMutex();return lease!=nullptr;}
bool HttpsTransport::mqttPauseRequested(){return httpsRequested.load()&&uint32_t(millis()-httpsRequestedAt.load())<2000;}
bool HttpsTransport::tryAcquire(){
  if((sdWaiting.load()&&!otaPriorityRequested.load())||!lease||xSemaphoreTake(lease,0)!=pdTRUE)return false;
  if(sdWaiting.load()&&!otaPriorityRequested.load()){xSemaphoreGive(lease);return false;}
  if(mqttTls.load()){httpsRequestedAt.store(millis());httpsRequested.store(true);xSemaphoreGive(lease);return false;}
  httpsRequested.store(false);return true;
}
bool HttpsTransport::tryAcquireMqtt(){
  if(sdWaiting.load()||mqttPauseRequested()||!lease||xSemaphoreTake(lease,0)!=pdTRUE)return false;
  if(sdWaiting.load()||mqttPauseRequested()||mqttTls.load()){xSemaphoreGive(lease);return false;}
  mqttTls.store(true);return true;
}
void HttpsTransport::mqttReleased(){mqttTls.store(false);}
bool HttpsTransport::tryAcquireStorage(bool releaseMqtt){
  if(otaPriorityRequested.load()||!lease||xSemaphoreTake(lease,0)!=pdTRUE)return false;
  if(otaPriorityRequested.load()){xSemaphoreGive(lease);return false;}
  // Optional recovery: existing MQTT owner stops TLS before SD.begin.
  // storageWaiting prevents a reconnect while waiting for this lease.
  if(releaseMqtt&&mqttTls.load()){
    httpsRequestedAt.store(millis());httpsRequested.store(true);xSemaphoreGive(lease);return false;
  }
  if(releaseMqtt)httpsRequested.store(false);
  return true;
}
void HttpsTransport::setOtaPriority(bool on){otaPriorityRequested.store(on);}
bool HttpsTransport::otaPriority(){return otaPriorityRequested.load();}
void HttpsTransport::storageWaiting(bool waiting){sdWaiting.store(waiting);}
void HttpsTransport::release(){if(lease)xSemaphoreGive(lease);}
int HttpsTransport::request(const char* url,const char* body,String& response,String& location,const char* roots,size_t limit){
  response="";location="";
  if(!url||strncmp(url,"https://",8))return -100;
  const char* kind=roots?"GITHUB":"SHEETS";uint32_t start=millis();
  const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
  const size_t freeBefore=heap_caps_get_free_size(caps), largestBefore=heap_caps_get_largest_free_block(caps);
  NetworkClientSecure client;
  if(roots)client.setCACert(roots); // Authenticated OTA HTTPS.
  else client.setInsecure(); // Experimental Google Sheets only; no server authentication.
  client.setHandshakeTimeout(12);
  HTTPClient http;http.setConnectTimeout(8000);http.setTimeout(12000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!http.begin(client,String(url)))return -101;
  const char* headers[]={"Location","Transfer-Encoding"};http.collectHeaders(headers,2);
  if(body)http.addHeader("Content-Type","application/json");
  if(roots)http.addHeader("Cache-Control","no-cache");
  vTaskDelay(1);
  if(serviceDebug())Serial.printf("HTTPS_BEGIN service=%s method=%s\n",kind,body?"POST":"GET");
  int code=body?http.POST((uint8_t*)body,strlen(body)):http.GET();
  if(code<0||serviceDebug())Serial.printf("HTTPS_HEADERS service=%s http=%d elapsed_ms=%lu\n",kind,code,(unsigned long)(millis()-start));
  if(code<0){char err[128]={};int tls=client.lastError(err,sizeof err);err[sizeof err-1]=0;
    Serial.printf("HTTPS_FAIL service=%s http=%d tls=%d detail=%s\n",kind,code,tls,err);
  }
  if(code==302||code==303)location=http.header("Location");
  if(code==200)code=readBody(http,response,limit);
  http.end();vTaskDelay(1);
  if(code<0||serviceDebug())Serial.printf("HTTPS_END service=%s result=%d bytes=%u elapsed_ms=%lu heap=%lu\n",kind,code,(unsigned)response.length(),(unsigned long)(millis()-start),(unsigned long)ESP.getFreeHeap());
  if(code<0||serviceDebug())Serial.printf("HTTPS_MEM service=%s internal_before=%lu largest_before=%lu internal_after=%lu largest_after=%lu stack_free_bytes=%lu\n",kind,(unsigned long)freeBefore,(unsigned long)largestBefore,(unsigned long)heap_caps_get_free_size(caps),(unsigned long)heap_caps_get_largest_free_block(caps),(unsigned long)uxTaskGetStackHighWaterMark(nullptr));
  return code;
}
}
