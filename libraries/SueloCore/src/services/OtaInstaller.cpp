#include "OtaInstaller.h"
#include "HttpsTransport.h"
#include "GithubRoots.h"
#include "../config/OTAConfig.h"
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <mbedtls/sha256.h>
#include <cstring>
namespace suelo {
namespace {
class FlashSink : public Stream {
public:
 FlashSink(OtaInstaller& owner,esp_ota_handle_t h,uint32_t expected,std::atomic<uint32_t>& count):owner(owner),handle(h),expected(expected),count(count){mbedtls_sha256_init(&sha);valid=mbedtls_sha256_starts(&sha,0)==0;}
 ~FlashSink(){mbedtls_sha256_free(&sha);}
 int available() override{return 0;} int read() override{return -1;} int peek() override{return -1;} void flush() override{}
 size_t write(uint8_t b) override{return write(&b,1);}
 size_t write(const uint8_t* b,size_t n) override{
  if(!valid||!owner.allowed()||millis()-start>180000||n>expected-count.load()){valid=false;return 0;}
  if(esp_ota_write(handle,b,n)!=ESP_OK||mbedtls_sha256_update(&sha,b,n)!=0){valid=false;return 0;}
  count.fetch_add(n);vTaskDelay(1);return n;
 }
 bool verify(const char* expectedHash){uint8_t digest[32];char actual[65]{};if(!valid||count.load()!=expected||mbedtls_sha256_finish(&sha,digest)!=0)return false;for(unsigned i=0;i<32;i++)snprintf(actual+2*i,3,"%02x",unsigned(digest[i]));return strcmp(actual,expectedHash)==0;}
private:
 OtaInstaller& owner;esp_ota_handle_t handle;uint32_t expected;std::atomic<uint32_t>& count;mbedtls_sha256_context sha;bool valid=false;uint32_t start=millis();
};
}
bool OtaInstaller::begin(){return xTaskCreatePinnedToCore(entry,"suelo-ota-write",8192,this,tskIDLE_PRIORITY,&task,0)==pdPASS;}
bool OtaInstaller::start(const OtaManifest& m){if(!task||state()!=IDLE||!allowed()||m.build<=OTAConfig::BUILD)return false;candidate=m;written.store(0);error.store(0);phase.store(WAITING);xTaskNotifyGive(task);return true;}
void OtaInstaller::entry(void* p){static_cast<OtaInstaller*>(p)->run();}
void OtaInstaller::run(){for(;;){
 ulTaskNotifyTake(pdTRUE,portMAX_DELAY);uint32_t wait=millis();bool lease=false;
 while(allowed()&&millis()-wait<20000){if(HttpsTransport::tryAcquire()){lease=true;break;}vTaskDelay(pdMS_TO_TICKS(100));}
 if(!lease){error.store(-201);phase.store(FAILED);continue;}
 phase.store(DOWNLOADING);before.store(ESP.getFreeHeap());int result=-202;
 destination=esp_ota_get_next_update_partition(nullptr);
 if(destination&&candidate.size<=destination->size&&allowed()){
  char url[256];snprintf(url,sizeof url,"%s%s/%s",OTAConfig::BASE_URL,candidate.target,candidate.file);
  NetworkClientSecure client;client.setCACert(GITHUB_ROOTS);client.setHandshakeTimeout(12);
  HTTPClient http;http.setConnectTimeout(8000);http.setTimeout(12000);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  Serial.println("OTA_STAGE HTTPS_BEGIN");
  if(http.begin(client,String(url))){vTaskDelay(1);int code=http.GET();Serial.printf("OTA_STAGE HTTPS_HEADERS http=%d size=%d\n",code,http.getSize());result=code==200?-203:code;
   if(code==200&&http.getSize()==int(candidate.size)&&allowed()){
    esp_ota_handle_t handle;
    Serial.println("OTA_STAGE FLASH_BEGIN");vTaskDelay(1);
    if(esp_ota_begin(destination,OTA_WITH_SEQUENTIAL_WRITES,&handle)==ESP_OK){
     Serial.println("OTA_STAGE FLASH_READY");
     FlashSink sink(*this,handle,candidate.size,written);
     auto* stream=http.getStreamPtr();uint8_t buffer[1024];
     uint32_t started=millis(),lastData=started,nextReport=65536;bool transferOK=stream!=nullptr;
     while(transferOK&&written.load()<candidate.size){
      vTaskDelay(1);
      if(!allowed()||millis()-started>180000||millis()-lastData>12000){transferOK=false;break;}
      int avail=stream->available();
      if(avail<=0){if(!http.connected()){transferOK=false;break;}continue;}
      size_t want=sizeof buffer;uint32_t remaining=candidate.size-written.load();
      if(want>remaining)want=remaining;if(want>size_t(avail))want=size_t(avail);
      int n=stream->read(buffer,want);
      if(n<=0)continue;
      if(sink.write(buffer,size_t(n))!=size_t(n)){transferOK=false;break;}
      lastData=millis();
      if(written.load()>=nextReport){Serial.printf("OTA_STAGE PROGRESS bytes=%lu\n",(unsigned long)written.load());nextReport+=65536;}
     }
     if(transferOK&&sink.verify(candidate.sha256)&&allowed()){
      Serial.println("OTA_STAGE HASH_OK IMAGE_VALIDATE");vTaskDelay(1);
      result=esp_ota_end(handle)==ESP_OK?0:-205;
      Serial.printf("OTA_STAGE IMAGE_VALIDATE_RESULT error=%d\n",result);
     }else{esp_ota_abort(handle);result=-204;}
    }else result=-206;
   }http.end();
  }
 }
 HttpsTransport::release();after.store(ESP.getFreeHeap());error.store(result);phase.store(result==0?VERIFIED:FAILED);
}}
bool OtaInstaller::activate(){return state()==VERIFIED&&allowed()&&destination&&esp_ota_set_boot_partition(destination)==ESP_OK;}
void OtaInstaller::status(){Serial.printf("OTA_INSTALL phase=%d bytes=%lu error=%d heap_before=%lu heap_after=%lu\n",phase.load(),(unsigned long)written.load(),error.load(),(unsigned long)before.load(),(unsigned long)after.load());}
}
