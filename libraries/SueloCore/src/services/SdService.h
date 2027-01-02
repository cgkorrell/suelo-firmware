#pragma once
#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
namespace suelo {
// Single filesystem owner. Only the controller submits jobs; no SD calls on CPU1.
class SdService {
public:
 enum Job : uint32_t { MOUNT=1, UNMOUNT, INFO, TEST, FILES, STRESS, JOURNAL };
 bool begin(int cs,int clk,int mosi,int miso,bool retryWithoutMqtt=false);
 bool available() const {return task!=nullptr;}
 bool busy() const {return working.load();}
 bool healthy() const {return jobs.load()!=0&&result.load()==0;}
 uint32_t successfulJobs() const {const auto e=errors.load(),j=jobs.load();return j>=e?j-e:0;}
 uint32_t failedJobs() const {return errors.load();}
 bool mounted() const {return mountedFlag.load();}
 bool request(Job job);
 // Synchronous only for the background cloud worker; callback executes on SD worker.
 // -10 means busy/lease contention, not a media error.
 int transact(int (*operation)(void*),void* context);
 void status(bool bootEnabled,Print& out=Serial) const;
private:
 int csPin=-1,clkPin=-1,mosiPin=-1,misoPin=-1;
 bool retryExclusive=false;
 std::atomic<bool> exclusiveMount{false};
 TaskHandle_t task=nullptr;
 std::atomic<bool> working{false},mountedFlag{false};
 std::atomic<uint32_t> jobs{0},errors{0},elapsed{0},maxElapsed{0},heapBefore{0},heapAfter{0},capacityMiB{0},freeMiB{0},cardType{0};
 std::atomic<int> result{0};
 std::atomic<uint32_t> lockMs{0},maxLockMs{0},fsMs{0},maxFsMs{0};
 std::atomic<int> lastMountError{0}; // 0=OK, -20=SD.begin failed, -32=no card type
 std::atomic<uint32_t> mountInternalBefore{0},mountInternalAfter{0},mountLargestBefore{0},mountLargestAfter{0};
 static void entry(void* arg);void run();
 int execute(Job job);
 int (*journalOperation)(void*)=nullptr; void* journalContext=nullptr;
 std::atomic<int> journalResult{0};std::atomic<bool> journalComplete{false};
 std::atomic<uint32_t> mounts{0},unmounts{0},stressPassed{0},stackFree{0};
 int mount(bool query=true);int unmount();int info();int test();int files();
};
}
