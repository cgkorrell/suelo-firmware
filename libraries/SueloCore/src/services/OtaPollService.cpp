#include "OtaPollService.h"
#include "HttpsTransport.h"
#include "RetryBackoff.h"
#include "GithubRoots.h"
#include "../config/OTAConfig.h"
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <cstring>
namespace suelo {
bool OtaPollService::begin(const char* device,ConnectivityService& net){
  if(!device||(strcmp(device,"AWG1")&&strcmp(device,"AWG2")))return false;
  strcpy(id,device);network=&net;const auto* p=esp_ota_get_next_update_partition(nullptr);slot=p?p->size:0;if(!slot)return false;
  snprintf(url,sizeof url,"%s%s/manifest.txt",OTAConfig::BASE_URL,id);
  snapshots=xQueueCreate(1,sizeof(Snapshot));if(!snapshots)return false;Snapshot s{};xQueueOverwrite(snapshots,&s);
  if(xTaskCreatePinnedToCore(entry,"suelo-ota-poll",8192,this,tskIDLE_PRIORITY,&worker,0)!=pdPASS){vQueueDelete(snapshots);snapshots=nullptr;worker=nullptr;return false;}return true;
}
void OtaPollService::entry(void* p){static_cast<OtaPollService*>(p)->run();}
void OtaPollService::run(){
  Snapshot s{};uint32_t next=millis();RetryBackoff backoff;bool wasConnected=false;
  for(;;){vTaskDelay(pdMS_TO_TICKS(250));bool connected=network->connected();if(connected&&!wasConnected){backoff.reset();next=millis();}wasConnected=connected;if(!connected||!network->clockSynced())continue;
    if(!force.load()&&(!automatic.load()||int32_t(millis()-next)<0))continue;
    if(!HttpsTransport::tryAcquire())continue;
    force.exchange(false);s.busy=true;s.valid=false;s.manifest=OtaManifest{};xQueueOverwrite(snapshots,&s);
    char requestUrl[224];snprintf(requestUrl,sizeof requestUrl,"%s?nocache=%08lx",url,(unsigned long)esp_random());
    String body,location;int code=HttpsTransport::request(requestUrl,nullptr,body,location,GITHUB_ROOTS,1024);
    HttpsTransport::release();s.http=code;++s.attempts;s.lastCheck=millis();s.busy=false;
    s.valid=code==200&&parseOtaManifest(body.c_str(),body.length(),id,slot,s.manifest);
    if(!s.valid)++s.failures;
    xQueueOverwrite(snapshots,&s);if(s.valid)backoff.reset();next=millis()+(s.valid?OTAConfig::POLL_MS:backoff.failure());
  }
}
bool OtaPollService::newer(OtaManifest& out){Snapshot s{};if(!snapshots||xQueuePeek(snapshots,&s,0)!=pdPASS||!s.valid||s.busy||millis()-s.lastCheck>120000||s.manifest.build<=OTAConfig::BUILD)return false;out=s.manifest;return true;}
uint8_t OtaPollService::stateCode(){Snapshot s{};if(!worker||!snapshots)return 0;xQueuePeek(snapshots,&s,0);return s.busy?1:!s.attempts?0:!s.valid?5:s.manifest.build>OTAConfig::BUILD?3:s.manifest.build==OTAConfig::BUILD?2:4;}
void OtaPollService::printStatus(){Snapshot s{};if(snapshots)xQueuePeek(snapshots,&s,0);
  const char* state=!worker?"UNAVAILABLE":s.busy?"CHECKING":!s.attempts?"NOT_CHECKED":!s.valid?"CHECK_FAILED":s.manifest.build>OTAConfig::BUILD?"UPDATE_AVAILABLE":s.manifest.build==OTAConfig::BUILD?"CURRENT":"OLDER";
  Serial.printf("OTA state=%s polling=%d current=%s build=%lu attempts=%lu failures=%lu http=%d slot=%lu check_age_ms=%lu\n",state,automatic.load(),OTAConfig::VERSION,(unsigned long)OTAConfig::BUILD,(unsigned long)s.attempts,(unsigned long)s.failures,s.http,(unsigned long)slot,(unsigned long)(s.attempts?millis()-s.lastCheck:0));
  Serial.printf("OTA manifest=%s\n",url);
  if(s.valid)Serial.printf("OTA candidate=%s build=%lu file=%s size=%lu sha256=%s\n",s.manifest.version,(unsigned long)s.manifest.build,s.manifest.file,(unsigned long)s.manifest.size,s.manifest.sha256);
}
}
