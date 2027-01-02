// Actual driver against an in-memory filesystem; no ESP32/FreeRTOS timing claims.
#include <atomic>
#include <Arduino.h>
#include <SD.h>
#include <cassert>
#define private public
#include "services/SdService.h"
#undef private
#include "services/HttpsTransport.h"
namespace suelo {
static bool otaActive=false;
bool HttpsTransport::tryAcquire(){return true;}
bool HttpsTransport::tryAcquireStorage(bool){return !otaActive;}
void HttpsTransport::setOtaPriority(bool value){otaActive=value;}
bool HttpsTransport::otaPriority(){return otaActive;}
void HttpsTransport::storageWaiting(bool){}
void HttpsTransport::release(){}
}
int main(){using suelo::SdService;SdService d,disabled;
 assert(!disabled.begin(-1,-1,-1,-1));assert(!disabled.request(SdService::MOUNT));
 assert(d.begin(4,14,13,17));assert(!d.retryExclusive&&!d.exclusiveMount.load());SdService recovery;assert(recovery.begin(22,18,23,19,true));assert(recovery.retryExclusive&&!recovery.exclusiveMount.load());assert(d.request(SdService::MOUNT));assert(!d.request(SdService::TEST));d.working.store(false);
 assert(d.test()==-21);
 suelo::HttpsTransport::setOtaPriority(true);
 assert(suelo::HttpsTransport::otaPriority());
 assert(!suelo::HttpsTransport::tryAcquireStorage());
 suelo::HttpsTransport::setOtaPriority(false);
 assert(suelo::HttpsTransport::tryAcquireStorage());
 SD.failMount=true;assert(d.mount()==-20&&!d.mounted()&&!SPI.started);assert(d.lastMountError.load()==-20);SD.failMount=false;
 SD.noCard=true;assert(d.mount()==-32&&!d.mounted()&&!SPI.started);assert(d.lastMountError.load()==-32);SD.noCard=false;
 assert(d.mount()==0&&d.mounted()&&SPI.started);assert(d.lastMountError.load()==0);assert(SPI.cs==4&&SPI.clk==14&&SPI.miso==17&&SPI.mosi==13);assert(SD.hz==4000000&&SD.maxFiles==2&&!SD.format);assert(d.capacityMiB==29810);
 SD.files["/existing.csv"]={1,2,3};assert(d.test()==0&&SD.files.size()==1&&SD.files["/existing.csv"].size()==3);
 const char* path="/SUELO_TEST_12345678.bin";SD.files[path]={42};assert(d.test()==-23&&SD.files[path][0]==42);SD.files.erase(path);
 shortWrite=true;assert(d.test()==-25&&SD.exists(path));shortWrite=false;SD.files.erase(path);
 shortRead=true;assert(d.test()==-28&&SD.exists(path));shortRead=false;SD.files.erase(path);
 corruptRead=true;assert(d.test()==-29&&SD.exists(path));corruptRead=false;SD.files.erase(path);
 failRemove=true;assert(d.test()==-30&&SD.exists(path));failRemove=false;SD.files.erase(path);
 assert(d.files()==0);assert(d.unmount()==0&&!d.mounted()&&!SPI.started);assert(d.unmount()==0);assert(d.info()==-21);assert(d.mount()==0);assert(d.test()==0);assert(d.unmount()==0);
 assert(d.execute(SdService::MOUNT)==0&&!d.mounted()&&!SPI.started);
 assert(d.execute(SdService::INFO)==0&&!d.mounted());
 assert(d.execute(SdService::FILES)==0&&!d.mounted());
 assert(d.execute(SdService::UNMOUNT)==0&&!d.mounted());
 SD.failMount=true;assert(d.execute(SdService::TEST)==-20&&!d.mounted()&&!SPI.started);SD.failMount=false;
 shortWrite=true;assert(d.execute(SdService::TEST)==-25&&!d.mounted()&&!SPI.started);shortWrite=false;SD.files.erase(path);
 corruptRead=true;assert(d.execute(SdService::TEST)==-29&&!d.mounted()&&!SPI.started);corruptRead=false;SD.files.erase(path);
 auto before=d.mounts.load();for(int i=0;i<100;++i){assert(d.execute(SdService::TEST)==0&&!d.mounted()&&!SPI.started);}
 assert(d.mounts.load()==before+100&&d.mounts.load()==d.unmounts.load());
 assert(SD.files.size()==1&&SD.files["/existing.csv"].size()==3);
 puts("SD service mock regression PASS (including 100 on-demand cycles)");
}
