#pragma once
#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "ConnectivityService.h"
#include "OtaManifest.h"
namespace suelo {
class OtaPollService {
public:
  uint32_t stackFree() const {return worker?uint32_t(uxTaskGetStackHighWaterMark(worker)):0;}
  bool begin(const char* device,ConnectivityService& net);
  bool begin(const char* device,ConnectivityService& net,const char* version,uint32_t build);
  bool begin(const char* device,const char* version,uint32_t build,bool (*connected)(),bool (*clockSynced)());
  uint32_t completedChecks();
  uint32_t candidateBuild();
  int lastHttp();
  void enable(bool on){automatic.store(on);force.store(on);}
  bool check(){if(!worker)return false;force.store(true);return true;}
  void printStatus();
  uint8_t stateCode();
  bool enabled() const{return automatic.load();}
  bool newer(OtaManifest& out);
private:
  struct Snapshot {OtaManifest manifest;uint32_t attempts=0,failures=0,lastCheck=0;int http=0;bool valid=false,busy=false;};
  char id[16]{},url[192]{};uint32_t slot=0;
  const char* currentVersion="UNKNOWN"; uint32_t currentBuild=0;
  bool (*onlineFn)()=nullptr; bool (*clockFn)()=nullptr;
  bool start(const char* device,const char* version,uint32_t build);
  ConnectivityService* network=nullptr;QueueHandle_t snapshots=nullptr;TaskHandle_t worker=nullptr;
  std::atomic<bool> automatic{true},force{false};
  static void entry(void*);void run();
};
}
