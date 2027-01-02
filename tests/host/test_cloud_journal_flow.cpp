// Deterministic worker-flow test: real Sheets worker + journal codec, in-memory SD/HTTP/task mocks.
// Deliberately does not model FreeRTOS races, TLS or card physics.
#include <Arduino.h>
#include <SD.h>
#include <atomic>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <cassert>
#include <regex>
#include <set>
#include <string>
#define private public
#include "services/GoogleSheetsService.h"
#undef private
#include "services/HttpsTransport.h"
using namespace suelo;
static bool connectedFlag=false,clockFlag=false,lease=false,loseAck=false,failPost=false;
static std::set<std::string> received;static unsigned duplicateCount=0,posts=0,sdTransactions=0;static std::string ack;
namespace suelo {
ConnectivityService::Snapshot ConnectivityService::get(){Snapshot s{};s.connected=connectedFlag;s.ntpSeen=clockFlag;s.clockValid=clockFlag;return s;}
bool ConnectivityService::utc(char* b,size_t n){if(!clockFlag)return false;snprintf(b,n,"2026-12-09T12:00:00Z");return true;}
int SdService::transact(int (*fn)(void*),void* ctx){assert(!lease&&!SD.mounted);++sdTransactions;if(SD.failMount)return -20;lease=true;SD.mounted=true;int result=fn(ctx);SD.mounted=false;lease=false;return result;}
bool HttpsTransport::tryAcquire(){if(lease)return false;lease=true;return true;}
void HttpsTransport::release(){assert(lease);lease=false;}
int HttpsTransport::request(const char*,const char* body,String& response,String& location,const char*,size_t){assert(lease&&!SD.mounted);if(body){++posts;if(failPost)return -1;std::string s(body);assert(s.find("\"v\":3")!=std::string::npos);static const std::regex re("(?:AWG1|PMON)-[0-9a-f]{16}-[1-9][0-9]*");unsigned n=0;std::string last;for(std::sregex_iterator it(s.begin(),s.end(),re),end;it!=end;++it){last=it->str();++n;if(!received.insert(last).second)++duplicateCount;}assert(n>0&&n<=5);ack="OK:"+last+":"+std::to_string(n);location="https://script.googleusercontent.com/macros/echo?test";return 302;}if(loseAck){loseAck=false;return -1;}response=ack.c_str();return 200;}
}
struct Stop{};static GoogleSheetsService* current=nullptr;static uint32_t endTime=0,nextSample=0;static unsigned samplesLeft=0;
static void tick(){if(samplesLeft&&fakeMillis>=nextSample){CloudSample s{};for(auto& v:s.values)v=NAN;s.values[0]=25;assert(current->enqueue(s));--samplesLeft;nextSample+=60000;}if(fakeMillis>=endTime)throw Stop{};}
static void runFor(GoogleSheetsService& s,uint32_t duration,unsigned samples=0){current=&s;endTime=fakeMillis+duration;nextSample=fakeMillis+250;samplesLeft=samples;tickHook=tick;try{s.run();}catch(const Stop&){}tickHook=nullptr;assert(!lease&&!SD.mounted);}
static void begin(GoogleSheetsService& s,ConnectivityService& net,SdService& sd,bool upload=true,const char* device="AWG1"){assert(s.begin(device,net,sd,true));s.ready=true;strcpy(s.config.url,"https://script.google.com/macros/s/test/exec");memset(s.config.key,'a',64);s.config.key[64]=0;s.setStorageEnabled(true);if(upload)assert(s.enable());}
static void cleanup(GoogleSheetsService& s){vQueueDelete(s.queue);vQueueDelete(s.eventQueue);s.queue=nullptr;s.eventQueue=nullptr;}
int main(){ConnectivityService net;SdService sd;
 // 16 samples exceed the 12-slot RAM queue, but survive a completely offline boot.
 GoogleSheetsService first;begin(first,net,sd);runFor(first,960000,16);assert(first.journalWritten==16&&first.lost==0&&uxQueueMessagesWaiting(first.queue)==0&&received.empty());assert(first.quiesce());first.resume();cleanup(first);
 // A full volatile queue still blocks ordinary reboot, but cannot block OTA.
 GoogleSheetsService otaBusy;begin(otaBusy,net,sd,false);
 CloudSample otaRow{};assert(otaBusy.enqueue(otaRow));
 assert(!otaBusy.quiesce());
 assert(otaBusy.quiesceForOta());
 assert(!otaBusy.enqueue(otaRow)); // OTA pause prevents new samples.
 otaBusy.resume();cleanup(otaBusy);
 // A busy worker is retried, never made into a permanent eligibility veto.
 GoogleSheetsService otaWorker;begin(otaWorker,net,sd,false);
 otaWorker.gate.store(1);assert(!otaWorker.quiesceForOta());
 otaWorker.gate.store(0);assert(otaWorker.quiesceForOta());
 otaWorker.resume();cleanup(otaWorker);
 // Reboot while offline, then reconnect. Lose the first server ACK after rows are stored.
 connectedFlag=true;clockFlag=true;loseAck=true;GoogleSheetsService second;begin(second,net,sd);runFor(second,120000);assert(received.size()==16&&duplicateCount==5&&second.journalAcked==16&&second.failures==1&&second.journalEmpty);assert(second.fallbackAcked==0&&second.lost==0);cleanup(second);
 // Sheets paused still collects durable measurements; subsequent restart replays them.
 GoogleSheetsService paused;begin(paused,net,sd,false);runFor(paused,180000,3);assert(paused.journalWritten==3&&received.size()==16&&paused.lost==0);cleanup(paused);
 GoogleSheetsService resumed;begin(resumed,net,sd);runFor(resumed,90000);assert(received.size()==19&&resumed.journalAcked==3&&resumed.journalEmpty);cleanup(resumed);
 // Media failure allows direct cloud fallback with an explicit fault and counter.
 SD.failMount=true;GoogleSheetsService fallback;begin(fallback,net,sd);runFor(fallback,90000,1);assert(fallback.storageFault&&fallback.fallbackAcked==1&&received.size()==20&&fallback.journalWritten==0);cleanup(fallback);
 SD.failMount=false;
 // Explicit application version must follow the new sample, not legacy shared constants.
 GoogleSheetsService identity;assert(identity.begin("AWG2",net,sd,true,"0.6.0",60001));identity.setStorageEnabled(true);CloudSample row{};assert(identity.enqueue(row));CloudSample queued{};assert(xQueuePeek(identity.queue,&queued,0)==pdPASS);assert(queued.build==60001&&!strcmp(queued.firmware,"0.6.0"));cleanup(identity);
 // SUP1 uses its own existing Wi-Fi/SNTP callbacks, not another worker.
 GoogleSheetsService supervisor;assert(supervisor.begin("SUP1",sd,true,"0.8.8",80801,[](){return connectedFlag;},[](){return clockFlag;}));
 supervisor.setStorageEnabled(true);assert(supervisor.enqueue(row));assert(xQueuePeek(supervisor.queue,&queued,0)==pdPASS);
 assert(!strncmp(queued.recordId,"SUP1-",5)&&queued.build==80801&&queued.timeQuality==1);cleanup(supervisor);
 // PMON: ten one-minute samples are durable using just two append mounts.
 connectedFlag=false;clockFlag=false;unsigned mountsBefore=sdTransactions;
 GoogleSheetsService batched;begin(batched,net,sd,true,"PMON");runFor(batched,600000,10);
 assert(batched.journalWritten==10&&batched.lost==0&&batched.pending==0&&sdTransactions-mountsBefore==2);cleanup(batched);
 // Reboot and replay the same IDs; lost ACK is safe because the receiver deduplicates.
 connectedFlag=true;clockFlag=true;loseAck=true;unsigned receivedBefore=received.size(),duplicatesBefore=duplicateCount;
 GoogleSheetsService powerReplay;begin(powerReplay,net,sd,true,"PMON");runFor(powerReplay,120000);
 assert(received.size()==receivedBefore+10&&duplicateCount==duplicatesBefore+5&&powerReplay.journalAcked==10&&powerReplay.journalEmpty);
 unsigned idleMounts=sdTransactions;runFor(powerReplay,120000);
 // run() is restarted only by this host harness, not on a live device; no idle reads needed.
 assert(sdTransactions==idleMounts);cleanup(powerReplay);
 puts("PASS cloud flow: offline journal beyond RAM capacity, reboot replay, lost ACK, Sheets pause, recovery, SD-failure fallback; real worker logic with synchronous mocks");
}
