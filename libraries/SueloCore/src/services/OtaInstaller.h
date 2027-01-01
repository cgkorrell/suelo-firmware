#pragma once
#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_ota_ops.h>
#include "OtaManifest.h"
namespace suelo {
// Worker owns download and flash handle; main loop owns actuator permission.
class OtaInstaller {
public:
  uint32_t stackFree() const {return task?uint32_t(uxTaskGetStackHighWaterMark(task)):0;}
 enum State { IDLE, WAITING, DOWNLOADING, VERIFIED, FAILED };
 bool begin();
 bool start(const OtaManifest& manifest);
 bool start(const OtaManifest& manifest,uint32_t currentBuild);
 // Explicit caller-owned OTA task: same verified download, no second worker.
 bool installOnce(const OtaManifest& manifest,uint32_t currentBuild);
 // Main loop grants once after confirming standby or acknowledged inhibit.
 void permit(bool safe){permission.store(safe); }
 bool allowed() const {return permission.load();}
 State state() const{return State(phase.load());}
 void status(Print& out=Serial);
 int lastError() const{return error.load();}
 uint32_t bytesWritten() const{return written.load();}
 bool activate();
 void clear(){if(state()==FAILED||state()==VERIFIED)phase.store(IDLE);}
private:
 OtaManifest candidate{}; TaskHandle_t task=nullptr;
 std::atomic<int> phase{IDLE},error{0};
 std::atomic<bool> permission{false};
 std::atomic<uint32_t> written{0},before{0},after{0};
 const esp_partition_t* destination=nullptr;
 static void entry(void*);void run();void download();
};
}
