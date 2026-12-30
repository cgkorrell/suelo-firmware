#include "SdService.h"
#include "HttpsTransport.h"
#include "ServiceLog.h"
#include <SPI.h>
#include <SD.h>
#include <esp_random.h>
#include <esp_heap_caps.h>
namespace suelo {
namespace {
constexpr uint32_t SPI_HZ=4000000, TEST_BYTES=65536;
constexpr size_t BLOCK=512;
uint8_t pattern(uint32_t offset,uint32_t seed){return uint8_t(offset^(offset>>8)^(offset>>16)^seed^(seed>>16));}
}
bool SdService::begin(int cs,int clk,int mosi,int miso,bool retryWithoutMqtt){
 if(cs<0||clk<0||mosi<0||miso<0)return false;
 csPin=cs;clkPin=clk;mosiPin=mosi;misoPin=miso;retryExclusive=retryWithoutMqtt;
 return xTaskCreatePinnedToCore(entry,"suelo-sd",6144,this,tskIDLE_PRIORITY,&task,0)==pdPASS;
}
bool SdService::request(Job job){
 if(!task||job==JOURNAL)return false;
 bool expected=false;if(!working.compare_exchange_strong(expected,true))return false;
 if(xTaskNotify(task,uint32_t(job),eSetValueWithOverwrite)!=pdPASS){working.store(false);return false;}
 return true;
}
int SdService::transact(int (*op)(void*),void* context){
 if(!task||!op)return -21;
 bool expected=false;if(!working.compare_exchange_strong(expected,true))return -10;
 journalOperation=op;journalContext=context;journalComplete.store(false);
 if(xTaskNotify(task,uint32_t(JOURNAL),eSetValueWithOverwrite)!=pdPASS){working.store(false);return -10;}
 // Context belongs to the waiting worker; do not return early while it is in use.
 while(!journalComplete.load())vTaskDelay(pdMS_TO_TICKS(10));
 return journalResult.load();
}
void SdService::entry(void* arg){static_cast<SdService*>(arg)->run();}
// Caller owns the shared lease. No mounted filesystem survives a job.
int SdService::execute(Job job){
 if(job==UNMOUNT)return unmount();
 if(job!=MOUNT&&job!=INFO&&job!=TEST&&job!=FILES&&job!=JOURNAL)return -11;
 int rc=mount(job!=JOURNAL);
 if(!rc){switch(job){case TEST:rc=test();break;case FILES:rc=files();break;case JOURNAL:rc=journalOperation?journalOperation(journalContext):-11;break;default:break;}}
 unmount();return rc;
}
void SdService::run(){
 int lastLoggedError=0;
 for(;;){uint32_t job=0;xTaskNotifyWait(0,UINT32_MAX,&job,portMAX_DELAY);
  uint32_t start=millis();int rc=0;bool stress=job==STRESS;
  if(stress)stressPassed.store(0);
  for(unsigned cycle=0;cycle<(stress?100U:1U);++cycle){
   auto attempt=[&](bool releaseMqtt)->int{
    uint32_t wait=millis();bool lease=false;
    HttpsTransport::storageWaiting(true);
    while(millis()-wait<60000&&!HttpsTransport::otaPriority()){
      if(HttpsTransport::tryAcquireStorage(releaseMqtt)){lease=true;break;}
      vTaskDelay(pdMS_TO_TICKS(100));
    }
    HttpsTransport::storageWaiting(false);
    uint32_t waited=millis()-wait;lockMs.store(waited);if(waited>maxLockMs.load())maxLockMs.store(waited);
    if(!lease)return -10;
    if(cycle==0)heapBefore.store(ESP.getFreeHeap());
    uint32_t fsStart=millis();int result=execute(stress?TEST:static_cast<Job>(job));
    uint32_t duration=millis()-fsStart;fsMs.store(duration);if(duration>maxFsMs.load())maxFsMs.store(duration);
    heapAfter.store(ESP.getFreeHeap());
    HttpsTransport::release();return result;
   };
   rc=attempt(exclusiveMount.load());
   // Retry only failed initialization, never a partially executed write.
   if(rc==-20&&retryExclusive&&!exclusiveMount.load()){
    Serial.printf("SD_RETRY init_failed internal=%lu largest=%lu; release MQTT TLS\n",
      (unsigned long)mountInternalBefore.load(),(unsigned long)mountLargestBefore.load());
    rc=attempt(true);
    if(rc==0)exclusiveMount.store(true);
   }
   if(rc)break;
   if(stress){++stressPassed;Serial.printf("SD_STRESS cycle=%u/100 heap=%lu\n",cycle+1,(unsigned long)heapAfter.load());}
   // Give polling/upload workers an opportunity between independent cycles.
   vTaskDelay(pdMS_TO_TICKS(stress?250:10));
  }
  if(stress)Serial.printf("SD_STRESS RESULT passed=%lu/100 result=%d\n",(unsigned long)stressPassed.load(),rc);
  stackFree.store(uxTaskGetStackHighWaterMark(nullptr));
  uint32_t ms=millis()-start;elapsed.store(ms);if(ms>maxElapsed.load())maxElapsed.store(ms);result.store(rc);++jobs;if(rc)++errors;
   // Every failure is counted; log transitions rather than repeating the same mount error.
   if((rc&&(rc!=lastLoggedError||serviceDebug()))||(!rc&&lastLoggedError)||(!rc&&job!=JOURNAL&&serviceLogLevel().load()>0))
     Serial.printf("SD_JOB job=%lu result=%d elapsed_ms=%lu heap_before=%lu heap_after=%lu\n",
       (unsigned long)job,rc,(unsigned long)ms,(unsigned long)heapBefore.load(),(unsigned long)heapAfter.load());
   lastLoggedError=rc;
  if(job==JOURNAL){journalResult.store(rc);journalOperation=nullptr;journalContext=nullptr;journalComplete.store(true);}
  working.store(false);vTaskDelay(1);
 }
}
int SdService::mount(bool query){
 if(mounted())return query?info():0;
 const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
 mountInternalBefore.store(heap_caps_get_free_size(caps));
 mountLargestBefore.store(heap_caps_get_largest_free_block(caps));
 pinMode(csPin,OUTPUT);digitalWrite(csPin,HIGH);SPI.begin(clkPin,misoPin,mosiPin,csPin);
 const bool initialized=SD.begin(csPin,SPI,SPI_HZ,"/sd",2,false);
 const int error=!initialized?-20:(SD.cardType()==CARD_NONE?-32:0);
 if(error){SD.end();SPI.end();}
 mountInternalAfter.store(heap_caps_get_free_size(caps));
 mountLargestAfter.store(heap_caps_get_largest_free_block(caps));
 lastMountError.store(error);
 if(error)return error;
 mountedFlag.store(true);++mounts;if(serviceDebug())Serial.println("SD mounted at 4000000 Hz");return query?info():0;
}
int SdService::unmount(){
 if(mounted()){SD.end();SPI.end();mountedFlag.store(false);++unmounts;}
 if(serviceDebug())Serial.println("SD unmounted");
 return 0;
}
int SdService::info(){
 if(!mounted())return -21;
 uint64_t total=SD.totalBytes(),used=SD.usedBytes();cardType.store(SD.cardType());capacityMiB.store(uint32_t(total/1048576ULL));freeMiB.store(uint32_t((total>=used?total-used:0)/1048576ULL));
 Serial.printf("SD_INFO type=%lu card_mib=%llu filesystem_mib=%lu free_mib=%lu\n",(unsigned long)cardType.load(),(unsigned long long)(SD.cardSize()/1048576ULL),(unsigned long)capacityMiB.load(),(unsigned long)freeMiB.load());return total?0:-22;
}
int SdService::test(){
 if(!mounted())return -21;
 // Never overwrite a pre-existing file. Preserve failed diagnostic files for inspection.
 char path[40];uint32_t seed=esp_random();snprintf(path,sizeof path,"/SUELO_TEST_%08lx.bin",(unsigned long)seed);
 if(SD.exists(path))return -23;
 File f=SD.open(path,FILE_WRITE);if(!f)return -24;
 uint8_t buf[BLOCK];uint32_t start=millis();
 for(uint32_t off=0;off<TEST_BYTES;off+=BLOCK){for(size_t i=0;i<BLOCK;++i)buf[i]=pattern(off+i,seed);if(f.write(buf,BLOCK)!=BLOCK){f.close();return -25;}vTaskDelay(1);}
 f.flush();f.close();uint32_t writeMs=millis()-start;
 f=SD.open(path,FILE_READ);if(!f)return -26;
 if(f.size()!=TEST_BYTES){f.close();return -27;}
 start=millis();for(uint32_t off=0;off<TEST_BYTES;off+=BLOCK){if(f.read(buf,BLOCK)!=BLOCK){f.close();return -28;}for(size_t i=0;i<BLOCK;++i)if(buf[i]!=pattern(off+i,seed)){f.close();return -29;}vTaskDelay(1);}f.close();uint32_t readMs=millis()-start;
 if(!SD.remove(path))return -30;
 Serial.printf("SD_TEST PASS bytes=%lu errors=0 write_ms=%lu read_ms=%lu\n",(unsigned long)TEST_BYTES,(unsigned long)writeMs,(unsigned long)readMs);return 0;
}
int SdService::files(){
 if(!mounted())return -21;
 File root=SD.open("/");if(!root||!root.isDirectory()){root.close();return -31;}
 unsigned count=0;while(count<32){File f=root.openNextFile();if(!f)break;Serial.printf("SD_FILE %s %.96s size=%llu\n",f.isDirectory()?"DIR":"FILE",f.name(),(unsigned long long)f.size());f.close();++count;vTaskDelay(1);}root.close();Serial.printf("SD_FILES count=%u limit=32\n",count);return 0;
}
void SdService::status(bool bootEnabled,Print& out) const{
 out.printf("SD_TIMING lock_ms=%lu max_lock_ms=%lu fs_ms=%lu max_fs_ms=%lu\n",(unsigned long)lockMs.load(),(unsigned long)maxLockMs.load(),(unsigned long)fsMs.load(),(unsigned long)maxFsMs.load());
 out.printf("SD_POLICY on_demand=1 mounts=%lu unmounts=%lu stress_passed=%lu stack_free_bytes=%lu capacity_cached=1 exclusive_mqtt=%d\n",(unsigned long)mounts.load(),(unsigned long)unmounts.load(),(unsigned long)stressPassed.load(),(unsigned long)stackFree.load(),int(exclusiveMount.load()));
 out.printf("SD available=%d enabled=%d mounted=%d busy=%d spi_hz=%lu jobs=%lu errors=%lu last_result=%d last_ms=%lu max_ms=%lu heap_before=%lu heap_after=%lu capacity_mib=%lu free_mib=%lu\n",available(),bootEnabled,mounted(),busy(),(unsigned long)SPI_HZ,(unsigned long)jobs.load(),(unsigned long)errors.load(),result.load(),(unsigned long)elapsed.load(),(unsigned long)maxElapsed.load(),(unsigned long)heapBefore.load(),(unsigned long)heapAfter.load(),(unsigned long)capacityMiB.load(),(unsigned long)freeMiB.load());
 const int mountError=lastMountError.load();
 out.printf("SD_MOUNT phase=%s result=%d internal_before=%lu internal_after=%lu largest_before=%lu largest_after=%lu\n",
   mountError==-20?"INIT_FAILED":mountError==-32?"CARD_NONE":"OK",mountError,
   (unsigned long)mountInternalBefore.load(),(unsigned long)mountInternalAfter.load(),
   (unsigned long)mountLargestBefore.load(),(unsigned long)mountLargestAfter.load());
}
}
