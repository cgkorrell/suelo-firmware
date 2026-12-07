#include "HttpsTransport.h"
#include "GoogleRoots.h"
#include <HTTPClient.h>
#include <cstring>
#include <NetworkClientSecure.h>
namespace suelo {
namespace {
class SmallResponse: public Stream {
public:
  char data[160]{};size_t used=0;bool overflow=false;
  int available() override{return 0;}int read() override{return -1;}int peek() override{return -1;}void flush() override{}
  size_t write(uint8_t b) override{return write(&b,1);}
  size_t write(const uint8_t* b,size_t n) override{
    if(n>sizeof(data)-1-used){overflow=true;return 0;}
    memcpy(data+used,b,n);used+=n;data[used]=0;return n;
  }
};
}
int HttpsTransport::request(const char* url,const char* body,String& response,String& location){
  response="";location="";
  if(!url||strncmp(url,"https://",8))return -100;
  NetworkClientSecure client;client.setCACert(GOOGLE_ROOTS);client.setHandshakeTimeout(12);
  HTTPClient http;http.setConnectTimeout(8000);http.setTimeout(12000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!http.begin(client,String(url)))return -101;
  const char* headers[]={"Location"};http.collectHeaders(headers,1);
  if(body)http.addHeader("Content-Type","application/json");
  int code=body?http.POST((uint8_t*)body,strlen(body)):http.GET();
  if(code==302||code==303)location=http.header("Location");
  if(code==200){SmallResponse sink;int n=http.writeToStream(&sink);if(n<0||sink.overflow)code=-102;else response=sink.data;}
  http.end();return code;
}
}
