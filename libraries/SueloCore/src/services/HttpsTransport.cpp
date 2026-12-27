#include "HttpsTransport.h"
#include "ServiceLog.h"
#include "GoogleRoots.h"
#include "SmallHttpBody.h"
#include <HTTPClient.h>
#include <cstring>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <NetworkClientSecure.h>
#include <esp_heap_caps.h>
#include <esp_tls.h>
#include <esp_system.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/ssl.h>
#include <mbedtls/version.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include <time.h>
namespace suelo {
namespace {
SemaphoreHandle_t lease=nullptr;
std::atomic<bool> sdWaiting{false},mqttTls{false},otaPriorityRequested{false};
std::atomic<uint32_t> httpsRequestedAt{0};
std::atomic<bool> httpsRequested{false};
constexpr uint32_t NO_DATA_MS=12000,TOTAL_BODY_MS=30000;
// Temporary AWG 81401 diagnostic: only the existing HTTPS lease owner calls this.
// No application payload, credentials, trust bypass or change to the upload result.
bool googleTlsProbeDone=false;
void diagnoseTlsEnvironment(){
  time_t now=time(nullptr); struct tm utc{}; char stamp[32]={};
  if(gmtime_r(&now,&utc))strftime(stamp,sizeof stamp,"%Y-%m-%dT%H:%M:%SZ",&utc);
  Serial.printf("TLS_ENV idf=%s mbedtls=%s utc=%s heap=%u largest_internal=%u\n",
    esp_get_idf_version(),MBEDTLS_VERSION_STRING,stamp,unsigned(ESP.getFreeHeap()),
    unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)));
}
void reportCertificate(const char* label,unsigned depth,const mbedtls_x509_crt* cert){
  char dn[160]={};
  mbedtls_x509_dn_gets(dn,sizeof dn,&cert->subject);
  Serial.printf("%s depth=%u subject=%s\n",label,depth,dn);
  dn[0]=0;mbedtls_x509_dn_gets(dn,sizeof dn,&cert->issuer);
  Serial.printf("%s depth=%u issuer=%s\n",label,depth,dn);
  const auto& from=cert->valid_from;const auto& to=cert->valid_to;
  Serial.printf("%s depth=%u valid_from=%04d-%02d-%02d valid_to=%04d-%02d-%02d\n",
    label,depth,from.year,from.mon,from.day,to.year,to.mon,to.day);
}
void diagnoseGoogleRoots(){
  mbedtls_x509_crt certs;mbedtls_x509_crt_init(&certs);
  int rc=mbedtls_x509_crt_parse(&certs,
    reinterpret_cast<const unsigned char*>(GOOGLE_ROOTS),sizeof(GOOGLE_ROOTS));
  unsigned count=0;
  for(const auto* cert=&certs;cert&&cert->raw.len;cert=cert->next)
    reportCertificate("TLS_CA",++count,cert);
  Serial.printf("TLS_CA_PARSE result=%d parsed=%u expected=5\n",rc,count);
  mbedtls_x509_crt_free(&certs);
}
void reportTlsVerifyFlags(uint32_t flags){
  Serial.printf("TLS_VERIFY flags=0x%08lx\n",static_cast<unsigned long>(flags));
  if(!flags){Serial.println("TLS_VERIFY no flags reported");return;}
  char detail[384]={};
  int rc=mbedtls_x509_crt_verify_info(detail,sizeof detail,"TLS_VERIFY ",flags);
  if(rc>=0)Serial.print(detail);
  else Serial.printf("TLS_VERIFY decode_result=%d\n",rc);
}
void reportTlsPeerIp(esp_tls_t* tls){
  int fd=-1;struct sockaddr_in peer{};socklen_t len=sizeof peer;
  char ip[INET_ADDRSTRLEN]={};
  if(esp_tls_get_conn_sockfd(tls,&fd)==ESP_OK&&fd>=0&&
     getpeername(fd,reinterpret_cast<struct sockaddr*>(&peer),&len)==0&&
     peer.sin_family==AF_INET&&inet_ntop(AF_INET,&peer.sin_addr,ip,sizeof ip))
    Serial.printf("TLS_PROBE peer_ip=%s\n",ip);
  else Serial.println("TLS_PROBE peer_ip=unavailable");
}
void diagnoseGoogleTls(){
  constexpr char host[]="script.google.com";
  Serial.println("TLS_PROBE BEGIN");
  diagnoseTlsEnvironment();
  diagnoseGoogleRoots(); // Free the parsed CA chain before allocating the TLS connection.
  esp_tls_cfg_t cfg{};
  cfg.cacert_buf=reinterpret_cast<const unsigned char*>(GOOGLE_ROOTS);
  cfg.cacert_bytes=sizeof(GOOGLE_ROOTS); // PEM size includes NUL.
  cfg.timeout_ms=8000;cfg.skip_common_name=false;cfg.addr_family=ESP_TLS_AF_INET;
  esp_tls_t* tls=esp_tls_init();
  if(!tls){
    Serial.println("TLS_PROBE allocation_failed");
    Serial.println("TLS_PROBE END");return;
  }
  const int result=esp_tls_conn_new_sync(host,strlen(host),443,&cfg,tls);
  Serial.printf("TLS_PROBE host=%s handshake_result=%d\n",host,result);
  // Read the error record before destroying the context: this clears the record.
  esp_tls_error_handle_t handle=nullptr;
  int tlsCode=0,verifyFlags=0;
  if(esp_tls_get_error_handle(tls,&handle)==ESP_OK&&handle){
    esp_err_t error=esp_tls_get_and_clear_last_error(handle,&tlsCode,&verifyFlags);
    Serial.printf("TLS_PROBE esp_error=%d mbedtls_code=%d\n",int(error),tlsCode);
    reportTlsVerifyFlags(static_cast<uint32_t>(verifyFlags));
  }else Serial.println("TLS_PROBE error_handle_unavailable");
  reportTlsPeerIp(tls);
  // Failed ESP-TLS handshakes need not retain the SSL context or peer certificate.
  if(result==1){
    auto* ssl=static_cast<mbedtls_ssl_context*>(esp_tls_get_ssl_context(tls));
    if(ssl){
      Serial.printf("TLS_PROBE protocol=%s cipher=%s\n",
        mbedtls_ssl_get_version(ssl),mbedtls_ssl_get_ciphersuite(ssl));
#if defined(MBEDTLS_SSL_KEEP_PEER_CERTIFICATE)
      unsigned depth=0;
      for(const auto* cert=mbedtls_ssl_get_peer_cert(ssl);cert;cert=cert->next)
        reportCertificate("TLS_PEER",depth++,cert);
      if(!depth)Serial.println("TLS_PEER chain unavailable");
#else
      Serial.println("TLS_PEER certificate retention disabled");
#endif
    }else Serial.println("TLS_PEER context unavailable");
  }else Serial.println("TLS_PEER chain unavailable after failed handshake");
  esp_tls_conn_destroy(tls);
  Serial.println("TLS_PROBE END");
}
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
bool HttpsTransport::tryAcquireStorage(){
  if(otaPriorityRequested.load()||!lease||xSemaphoreTake(lease,0)!=pdTRUE)return false;
  if(otaPriorityRequested.load()){xSemaphoreGive(lease);return false;}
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
  int code=0;bool googleCertFailure=false;
  { // Destroy the original HTTP/TLS objects before any diagnostic handshake.
  NetworkClientSecure client;client.setCACert(roots?roots:GOOGLE_ROOTS);client.setHandshakeTimeout(12);
  HTTPClient http;http.setConnectTimeout(8000);http.setTimeout(12000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!http.begin(client,String(url)))return -101;
  const char* headers[]={"Location","Transfer-Encoding"};http.collectHeaders(headers,2);
  if(body)http.addHeader("Content-Type","application/json");
  if(roots)http.addHeader("Cache-Control","no-cache");
  vTaskDelay(1);
  if(serviceDebug())Serial.printf("HTTPS_BEGIN service=%s method=%s\n",kind,body?"POST":"GET");
  code=body?http.POST((uint8_t*)body,strlen(body)):http.GET();
  if(code<0||serviceDebug())Serial.printf("HTTPS_HEADERS service=%s http=%d elapsed_ms=%lu\n",kind,code,(unsigned long)(millis()-start));
  if(code<0){char err[128]={};int tls=client.lastError(err,sizeof err);err[sizeof err-1]=0;
    Serial.printf("HTTPS_FAIL service=%s http=%d tls=%d detail=%s\n",kind,code,tls,err);
    googleCertFailure=!roots&&body&&tls==MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
  }
  if(code==302||code==303)location=http.header("Location");
  if(code==200)code=readBody(http,response,limit);
  http.end();
  } // Original client destructors run here.
  vTaskDelay(1);
  if(code<0||serviceDebug())Serial.printf("HTTPS_END service=%s result=%d bytes=%u elapsed_ms=%lu heap=%lu\n",kind,code,(unsigned)response.length(),(unsigned long)(millis()-start),(unsigned long)ESP.getFreeHeap());
  if(code<0||serviceDebug())Serial.printf("HTTPS_MEM service=%s internal_before=%lu largest_before=%lu internal_after=%lu largest_after=%lu stack_free_bytes=%lu\n",kind,(unsigned long)freeBefore,(unsigned long)largestBefore,(unsigned long)heap_caps_get_free_size(caps),(unsigned long)heap_caps_get_largest_free_block(caps),(unsigned long)uxTaskGetStackHighWaterMark(nullptr));
  if(googleCertFailure&&serviceDebug()&&!googleTlsProbeDone){
    googleTlsProbeDone=true;
    diagnoseGoogleTls();
  }
  return code;
}
}
