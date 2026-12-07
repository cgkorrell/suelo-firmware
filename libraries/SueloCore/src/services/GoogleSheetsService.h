#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <atomic>
#include "ConnectivityService.h"
namespace suelo {
// Keep order in sync with cloud/Code.gs. NaN means unavailable, not zero.
struct CloudSample {char utc[25];uint32_t uptime;uint32_t seq;float values[23];};
class GoogleSheetsService {
public:
  bool begin(const char* device,ConnectivityService& net);
  bool configured() const{return ready;}
  bool stageUrl(const char*);bool stageKey(const char*);bool save();
  bool enable();void disable();bool enabled() const{return automatic.load();}
  bool enqueue(CloudSample sample,bool test=false);
  void printStatus();
private:
  static constexpr unsigned CAP=60,BATCH=5;
  struct Config {uint32_t magic;char url[256];char key[65];};
  Config config{},staged{};char ns[16]{},id[12]{},boot[17]{};bool ready=false,pendingReboot=false;
  ConnectivityService* network=nullptr;QueueHandle_t queue=nullptr;TaskHandle_t task=nullptr;
  uint32_t seq=0;std::atomic<bool> automatic{false},force{false},inFlight{false};
  std::atomic<uint32_t> accepted{0},lost{0},unsynced{0},attempts{0},failures{0},pending{0},heapBefore{0},heapAfter{0},minHeap{0};std::atomic<int> lastHttp{0};
  static void entry(void*);void run();bool send(const CloudSample*,unsigned);
  static bool validUrl(const char*);static bool validKey(const char*);
};
}
