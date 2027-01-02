#include "GoogleSheetsService.h"
#include "HttpsTransport.h"
#include "RetryBackoff.h"
#include "../config/OTAConfig.h"
#include <Preferences.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <cmath>
#include <cstring>
#include <utility>
namespace suelo {
namespace {constexpr uint32_t MAGIC=0x53485401;}
bool GoogleSheetsService::validUrl(const char* s){const char* prefix="https://script.google.com/macros/s/";if(!s||strncmp(s,prefix,strlen(prefix)))return false;size_t n=strlen(s);if(n>=256||n<=strlen(prefix)+5||strcmp(s+n-5,"/exec"))return false;for(const char* p=s+strlen(prefix);p<s+n-5;++p)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-'))return false;return true;}
bool GoogleSheetsService::validKey(const char* s){if(!s||strlen(s)!=64)return false;for(;*s;++s)if(!((*s>='0'&&*s<='9')||(*s>='a'&&*s<='f')))return false;return true;}
bool GoogleSheetsService::begin(const char* device,ConnectivityService& net,SdService& storage,bool storageAvailable){
  return begin(device,net,storage,storageAvailable,OTAConfig::VERSION,OTAConfig::BUILD);
}
bool GoogleSheetsService::begin(const char* device,ConnectivityService& net,SdService& storage,bool storageAvailable,const char* version,uint32_t build){
  network=&net;return beginCommon(device,storage,storageAvailable,version,build);
}
bool GoogleSheetsService::begin(const char* device,SdService& storage,bool storageAvailable,const char* version,uint32_t build,bool (*online)(),bool (*clock)()){
  if(!online||!clock)return false;onlineFn=online;clockFn=clock;return beginCommon(device,storage,storageAvailable,version,build);
}
bool GoogleSheetsService::beginCommon(const char* device,SdService& storage,bool storageAvailable,const char* version,uint32_t build){
  if(!version||!version[0]||strlen(version)>=sizeof firmwareVersion||!build)return false;
  strcpy(firmwareVersion,version);firmwareBuild=build;
  if(!device||strlen(device)>=sizeof id||strlen(device)+6>=sizeof ns)return false;strcpy(id,device);snprintf(ns,sizeof ns,"sheet_%.9s",id);sd=&storage;storageSupported=storageAvailable&&journal.begin(device);
  snprintf(boot,sizeof boot,"%08lx%08lx",(unsigned long)esp_random(),(unsigned long)esp_random());
  Preferences p;if(p.begin(ns,true)){if(p.getBytesLength("cfg")==sizeof config)p.getBytes("cfg",&config,sizeof config);p.end();}
  bool valid=config.magic==MAGIC&&memchr(config.url,0,sizeof config.url)&&memchr(config.key,0,sizeof config.key)&&validUrl(config.url)&&validKey(config.key);
  if(!valid)memset(&config,0,sizeof config);staged=config;
  queue=xQueueCreate(CAP,sizeof(CloudSample));if(!queue)return false;
  eventQueue=xQueueCreate(1,sizeof(CloudOtaEvent));if(!eventQueue){vQueueDelete(queue);queue=nullptr;return false;}
  ready=valid;
  if(xTaskCreatePinnedToCore(entry,"suelo-cloud",12288,this,tskIDLE_PRIORITY,&task,0)!=pdPASS){vQueueDelete(queue);vQueueDelete(eventQueue);queue=nullptr;eventQueue=nullptr;ready=false;return false;}
  return true;
}
bool GoogleSheetsService::stageUrl(const char* v){if(!validUrl(v))return false;strcpy(staged.url,v);return true;}
bool GoogleSheetsService::stageKey(const char* v){if(!validKey(v))return false;strcpy(staged.key,v);return true;}
bool GoogleSheetsService::save(){if(inFlight.load()||force.load()||automatic.load())return false;if(!validUrl(staged.url)||!validKey(staged.key))return false;staged.magic=MAGIC;Preferences p;if(!p.begin(ns,false))return false;bool ok=p.putBytes("cfg",&staged,sizeof staged)==sizeof staged;p.end();if(ok)pendingReboot=true;return ok;}
bool GoogleSheetsService::enable(){if(!ready||pendingReboot)return false;automatic.store(true);kick.store(true);return true;}
void GoogleSheetsService::disable(){automatic.store(false);force.store(false);}
bool GoogleSheetsService::enqueue(CloudSample s,bool test){
  if(!queue||(pendingReboot&&!storageEnabled.load())||gate.load()==2||(!test&&!samplingEnabled())||(test&&!ready&&!storageEnabled.load()))return false;
  if(seq==UINT32_MAX){++lost;return false;}
  snprintf(s.recordId,sizeof s.recordId,"%s-%s-%lu",id,boot,(unsigned long)++seq);
  strncpy(s.firmware,firmwareVersion,sizeof s.firmware-1);s.build=firmwareBuild;
  s.uptime=uint64_t(esp_timer_get_time())/1000;
  s.utc[0]=0;s.timeQuality=0;
  if(clockSynced()&&ConnectivityService::utc(s.utc,sizeof s.utc))s.timeQuality=connected()?1:2;
  else ++unsynced; // Retained, not dropped. Unknown UTC is explicitly blank.
  if(xQueueSend(queue,&s,0)!=pdPASS){++lost;return false;}if(test&&ready&&!pendingReboot){force.store(true);kick.store(true);}return true;
}
bool GoogleSheetsService::quiesce(){
 int expected=0;if(!gate.compare_exchange_strong(expected,2))return false;
 if((queue&&uxQueueMessagesWaiting(queue))||pending.load()){gate.store(0);return false;}
 return true;
}
bool GoogleSheetsService::quiesceForOta(){
 int expected=0;
 return gate.compare_exchange_strong(expected,2);
}
bool GoogleSheetsService::enqueueEvent(const CloudOtaEvent& event){if(!ready||!eventQueue||!event.token||!event.outcome)return false;return xQueueOverwrite(eventQueue,&event)==pdPASS;}
void GoogleSheetsService::entry(void* v){static_cast<GoogleSheetsService*>(v)->run();}
// Job contexts are valid until SdService::transact returns. No filesystem calls here.
namespace {
struct AppendJob {TelemetryJournal* j;const CloudSample* row;};
struct BatchJob {TelemetryJournal* j;JournalBatch* batch;};
struct AppendBatchJob {TelemetryJournal* j;const CloudSample* rows;unsigned count,written=0;};
int appendBatchJob(void* v){auto& x=*static_cast<AppendBatchJob*>(v);return x.j->appendBatch(x.rows,x.count,x.written);}
int appendJob(void* v){auto& x=*static_cast<AppendJob*>(v);return x.j->append(*x.row);}
int readJob(void* v){auto& x=*static_cast<BatchJob*>(v);return x.j->readBatch(*x.batch);}
int ackJob(void* v){auto& x=*static_cast<BatchJob*>(v);return x.j->acknowledge(*x.batch);}
struct GateRelease {std::atomic<int>& g;~GateRelease(){g.store(0);}};
}
bool GoogleSheetsService::upload(const CloudSample* rows,unsigned n){
 if(!n||!HttpsTransport::tryAcquire())return false;
 inFlight.store(true);++attempts;heapBefore.store(ESP.getFreeHeap());bool ok=send(rows,n);HttpsTransport::release();heapAfter.store(ESP.getFreeHeap());minHeap.store(ESP.getMinFreeHeap());inFlight.store(false);
 if(ok)accepted.fetch_add(n);else ++failures;return ok;
}
void GoogleSheetsService::run(){
  // A batch read from SD can be discarded/re-read; a fallback batch is volatile until ACKed.
  JournalBatch disk{};CloudSample fallback[BATCH]{};unsigned n=0;
  uint32_t next=millis(),nextEvent=millis(),nextWrite=millis(),nextCheckpoint=millis(),nextRead=millis(),lastSend=millis();
  bool awaitingCheckpoint=false,draining=false,writeFault=false,readFault=false,ackFault=false;uint32_t sinceRead=0;
  RetryBackoff uploadBackoff,eventBackoff;bool wasConnected=false;
  const bool simple=!strcmp(id,"PMON");uint32_t firstBuffered=0;
  for(;;){
    vTaskDelay(pdMS_TO_TICKS(250));int expected=0;if(!gate.compare_exchange_strong(expected,1))continue;GateRelease release{gate};
    bool storage=storageEnabled.load();bool online=ready&&(automatic.load()||force.load())&&connected()&&clockSynced();
    uint32_t now=millis();bool linkUp=connected();if(linkUp&&!wasConnected){uploadBackoff.reset();eventBackoff.reset();next=now;nextRead=now;nextEvent=now;}wasConnected=linkUp;
    if(kick.exchange(false)){nextRead=now;next=now;nextWrite=now;nextCheckpoint=now;draining=true;}
     auto storageResult=[&](int rc,bool& fault){if(rc==-10)return;
       fault=rc!=0;storageFault.store(writeFault||readFault||ackFault);
       if(rc){const int prior=journalError.exchange(rc);++journalErrors;
         if(rc!=prior)Serial.printf("JOURNAL error=%d; retained data not erased\n",rc);
       }else if(!storageFault.load())journalError.store(0);
     };
     auto retryMs=[](int rc)->uint32_t{
       return rc==-10?250U:(rc==-20||rc==-32?300000U:30000U);
     };
    // Checkpoint acknowledged data before reading another durable batch. A failed checkpoint
    // is retried, never interpreted as permission to discard or advance past data.
    if(storage&&awaitingCheckpoint&&int32_t(now-nextCheckpoint)>=0){BatchJob job{&journal,&disk};int rc=sd->transact(ackJob,&job);storageResult(rc,ackFault);
      if(!rc){journalAcked.fetch_add(disk.count);cursorSegment.store(disk.after.segment);cursorOffset.store(disk.after.end);cursorGeneration.store(disk.before.generation+1);awaitingCheckpoint=false;checkpointPending.store(false);draining=disk.count==BATCH;disk.count=0;nextRead=millis()+1000;nextCheckpoint=millis();}
      else {nextCheckpoint=millis()+retryMs(rc);if(rc==TelemetryJournal::CONFLICT){
        // Card/cursor changed: discard only the volatile ACK reference, never the disk data.
        awaitingCheckpoint=false;checkpointPending.store(false);disk.count=0;nextRead=nextCheckpoint;
      }}
    }
    if(simple){
      // Five one-minute records, or flush a partial batch after five minutes/manual sync.
      if(!n&&uxQueueMessagesWaiting(queue))firstBuffered=now;
      while(n<BATCH&&xQueueReceive(queue,&fallback[n],0)==pdPASS)++n;
      pending.store(n);
      bool due=n&&(n==BATCH||force.load()||uint32_t(now-firstBuffered)>=300000);
      if(storage&&due&&int32_t(now-nextWrite)>=0){
        AppendBatchJob job{&journal,fallback,n};int rc=sd->transact(appendBatchJob,&job);storageResult(rc,writeFault);
        if(job.written){
          journalWritten.fetch_add(job.written);sinceRead+=job.written;journalEmpty.store(false);
          for(unsigned i=job.written;i<n;++i)fallback[i-job.written]=fallback[i];
          n-=job.written;pending.store(n);nextRead=millis();
        }
        nextWrite=millis()+(rc?retryMs(rc):0);
      }
    }else{
    // Recover older volatile fallback rows to disk before accepting newer rows, even offline.
    if(n&&storage&&int32_t(millis()-nextWrite)>=0){
      AppendJob job{&journal,&fallback[0]};int rc=sd->transact(appendJob,&job);storageResult(rc,writeFault);
      if(!rc){++journalWritten;++sinceRead;journalEmpty.store(false);for(unsigned i=1;i<n;++i)fallback[i-1]=fallback[i];--n;pending.store(n);nextRead=millis();nextWrite=millis();continue;}
      nextWrite=millis()+retryMs(rc);
    }
    // Acquisition is independent of internet/time/Sheets enablement. Pop only after confirmed SD write.
    // At most one row per iteration; this bounds monopolization of the filesystem/HTTPS lease.
    if(storage&&!n&&int32_t(millis()-nextWrite)>=0){CloudSample row{};if(xQueuePeek(queue,&row,0)==pdPASS){AppendJob job{&journal,&row};int rc=sd->transact(appendJob,&job);storageResult(rc,writeFault);
      if(!rc){CloudSample removed{};xQueueReceive(queue,&removed,0);++journalWritten;++sinceRead;journalEmpty.store(false);if(sinceRead>=BATCH)nextRead=millis();nextWrite=millis();}
      else nextWrite=millis()+retryMs(rc);
    }}
    }
    if(!online)continue;
    if(storage&&!writeFault&&uxQueueMessagesWaiting(queue))continue;
    CloudOtaEvent event{};
    if(automatic.load()&&eventQueue&&xQueuePeek(eventQueue,&event,0)==pdPASS&&event.token!=ackEvent.load()&&event.token!=discardedEvent.load()&&int32_t(millis()-nextEvent)>=0&&HttpsTransport::tryAcquire()){
      inFlight.store(true);++eventTries;bool ok=event.token!=discardedEvent.load()&&sendEvent(event);HttpsTransport::release();inFlight.store(false);
      if(ok){ackEvent.store(event.token);eventBackoff.reset();}else ++eventFails;nextEvent=millis()+(ok?1000:eventBackoff.failure());continue;
    }
    if(int32_t(millis()-next)<0)continue;
    // Do not bypass a healthy journal solely because the SD worker is momentarily busy.
    if(n&&storage&&!writeFault&&!simple)continue;
    if(n&&(!simple||!storage||writeFault)){
      if(simple&&n<BATCH&&!force.load()&&uint32_t(now-firstBuffered)<300000)continue;unsigned before=attempts.load();bool ok=upload(fallback,n);if(attempts.load()==before)continue;
      if(ok){uploadBackoff.reset();fallbackAcked.fetch_add(n);n=0;pending.store(0);lastSend=millis();next=millis()+1000;}else next=millis()+uploadBackoff.failure();continue;
    }
    // Replay oldest unacknowledged records first. The entire on-card batch keeps its original
    // record IDs, firmware versions and collection times; no SD mount survives the TLS call.
    if(storage&&!awaitingCheckpoint&&int32_t(millis()-nextRead)>=0&&(!simple||!journalScanned.load()||!journalEmpty.load()||sinceRead)){
      BatchJob job{&journal,&disk};int rc=sd->transact(readJob,&job);storageResult(rc,readFault);
      if(!rc){sinceRead=0;journalScanned.store(true);lastReadCount.store(disk.count);partialTails.fetch_add(disk.partialTails);if(disk.partialTails)Serial.printf("JOURNAL incomplete tails=%lu (preserved, not replayable)\n",(unsigned long)disk.partialTails);
        cursorSegment.store(disk.before.segment);cursorOffset.store(disk.before.end);cursorGeneration.store(disk.before.generation);journalEmpty.store(disk.count==0);
        if(disk.count){
          if(!simple&&disk.count<BATCH&&!force.load()&&!draining&&accepted.load()!=0&&millis()-lastSend<300000){nextRead=millis()+60000;continue;}
          unsigned before=attempts.load();bool ok=upload(disk.rows,disk.count);if(attempts.load()==before){nextRead=millis()+250;continue;}
          if(ok){uploadBackoff.reset();awaitingCheckpoint=true;checkpointPending.store(true);lastSend=millis();nextCheckpoint=millis();next=millis()+1000;}
          else {next=millis()+uploadBackoff.failure();nextRead=next;}continue;}
        draining=false;nextRead=millis()+60000;
      }else if(rc==-10){nextRead=millis()+250;continue;}else {nextRead=millis()+retryMs(rc);}
    }
    if(storage&&!writeFault){
      if(journalEmpty.load()&&!awaitingCheckpoint&&!uxQueueMessagesWaiting(queue)&&(!simple||!n))force.store(false);
      continue;
    }
    // Explicit degraded mode: continue cloud telemetry with stable IDs if media fails or is
    // disabled. This is volatile; count direct acknowledgments separately from durable ones.
    unsigned depth=uxQueueMessagesWaiting(queue);if(!depth){if(!storage)force.store(false);continue;}
    if(depth<BATCH&&!force.load()&&accepted.load()!=0&&millis()-lastSend<300000)continue;
    while(n<BATCH&&xQueueReceive(queue,&fallback[n],0)==pdPASS)++n;pending.store(n);
  }
}
bool GoogleSheetsService::send(const CloudSample* b,unsigned n){
  if(!n||n>BATCH)return false;String payload;if(!payload.reserve(4096)){lastHttp.store(-110);return false;}
  bool equipment=false;if(!strcmp(id,"SUP1"))for(unsigned i=0;i<n;++i)if(b[i].systemState==SUP1_EQUIPMENT_SAMPLE)equipment=true;
  bool water=false;if(!strcmp(id,"AWG1")||!strcmp(id,"AWG2"))for(unsigned i=0;i<n;++i)if(b[i].build>=81801)water=true;
  payload=equipment?"{\"v\":4,\"key\":\"":water?"{\"v\":5,\"key\":\"":"{\"v\":3,\"key\":\"";payload+=config.key;payload+="\",\"device\":\"";payload+=id;payload+="\",\"rows\":[";
  char part[160];
  for(unsigned i=0;i<n;++i){if(i)payload+=',';
    snprintf(part,sizeof part,"[\"%s\",\"%s\",%llu",b[i].recordId,b[i].utc,(unsigned long long)b[i].uptime);payload+=part;
    for(float v:b[i].values){payload+=',';if(isfinite(v)){snprintf(part,sizeof part,"%.9g",double(v));payload+=part;}else payload+="null";}
    snprintf(part,sizeof part,",%u,%u,\"%s\",%lu,%u]",unsigned(b[i].systemState),unsigned(b[i].otaState),b[i].firmware,(unsigned long)b[i].build,unsigned(b[i].timeQuality));payload+=part;
  }payload+="]}";
  snprintf(part,sizeof part,"OK:%s:%u",b[n-1].recordId,n);return post(payload,part);
}
bool GoogleSheetsService::sendEvent(const CloudOtaEvent& e){
  char eventId[64],part[300],expected[80];snprintf(eventId,sizeof eventId,"%s-ota-%08lx-%lu",id,(unsigned long)e.token,(unsigned long)e.targetBuild);
  String payload="{\"v\":2,\"key\":\"";payload+=config.key;payload+="\",\"device\":\"";payload+=id;
  snprintf(part,sizeof part,"\",\"event\":[\"%s\",\"%s\",\"%s\",%lu,%lu,%u,%ld]}",eventId,e.started,e.finished,(unsigned long)e.sourceBuild,(unsigned long)e.targetBuild,unsigned(e.outcome),(long)e.error);payload+=part;
  snprintf(expected,sizeof expected,"OK:%s:1",eventId);return post(payload,expected);
}
bool GoogleSheetsService::post(String& payload,const char* expected){
  String response,location;int code;
  // Release serialized request memory before the second TLS handshake for the ACK.
  {String body(std::move(payload));code=HttpsTransport::request(config.url,body.c_str(),response,location);}
  if(code==302||code==303){if(!location.startsWith("https://script.googleusercontent.com/macros/echo?")||location.length()>4096){lastHttp.store(-103);return false;}String ignored;code=HttpsTransport::request(location.c_str(),nullptr,response,ignored);}
  lastHttp.store(code);return code==200&&response==expected;
}
void GoogleSheetsService::printSyncStatus(Print& out){out.printf("SYNC storage=%d fault=%d last_error=%d journal_written_boot=%lu journal_acked_boot=%lu fallback_acked_boot=%lu partial_tails_seen=%lu checkpoint_pending=%d journal_scanned=%d journal_empty=%d last_read_count=%lu cursor_generation=%lu cursor_segment=%lu cursor_offset=%lu journal_errors=%lu\n",storageEnabled.load(),storageFault.load(),journalError.load(),(unsigned long)journalWritten.load(),(unsigned long)journalAcked.load(),(unsigned long)fallbackAcked.load(),(unsigned long)partialTails.load(),checkpointPending.load(),journalScanned.load(),journalEmpty.load(),(unsigned long)lastReadCount.load(),(unsigned long)cursorGeneration.load(),(unsigned long)cursorSegment.load(),(unsigned long)cursorOffset.load(),(unsigned long)journalErrors.load());}
void GoogleSheetsService::printStatus(Print& out){out.printf("SHEETS_EVENTS attempts=%lu failures=%lu ack_token=%08lx\n",(unsigned long)eventTries.load(),(unsigned long)eventFails.load(),(unsigned long)ackEvent.load());out.printf("SHEETS configured=%d enabled=%d pending_reboot=%d queue=%u pending=%lu dropped=%lu unsynced=%lu acked=%lu attempts=%lu failures=%lu in_flight=%d http=%d heap_before=%lu heap_after=%lu min_heap=%lu\n",ready,automatic.load(),pendingReboot,queue?(unsigned)uxQueueMessagesWaiting(queue):0,(unsigned long)pending.load(),(unsigned long)lost.load(),(unsigned long)unsynced.load(),(unsigned long)accepted.load(),(unsigned long)attempts.load(),(unsigned long)failures.load(),inFlight.load(),lastHttp.load(),(unsigned long)heapBefore.load(),(unsigned long)heapAfter.load(),(unsigned long)minHeap.load());printSyncStatus(out);}
}
