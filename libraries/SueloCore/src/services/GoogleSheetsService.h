#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <atomic>
#include "ConnectivityService.h"
namespace suelo {
// Keep order in sync with cloud/Code.gs. NaN means unavailable, not zero.
struct CloudSample {char utc[25];uint32_t uptime;uint32_t seq;float values[23];uint8_t systemState,otaState;};
struct CloudOtaEvent {uint32_t magic,token,sourceBuild,targetBuild;char started[25],finished[25];uint8_t outcome;int32_t error;};
class GoogleSheetsService {
public:
  uint32_t stackFree() const {return task?uint32_t(uxTaskGetStackHighWaterMark(task)):0;}
  bool begin(const char* device,ConnectivityService& net);
  bool configured() const{return ready;}
  bool stageUrl(const char*);bool stageKey(const char*);bool save();
  bool enable();void disable();bool enabled() const{return automatic.load();}
  bool enqueue(CloudSample sample,bool test=false);
  void printStatus();
  bool enqueueEvent(const CloudOtaEvent& event);
  uint32_t eventAck() const{return ackEvent.load();}
  void discardEvent(uint32_t token){discardedEvent.store(token);if(eventQueue)xQueueReset(eventQueue);}
  uint32_t eventAttempts()const{return eventTries.load();}
  uint32_t eventFailures()const{return eventFails.load();}
private:
  static constexpr unsigned CAP=60,BATCH=5;
  struct Config {uint32_t magic;char url[256];char key[65];};
  Config config{},staged{};char ns[16]{},id[12]{},boot[17]{};bool ready=false,pendingReboot=false;
  ConnectivityService* network=nullptr;QueueHandle_t queue=nullptr,eventQueue=nullptr;TaskHandle_t task=nullptr;
  uint32_t seq=0;std::atomic<bool> automatic{false},force{false},inFlight{false};
  std::atomic<uint32_t> accepted{0},lost{0},unsynced{0},attempts{0},failures{0},pending{0},heapBefore{0},heapAfter{0},minHeap{0};std::atomic<int> lastHttp{0};
  std::atomic<uint32_t> ackEvent{0},discardedEvent{0},eventTries{0},eventFails{0};
  bool sendEvent(const CloudOtaEvent&);
  bool post(const String&,const char* expected);
  static void entry(void*);void run();bool send(const CloudSample*,unsigned);
  static bool validUrl(const char*);static bool validKey(const char*);
};
}
