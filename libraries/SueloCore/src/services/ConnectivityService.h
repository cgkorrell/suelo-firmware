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
  uint32_t stackFree() const {return worker?uint32_t(uxTaskGetStackHighWaterMark(worker)):0;}
  struct Snapshot {
    bool configured, connected, clockValid, ntpSeen;
    int status, rssi;
    char ip[16];
    uint32_t attempts, disconnects, lastSyncMs;
  };
  bool begin(const char* device);
  bool reconnect();
  bool sync();
  void printWifi(Print& out=Serial);
  bool stageSSID(const char* value);
  bool stagePassword(const char* value);
  bool saveCredentials();
  bool clearCredentials();
  void printTime(Print& out=Serial);
  bool connected(){return get().connected;}
  int32_t signalDbm(){auto s=get();return s.connected?s.rssi:INT32_MIN;}
  bool clockSynced(){auto s=get();return s.ntpSeen&&s.clockValid;}
  static bool utc(char* out, size_t length);
private:
  QueueHandle_t snapshots=nullptr;
  TaskHandle_t worker=nullptr;
  char deviceId[24]{};
  char ns[16]{}, ssid[33]{}, password[65]{}, stagedSSID[33]{}, stagedPassword[65]{};
  bool fromNvs=false, stagedSsidSet=false, stagedPasswordSet=false, pendingReboot=false;
  static void entry(void* arg);
  void run();
  Snapshot get();
};
}
