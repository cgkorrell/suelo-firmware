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
 enum State { IDLE, WAITING, DOWNLOADING, VERIFIED, FAILED };
 bool begin();
 bool start(const OtaManifest& manifest);
 void permit(bool safe){safeAt.store(safe?millis():0);}
 bool allowed() const {uint32_t t=safeAt.load();return t&&uint32_t(millis()-t)<1000;}
 State state() const{return State(phase.load());}
 void status();
 bool activate();
 void clear(){if(state()==FAILED||state()==VERIFIED)phase.store(IDLE);}
private:
 OtaManifest candidate{}; TaskHandle_t task=nullptr;
 std::atomic<int> phase{IDLE},error{0};
 std::atomic<uint32_t> safeAt{0},written{0},before{0},after{0};
 const esp_partition_t* destination=nullptr;
 static void entry(void*);void run();
};
}
