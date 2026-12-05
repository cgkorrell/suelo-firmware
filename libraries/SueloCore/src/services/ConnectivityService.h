#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <time.h>

namespace suelo {
// All Wi-Fi and SNTP setup runs in a low-priority worker, never in the AWG loop.
class ConnectivityService {
public:
  struct Snapshot {
    bool configured, connected, clockValid, ntpSeen;
    int status, rssi;
    char ip[16];
    uint32_t attempts, disconnects, lastSyncMs;
  };
  bool begin(const char* device);
  bool reconnect();
  bool sync();
  void printWifi();
  void printTime();
  static bool utc(char* out, size_t length);
private:
  QueueHandle_t snapshots=nullptr;
  TaskHandle_t worker=nullptr;
  char deviceId[24]{};
  static void entry(void* arg);
  void run();
  Snapshot get();
};
}
