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
  if(!valid){failure=-220;return 0;}
  if(!owner.allowed()){failure=-210;valid=false;return 0;}
  if(millis()-start>180000){failure=-211;valid=false;return 0;}
  if(n>expected-count.load()){failure=-215;valid=false;return 0;}
  esp_err_t flashError=esp_ota_write(handle,b,n);
  if(flashError!=ESP_OK){failure=-216;Serial.printf("OTA_DETAIL flash_write_err=%ld\n",(long)flashError);valid=false;return 0;}
  int hashError=mbedtls_sha256_update(&sha,b,n);
  if(hashError!=0){failure=-217;Serial.printf("OTA_DETAIL sha_update_err=%d\n",hashError);valid=false;return 0;}
  count.fetch_add(n);vTaskDelay(1);return n;
 }
 int failure=0;
 bool verify(const char* expectedHash){uint8_t digest[32];char actual[65]{};if(!valid||count.load()!=expected||mbedtls_sha256_finish(&sha,digest)!=0)return false;for(unsigned i=0;i<32;i++)snprintf(actual+2*i,3,"%02x",unsigned(digest[i]));return strcmp(actual,expectedHash)==0;}
private:
 OtaInstaller& owner;esp_ota_handle_t handle;uint32_t expected;std::atomic<uint32_t>& count;mbedtls_sha256_context sha;bool valid=false;uint32_t start=millis();
};
}
bool OtaInstaller::begin(){return xTaskCreatePinnedToCore(entry,"suelo-ota-write",8192,this,tskIDLE_PRIORITY,&task,0)==pdPASS;}
bool OtaInstaller::start(const OtaManifest& m){return start(m,OTAConfig::BUILD);}
bool OtaInstaller::start(const OtaManifest& m,uint32_t currentBuild){if(!task||state()!=IDLE||!allowed()||m.build<=currentBuild)return false;candidate=m;written.store(0);error.store(0);phase.store(WAITING);xTaskNotifyGive(task);return true;}
void OtaInstaller::entry(void* p){static_cast<OtaInstaller*>(p)->run();}
bool OtaInstaller::installOnce(const OtaManifest& m,uint32_t currentBuild){
 if(task||state()!=IDLE||!allowed()||m.build<=currentBuild)return false;
 candidate=m;written.store(0);error.store(0);phase.store(WAITING);
 download();return state()==VERIFIED;
}
void OtaInstaller::run(){for(;;){ulTaskNotifyTake(pdTRUE,portMAX_DELAY);download();}}
void OtaInstaller::download(){
 uint32_t wait=millis();bool lease=false;
 while(allowed()&&millis()-wait<20000){if(HttpsTransport::tryAcquire()){lease=true;break;}vTaskDelay(pdMS_TO_TICKS(100));}
 if(!lease){error.store(-201);phase.store(FAILED);return;}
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
     uint32_t started=millis(),lastData=started,nextReport=65536;int transferError=stream?0:-209;
     while(!transferError&&written.load()<candidate.size){
      vTaskDelay(1);
      if(!allowed()){transferError=-210;break;}
      if(millis()-started>180000){transferError=-211;break;}
      if(millis()-lastData>12000){transferError=-212;break;}
      int avail=stream->available();
      if(avail<=0){if(!http.connected()){transferError=-213;break;}continue;}
      size_t want=sizeof buffer;uint32_t remaining=candidate.size-written.load();
      if(want>remaining)want=remaining;if(want>size_t(avail))want=size_t(avail);
      int n=stream->read(buffer,want);
      if(n<0){Serial.printf("OTA_DETAIL stream_read_err=%d\n",n);transferError=-214;break;}
      if(n==0)continue;
      if(sink.write(buffer,size_t(n))!=size_t(n)){transferError=sink.failure?sink.failure:-220;break;}
      lastData=millis();
      if(written.load()>=nextReport){Serial.printf("OTA_STAGE PROGRESS bytes=%lu\n",(unsigned long)written.load());nextReport+=65536;}
     }
     if(!transferError&&written.load()!=candidate.size)transferError=-218;
     if(!transferError&&!allowed())transferError=-210;
     if(!transferError&&!sink.verify(candidate.sha256))transferError=-219;
     if(!transferError&&!allowed())transferError=-210;
     if(!transferError){
      Serial.println("OTA_STAGE HASH_OK IMAGE_VALIDATE");vTaskDelay(1);
      esp_err_t endError=esp_ota_end(handle);result=endError==ESP_OK?0:-205;
      Serial.printf("OTA_DETAIL esp_ota_end=%ld\n",(long)endError);
      Serial.printf("OTA_STAGE IMAGE_VALIDATE_RESULT error=%d\n",result);
     }else{result=transferError;
      Serial.printf("OTA_DETAIL abort=%d bytes=%lu elapsed_ms=%lu no_data_ms=%lu authorization_latched=%d heap=%lu\n",result,(unsigned long)written.load(),(unsigned long)(millis()-started),(unsigned long)(millis()-lastData),allowed(),(unsigned long)ESP.getFreeHeap());
      esp_ota_abort(handle);
     }
    }else result=-206;
   }http.end();
  }
 }
 HttpsTransport::release();after.store(ESP.getFreeHeap());error.store(result);phase.store(result==0?VERIFIED:FAILED);
}
bool OtaInstaller::activate(){return state()==VERIFIED&&allowed()&&destination&&esp_ota_set_boot_partition(destination)==ESP_OK;}
void OtaInstaller::status(Print& out){out.printf("OTA_INSTALL phase=%d bytes=%lu error=%d heap_before=%lu heap_after=%lu\n",phase.load(),(unsigned long)written.load(),error.load(),(unsigned long)before.load(),(unsigned long)after.load());}
}
