#pragma once
#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
namespace suelo {
// Single filesystem owner. Only the controller submits jobs; no SD calls on CPU1.
class SdService {
public:
 enum Job : uint32_t { MOUNT=1, UNMOUNT, INFO, TEST, FILES, STRESS };
 bool begin(int cs,int clk,int mosi,int miso);
 bool available() const {return task!=nullptr;}
 bool busy() const {return working.load();}
 bool mounted() const {return mountedFlag.load();}
 bool request(Job job);
 void status(bool bootEnabled) const;
private:
 int csPin=-1,clkPin=-1,mosiPin=-1,misoPin=-1;
 TaskHandle_t task=nullptr;
 std::atomic<bool> working{false},mountedFlag{false};
 std::atomic<uint32_t> jobs{0},errors{0},elapsed{0},maxElapsed{0},heapBefore{0},heapAfter{0},capacityMiB{0},freeMiB{0},cardType{0};
 std::atomic<int> result{0};
 static void entry(void* arg);void run();
 int execute(Job job);
 std::atomic<uint32_t> mounts{0},unmounts{0},stressPassed{0},stackFree{0};
 int mount();int unmount();int info();int test();int files();
};
}
