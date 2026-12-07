#include "HttpsTransport.h"
#include "GoogleRoots.h"
#include <HTTPClient.h>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <NetworkClientSecure.h>
namespace suelo {
namespace {
SemaphoreHandle_t lease=nullptr;
class SmallResponse: public Stream {
public:
  char data[1025]{};size_t used=0;bool overflow=false;size_t limit;
  explicit SmallResponse(size_t maxBytes):limit(maxBytes<=1024?maxBytes:1024){}
  int available() override{return 0;}int read() override{return -1;}int peek() override{return -1;}void flush() override{}
  size_t write(uint8_t b) override{return write(&b,1);}
  size_t write(const uint8_t* b,size_t n) override{
    if(n>limit-used){overflow=true;return 0;}
    memcpy(data+used,b,n);used+=n;data[used]=0;return n;
  }
};
}
bool HttpsTransport::begin(){if(!lease)lease=xSemaphoreCreateMutex();return lease!=nullptr;}
bool HttpsTransport::tryAcquire(){return lease&&xSemaphoreTake(lease,0)==pdTRUE;}
void HttpsTransport::release(){if(lease)xSemaphoreGive(lease);}
int HttpsTransport::request(const char* url,const char* body,String& response,String& location,const char* roots,size_t limit){
  response="";location="";
  if(!url||strncmp(url,"https://",8))return -100;
  NetworkClientSecure client;client.setCACert(roots?roots:GOOGLE_ROOTS);client.setHandshakeTimeout(12);
  HTTPClient http;http.setConnectTimeout(8000);http.setTimeout(12000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!http.begin(client,String(url)))return -101;
  const char* headers[]={"Location"};http.collectHeaders(headers,1);
  if(body)http.addHeader("Content-Type","application/json");
  int code=body?http.POST((uint8_t*)body,strlen(body)):http.GET();
  if(code==302||code==303)location=http.header("Location");
  if(code==200){SmallResponse sink(limit);int n=http.writeToStream(&sink);if(n<0||sink.overflow)code=-102;else response=sink.data;}
  http.end();return code;
}
}
