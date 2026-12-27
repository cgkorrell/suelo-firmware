#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <atomic>
#include "ConnectivityService.h"
#include "CloudSample.h"
#include "TelemetryJournal.h"
#include "SdService.h"
namespace suelo {
struct CloudOtaEvent {uint32_t magic,token,sourceBuild,targetBuild;char started[25],finished[25];uint8_t outcome;int32_t error;};
class GoogleSheetsService {
public:
  uint32_t stackFree() const {return task?uint32_t(uxTaskGetStackHighWaterMark(task)):0;}
  bool begin(const char* device,ConnectivityService& net,SdService& sd,bool storageAvailable);
  bool begin(const char* device,ConnectivityService& net,SdService& sd,bool storageAvailable,const char* version,uint32_t build);
  // Reuse a supervisor's existing Wi-Fi/SNTP ownership (no new network worker).
  bool begin(const char* device,SdService& sd,bool storageAvailable,const char* version,uint32_t build,bool (*online)(),bool (*clock)());
  bool configured() const{return ready;}
  bool uploadInFlight() const{return inFlight.load();}
  bool stageUrl(const char*);bool stageKey(const char*);bool save();
  bool enable();void disable();bool enabled() const{return automatic.load();}
  bool samplingEnabled() const{return automatic.load()||storageEnabled.load();}
  void setStorageEnabled(bool enabled){storageEnabled.store(enabled&&storageSupported);kick.store(true);}
  bool enqueue(CloudSample sample,bool test=false);
  void printStatus(Print& out=Serial);void printSyncStatus(Print& out=Serial);
  bool syncNow(){if(!ready||pendingReboot)return false;kick.store(true);force.store(true);return true;}
  // A normal reboot preserves the pending sample check. A deliberately
  // requested OTA takes precedence over volatile data in RAM, but still waits
  // for the current worker transaction to finish.
  bool quiesce();bool quiesceForOta();void resume(){gate.store(0);}
  bool enqueueEvent(const CloudOtaEvent& event);
  uint32_t eventAck() const{return ackEvent.load();}
  void discardEvent(uint32_t token){discardedEvent.store(token);if(eventQueue)xQueueReset(eventQueue);}
  uint32_t eventAttempts()const{return eventTries.load();}
  uint32_t eventFailures()const{return eventFails.load();}
private:
  static constexpr unsigned CAP=12,BATCH=5;
  struct Config {uint32_t magic;char url[256];char key[65];};
  Config config{},staged{};char ns[16]{},id[12]{},boot[17]{};bool ready=false,pendingReboot=false,storageSupported=false;
  char firmwareVersion[40]{};uint32_t firmwareBuild=0;
  ConnectivityService* network=nullptr;bool (*onlineFn)()=nullptr;bool (*clockFn)()=nullptr;
  bool connected(){return network?network->connected():(onlineFn&&onlineFn());}
  bool clockSynced(){return network?network->clockSynced():(clockFn&&clockFn());}
  bool beginCommon(const char* device,SdService& storage,bool storageAvailable,const char* version,uint32_t build);
  SdService* sd=nullptr;TelemetryJournal journal;
  QueueHandle_t queue=nullptr,eventQueue=nullptr;TaskHandle_t task=nullptr;
  uint32_t seq=0;std::atomic<bool> automatic{false},force{false},inFlight{false},storageEnabled{false},kick{false};
  std::atomic<int> gate{0}; // 0=idle, 1=worker active, 2=OTA pause
  std::atomic<uint32_t> accepted{0},lost{0},unsynced{0},attempts{0},failures{0},pending{0},heapBefore{0},heapAfter{0},minHeap{0};std::atomic<int> lastHttp{0};
  std::atomic<uint32_t> ackEvent{0},discardedEvent{0},eventTries{0},eventFails{0};
  std::atomic<uint32_t> journalWritten{0},journalAcked{0},journalErrors{0},partialTails{0},fallbackAcked{0},cursorSegment{0},cursorOffset{0},cursorGeneration{0},lastReadCount{0};
  std::atomic<int> journalError{0};std::atomic<bool> storageFault{false},checkpointPending{false},journalEmpty{false},journalScanned{false};
  bool sendEvent(const CloudOtaEvent&);
  bool post(String&,const char* expected);
  static void entry(void*);void run();bool send(const CloudSample*,unsigned);
  bool upload(const CloudSample*,unsigned);
  static bool validUrl(const char*);static bool validKey(const char*);
};
}
