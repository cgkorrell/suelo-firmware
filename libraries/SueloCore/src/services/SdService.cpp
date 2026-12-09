#include "SdService.h"
#include "HttpsTransport.h"
#include <SPI.h>
#include <SD.h>
#include <esp_random.h>
namespace suelo {
namespace {
constexpr uint32_t SPI_HZ=4000000, TEST_BYTES=65536;
constexpr size_t BLOCK=512;
uint8_t pattern(uint32_t offset,uint32_t seed){return uint8_t(offset^(offset>>8)^(offset>>16)^seed^(seed>>16));}
}
bool SdService::begin(int cs,int clk,int mosi,int miso){
 if(cs<0||clk<0||mosi<0||miso<0)return false;
 csPin=cs;clkPin=clk;mosiPin=mosi;misoPin=miso;
 return xTaskCreatePinnedToCore(entry,"suelo-sd",6144,this,tskIDLE_PRIORITY,&task,0)==pdPASS;
}
bool SdService::request(Job job){
 if(!task)return false;
 bool expected=false;if(!working.compare_exchange_strong(expected,true))return false;
 if(xTaskNotify(task,uint32_t(job),eSetValueWithOverwrite)!=pdPASS){working.store(false);return false;}
 return true;
}
void SdService::entry(void* arg){static_cast<SdService*>(arg)->run();}
void SdService::run(){
 for(;;){uint32_t job=0;xTaskNotifyWait(0,UINT32_MAX,&job,portMAX_DELAY);
  uint32_t wait=millis();bool lease=false;
  while(millis()-wait<60000){if(HttpsTransport::tryAcquire()){lease=true;break;}vTaskDelay(pdMS_TO_TICKS(100));}
  int rc=-10;uint32_t start=millis();heapBefore.store(ESP.getFreeHeap());
  if(lease){switch(job){case MOUNT:rc=mount();break;case UNMOUNT:rc=unmount();break;case INFO:rc=info();break;case TEST:rc=test();break;case FILES:rc=files();break;default:rc=-11;break;}HttpsTransport::release();}
  heapAfter.store(ESP.getFreeHeap());uint32_t ms=millis()-start;elapsed.store(ms);if(ms>maxElapsed.load())maxElapsed.store(ms);result.store(rc);++jobs;if(rc)++errors;
  Serial.printf("SD_JOB job=%lu result=%d elapsed_ms=%lu heap_before=%lu heap_after=%lu\n",(unsigned long)job,rc,(unsigned long)ms,(unsigned long)heapBefore.load(),(unsigned long)heapAfter.load());
  working.store(false);vTaskDelay(1);
 }
}
int SdService::mount(){
 if(mounted())return info();
 pinMode(csPin,OUTPUT);digitalWrite(csPin,HIGH);SPI.begin(clkPin,misoPin,mosiPin,csPin);
 if(!SD.begin(csPin,SPI,SPI_HZ,"/sd",2,false)||SD.cardType()==CARD_NONE){SD.end();SPI.end();return -20;}
 mountedFlag.store(true);Serial.println("SD mounted at 4000000 Hz");return info();
}
int SdService::unmount(){
 if(mounted()){SD.end();SPI.end();mountedFlag.store(false);}
 capacityMiB.store(0);freeMiB.store(0);cardType.store(0);Serial.println("SD unmounted");return 0;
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
void SdService::status(bool bootEnabled) const{
 Serial.printf("SD available=%d enabled=%d mounted=%d busy=%d spi_hz=%lu jobs=%lu errors=%lu last_result=%d last_ms=%lu max_ms=%lu heap_before=%lu heap_after=%lu capacity_mib=%lu free_mib=%lu\n",available(),bootEnabled,mounted(),busy(),(unsigned long)SPI_HZ,(unsigned long)jobs.load(),(unsigned long)errors.load(),result.load(),(unsigned long)elapsed.load(),(unsigned long)maxElapsed.load(),(unsigned long)heapBefore.load(),(unsigned long)heapAfter.load(),(unsigned long)capacityMiB.load(),(unsigned long)freeMiB.load());
}
}
