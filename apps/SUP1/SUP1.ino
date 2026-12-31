/* SUELO SUP1(r2) | site supervisor
 * ESP32 Dev Module, Arduino-ESP32 3.3.x; PubSubClient 2.8
 * GPIO25/26 active HIGH reset relays. GPIO21 earth fan PWM.
 * Local AWG start/stop requests only; reset is not an emergency stop.
 */
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <driver/gpio.h>
#include <esp_timer.h>
#include <esp_random.h>
#include <esp_system.h>
#include <time.h>
#include <atomic>
#include "SupVersion.h"
#include "SupCommandPolicy.h"
#include "SupOtaPolicy.h"
#include <SueloCore.h>
#include "SupHealth.h"
#include "SupSite.h"
supsite::Site site;
#include <services/AwgLanService.h>
suelo::AwgLanService hmiLan;
#include <esp_heap_caps.h>
#include <services/OtaPollService.h>
#include <services/OtaInstaller.h>
#include <services/HttpsTransport.h>
#include <esp_ota_ops.h>

suelo::OtaPollService otaPoll;
suelo::OtaInstaller otaInstaller;
bool otaReady=false, otaStorageOK=true, otaInstalling=false;
bool otaPollStarted=false, otaInstallerStarted=false;
bool otaBootPending=false, otaLatched=false, otaRequested=false;
uint32_t otaTarget=0, otaRequestAt=0;
bool otaCheckPending=false, mqttTlsOwned=false;
constexpr uint32_t OTA_REQUEST_MS=90000;

constexpr gpio_num_t PINS[] = {GPIO_NUM_25, GPIO_NUM_26};
constexpr gpio_num_t FB[] = {GPIO_NUM_32, GPIO_NUM_33};
constexpr bool FB_NC[] = {true, true}; // Both channels use NC feedback
constexpr uint32_t SETTLE_MS=50, DEBOUNCE_MS=5;
bool releasing=false, cycleBad=false;
bool rawClosed[2]={false,false}, stableClosed[2]={false,false};
uint32_t rawAt[2]={0,0}, releaseAt=0, closedAt=0;
int32_t closeLatency[2]={-1,-1}, openLatency[2]={-1,-1}, closedDuration[2]={-1,-1};
uint32_t passed[2]={0,0}, failed[2]={0,0};
constexpr const char* TARGETS[] = {"AWG1", "AWG2"};
constexpr int ACTIVE = 1, INACTIVE = 0; // HIGH trigger; invert only with verified inactive hardware bias
constexpr uint32_t PULSE_MS = 1000, COOLDOWN_MS = 30000;
constexpr uint32_t STATUS_MS = 15000;
constexpr char TOPIC_CMD[] = "suelo/rancho/sup1/cmd";
constexpr char TOPIC_STATUS[] = "suelo/rancho/sup1/status";
constexpr char TOPIC_EVENT[] = "suelo/rancho/sup1/event";
constexpr char TOPIC_DIAG[] = "suelo/rancho/sup1/diag";
constexpr char TOPIC_RESPONSE[] = "suelo/rancho/sup1/response";
constexpr char TOPIC_AVAIL[] = "suelo/rancho/sup1/availability";
constexpr uint32_t CONFIG_MAGIC = 0x53555031;
struct Config {
  uint32_t magic;
  char ssid[33], wifiPass[65], host[128], user[96], mqttPass[128];
};
Config cfg{}, staged{};
// Separate NVS record preserves the existing credential layout.
struct Policy { uint32_t magic=0x53555033; uint32_t mask=0; uint32_t counts[2]={0,0}; uint32_t failures[2]={0,0}; uint32_t fault=0; uint32_t inFlight=0; char reason[120]={}; };
Policy policy;
bool storageOK=true; // Lifetime reset counters only; not a reset permission.
constexpr uint32_t STARTUP_MS=30000;
uint32_t bootAt=0;

Preferences prefs;
WiFiClientSecure tls;
PubSubClient mqtt(tls);
esp_timer_handle_t pulseTimer = nullptr;
std::atomic<bool> pulseDone{false};
int pulseChannel = -1;
int64_t pulseStartUs = 0;
uint32_t lastPulseEnd = 0;
bool hasPulsed = false;
bool configDirty = false, hardwareOK = false, mqttReady = false;
bool wifiWasUp = false, statusDirty = true, statusAttempted = false;
uint32_t lastWiFiTry = 0, lastMqttTry = 0, lastStatusTry = 0, lastStatus = 0;
bool wifiAttempted = false, mqttAttempted = false;
uint32_t resetCount[2] = {0,0}, remoteRejected = 0, wifiAttempts = 0, mqttAttempts = 0;
char pending[320] = {}, clientId[48] = {};
bool maintenance=false, rebootPending=false, commandFromMqtt=false;
uint32_t wifiDrops=0, mqttDrops=0;
bool commandPending = false, malformedPending = false;
char lastEvent[160] = "BOOT: outputs inactive";
bool eventPending = false;
char line[320]; size_t lineLen = 0; bool lineOverflow = false;
suphealth::Monitor health;
bool healthStorageOK=true;
uint32_t contactFaults[2]={0,0}; // session occurrence counts, not lifetime
uint32_t otaHeapStart=0,otaHeapMin=0,otaLargestMin=0;
// Bounded, ordered command replies. The callback never publishes or toggles GPIO.
class CommandOutput : public Print {
  static constexpr uint8_t CHUNKS=48;
  static constexpr size_t BYTES=192;
  struct Chunk {char text[BYTES];bool diagnostic;};
  Chunk replies[CHUNKS]{};
  char current[BYTES]{};
  uint8_t head=0,tail=0,count=0;
  size_t used=0;
  bool capturing=false,diagnostic=false;
  uint32_t dropped=0;
  void queuePart(){
    if(!used)return;
    current[used]=0;
    if(count<CHUNKS){
      memcpy(replies[tail].text,current,used+1);
      replies[tail].diagnostic=diagnostic;
      tail=uint8_t((tail+1)%CHUNKS);++count;
    }else ++dropped;
    used=0;current[0]=0;
  }
  void captureByte(uint8_t c){
    if(used>=BYTES-1)queuePart();
    current[used++]=char(c);
    if(c=='\n')queuePart();
  }
public:
  size_t write(uint8_t c)override{
    Serial.write(c);
    if(capturing)captureByte(c);
    return 1;
  }
  size_t write(const uint8_t* data,size_t n)override{
    Serial.write(data,n);
    if(capturing)for(size_t i=0;i<n;i++)captureByte(data[i]);
    return n;
  }
  void start(bool diag){finish();capturing=true;diagnostic=diag;}
  void finish(){queuePart();capturing=false;}
  void discard(){head=tail=count=0;used=0;capturing=false;}
  uint32_t lost()const{return dropped;}
  uint8_t pendingCount()const{return count;}
  void send(){
    if(pulseChannel>=0||!mqttReady||!mqtt.connected())return;
    for(unsigned i=0;i<4&&count;i++){
      const Chunk& next=replies[head];
      if(!mqtt.publish(next.diagnostic?TOPIC_DIAG:TOPIC_RESPONSE,next.text,false))break;
      head=uint8_t((head+1)%CHUNKS);--count;
    }
  }
};
CommandOutput console;

// Print implementation shared by the retained MQTT status and USB "status".
class StatusBuffer : public Print {
public:
  char text[1400]{};
  size_t used=0;
  size_t write(uint8_t c)override{
    if(used<sizeof(text)-1){text[used++]=char(c);text[used]=0;}
    return 1;
  }
};

const char* healthLabel(int i){return !health.t[i].configured?"UNCONFIGURED":!health.fresh(i,millis())?"STALE":suphealth::stateName(health.t[i].state);}

uint32_t largestInternal(){return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);}
void memoryReport(){
  const auto* slot=esp_ota_get_running_partition();uint32_t app=ESP.getSketchSize();
  char out[420];snprintf(out,sizeof out,"DEVICE=SUP1 VERSION=%s BUILD=%u MEM heap=%u min_heap=%u largest_internal=%lu internal_free=%u psram_total=%u psram_free=%u app_bytes=%lu slot_bytes=%lu app_util_pct_x10=%lu ota_heap_start=%lu ota_heap_min_sample=%lu ota_largest_min_sample=%lu",VERSION,BUILD,ESP.getFreeHeap(),ESP.getMinFreeHeap(),(unsigned long)largestInternal(),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),ESP.getPsramSize(),ESP.getFreePsram(),(unsigned long)app,(unsigned long)(slot?slot->size:0),(unsigned long)(slot&&slot->size?uint64_t(app)*1000/slot->size:0),(unsigned long)otaHeapStart,(unsigned long)otaHeapMin,(unsigned long)otaLargestMin);
  console.println(out);
}
void sampleOtaHeap(){if(!otaHeapStart)return;uint32_t h=ESP.getFreeHeap(),l=largestInternal();if(h<otaHeapMin)otaHeapMin=h;if(l<otaLargestMin)otaLargestMin=l;}


bool otaBlocked(){return supota::resetBlocked(otaInstalling,otaBootPending,otaLatched,otaStorageOK);}
bool feedbackActive(int ch) { return gpio_get_level(FB[ch]) == (FB_NC[ch] ? 1 : 0); }
const char* feedbackMode(int ch) { return FB_NC[ch] ? "NC" : "NO"; }
bool savePolicy() {
  if(!prefs.begin("sup1",false)) { storageOK=false; return false; }
  size_t n=prefs.putBytes("policy",&policy,sizeof(policy)); prefs.end();
  storageOK=n==sizeof(policy);
  return storageOK;
}
bool elapsed(uint32_t start, uint32_t interval) { return uint32_t(millis()-start) >= interval; }
bool clockValid() { return time(nullptr) >= 1767225600; } // 2026-01-01 UTC; used for telemetry and authenticated OTA
bool wifiConfigured() { return cfg.ssid[0] != '\0'; }
bool brokerConfigured() { return cfg.host[0] && cfg.user[0] && cfg.mqttPass[0]; }
void outputsOff() { for (auto p : PINS) gpio_set_level(p, INACTIVE); }
void pulseExpired(void*) { outputsOff(); pulseDone.store(true); }
void event(const char* msg) {
  snprintf(lastEvent,sizeof(lastEvent),"%s",msg); console.println(lastEvent);
  eventPending=true; statusDirty=true;
}
void rejectRemote(const char* reason) {
  remoteRejected++; char msg[100]; snprintf(msg,sizeof(msg),"REMOTE_REJECT reason=%s",reason); event(msg);
}
// A contact fault aborts an active pulse, but is never a persistent lockout.
void reportFeedbackFault(const char* reason, int ch) {
  if(pulseChannel>=0) { cycleBad=true; outputsOff(); pulseDone.store(true); }
  contactFaults[ch]++;
  char msg[128]; snprintf(msg,sizeof(msg),"CONTACT_FAULT target=%s reason=%s",TARGETS[ch],reason); event(msg);
}
bool contactsResting() {
  return !rawClosed[0]&&!rawClosed[1]&&!stableClosed[0]&&!stableClosed[1]&&!feedbackActive(0)&&!feedbackActive(1);
}
void sampleFeedback() {
  uint32_t now=millis();
  for(int i=0;i<2;i++) {
    bool raw=feedbackActive(i);
    if(raw!=rawClosed[i]) { rawClosed[i]=raw; rawAt[i]=now; }
    if(raw!=stableClosed[i] && elapsed(rawAt[i],DEBOUNCE_MS)) {
      stableClosed[i]=raw;
      console.printf("[SUP1] %s CONTACT %s\n",TARGETS[i],raw?"ACTUATED":"RESTING");
      statusDirty=true;
      if(i!=pulseChannel) {
        if(raw) reportFeedbackFault("unexpected_actuation",i);
        else { char msg[80]; snprintf(msg,sizeof(msg),"CONTACT_RESTORED target=%s",TARGETS[i]); event(msg); }
      }
      if(i==pulseChannel && !releasing && raw && closeLatency[i]<0) {
        closeLatency[i]=int32_t((esp_timer_get_time()-pulseStartUs)/1000); closedAt=now;
        console.printf("[SUP1] %s close_latency_ms=%ld\n",TARGETS[i],(long)closeLatency[i]);
      }
      if(i==pulseChannel && releasing && !raw && closeLatency[i]>=0) {
        openLatency[i]=int32_t(now-releaseAt); closedDuration[i]=int32_t(now-closedAt);
        console.printf("[SUP1] %s open_latency_ms=%ld closed_ms=%ld\n",TARGETS[i],(long)openLatency[i],(long)closedDuration[i]);
      }
    }
  }
}
void finishPulse() {
  if(pulseChannel<0) { sampleFeedback(); return; }
  int ch=pulseChannel;
  if(!releasing && (pulseDone.load() || esp_timer_get_time()-pulseStartUs>=int64_t(PULSE_MS)*1000)) {
    outputsOff(); esp_timer_stop(pulseTimer); releasing=true; releaseAt=millis();
    console.printf("[SUP1] %s OUTPUT OFF\n",TARGETS[ch]);
  }
  sampleFeedback();
  if(!releasing) {
    if(esp_timer_get_time()-pulseStartUs>=int64_t(SETTLE_MS)*1000 && !stableClosed[ch]) reportFeedbackFault("failed_to_actuate_or_hold",ch);
    return;
  }
  if(!elapsed(releaseAt,SETTLE_MS)) return;
  if(stableClosed[ch] || rawClosed[ch]) reportFeedbackFault("failed_to_return_to_rest",ch);
  else if((closeLatency[ch]<0 || openLatency[ch]<0) && !cycleBad) reportFeedbackFault("missing_transition",ch);
  pulseChannel=-1; releasing=false; lastPulseEnd=millis(); hasPulsed=true;
  resetCount[ch]++;
  if(cycleBad) { failed[ch]++; policy.failures[ch]++; } else passed[ch]++;
  policy.counts[ch]++;
  if(storageOK && !savePolicy()) console.println("RESET_COUNTER_STORAGE_ERROR");
  health.afterPulse(ch,!cycleBad,millis());
  char msg[150]; snprintf(msg,sizeof(msg),"[SUP1] RESET_PULSE_COMPLETE target=%s result=%s close_ms=%ld open_ms=%ld target_boot=%s",TARGETS[ch],cycleBad?"FAIL":"PASS",(long)closeLatency[ch],(long)openLatency[ch],suphealth::resultName(health.t[ch].result)); event(msg);
}
const char* pulseBlocker() {
  return suphealth::resetBlocker(hardwareOK,otaBlocked(),rebootPending,
    pulseChannel>=0,contactsResting(),hasPulsed&&!elapsed(lastPulseEnd,COOLDOWN_MS));
}
bool startPulse(int ch, const char* source) {
  if (ch<0 || ch>1) return false;
  if (const char* why=pulseBlocker()) { console.printf("RESET_REJECT reason=%s\n",why); return false; }
  statusDirty=true; outputsOff();
  health.beforePulse(ch,millis());
  pulseDone.store(false); pulseChannel=ch;
  releasing=false; cycleBad=false; closeLatency[ch]=openLatency[ch]=closedDuration[ch]=-1;
  pulseStartUs=esp_timer_get_time();
  if (gpio_set_level(PINS[ch],ACTIVE)!=ESP_OK || esp_timer_start_once(pulseTimer,uint64_t(PULSE_MS)*1000)!=ESP_OK) {
    outputsOff(); pulseChannel=-1; hardwareOK=false; statusDirty=true;
    health.afterPulse(ch,false,millis()); event("RESET_ERROR timer_or_gpio; outputs released; service required"); return false;
  }
  char msg[100]; snprintf(msg,sizeof(msg),"RESET_PULSE_BEGIN target=%s source=%s duration_ms=%lu",TARGETS[ch],source,(unsigned long)PULSE_MS); event(msg);
  return true;
}
bool otaOnline(){return WiFi.status()==WL_CONNECTED;}
// SUP1 owns Wi-Fi and SNTP; the shared poller must not start another Wi-Fi worker.
bool otaClock(){return clockValid();}
bool otaSafe(){
  return supota::safe({hardwareOK,otaStorageOK,pulseChannel>=0,
    contactsResting(),!configDirty,maintenance,rebootPending,elapsed(bootAt,STARTUP_MS)});
}
bool otaSaveTarget(uint32_t target){
  Preferences p;bool ok=p.begin("ota_SUP1",false);
  if(ok){ok=p.putUInt("target",target)==sizeof(uint32_t);p.end();}
  if(ok)otaTarget=target;else otaStorageOK=false;
  return ok;
}
void otaRestore(){
  Preferences p;
  if(!p.begin("ota_SUP1",false)){otaStorageOK=false;return;}
  otaTarget=p.getUInt("target",0);p.end();
  if(otaTarget){otaBootPending=otaTarget==BUILD;otaLatched=!otaBootPending;}
  if(otaLatched)event("OTA_INTERRUPTED; local ota acknowledge required");
  if(otaBootPending)event("OTA_BOOT_PENDING; outputs disabled until health check");
}
const char* otaState(){
  if(!otaStorageOK)return "STORAGE_FAULT";
  if(otaLatched)return "FAILED_LATCHED";
  if(otaBootPending)return "BOOT_PENDING";
  if(otaInstalling)return "INSTALLING";
  if(otaCheckPending)return "CHECK_REQUESTED";
  return otaReady?"IDLE":"UNAVAILABLE";
}
void otaFields(char* out,size_t cap){
  const auto* running=esp_ota_get_running_partition();const auto* next=esp_ota_get_next_update_partition(nullptr);
  esp_ota_img_states_t imageState=ESP_OTA_IMG_UNDEFINED;
  esp_err_t stateResult=running?esp_ota_get_state_partition(running,&imageState):ESP_ERR_INVALID_STATE;
  snprintf(out,cap,"ota_state=%s ota_auto=%d ota_poll=%d ota_manifest_state=%u ota_candidate=%lu ota_http=%d ota_target=%lu ota_phase=%d ota_error=%d ota_bytes=%lu ota_running=%s ota_next=%s ota_slot=%lu ota_image_state=%d ota_flash=%lu",otaState(),0,otaPoll.enabled(),unsigned(otaPoll.stateCode()),(unsigned long)otaPoll.candidateBuild(),otaPoll.lastHttp(),(unsigned long)otaTarget,int(otaInstaller.state()),otaInstaller.lastError(),(unsigned long)otaInstaller.bytesWritten(),running?running->label:"NONE",next?next->label:"NONE",(unsigned long)(next?next->size:0),stateResult==ESP_OK?int(imageState):-1,(unsigned long)ESP.getFlashChipSize());
}
void otaStatus(){
  char fields[400];otaFields(fields,sizeof fields);
  char msg[500];snprintf(msg,sizeof msg,"DEVICE=SUP1 VERSION=%s BUILD=%u %s",VERSION,BUILD,fields);
  console.println(msg);
  if(otaPollStarted)otaPoll.printStatus(console);
  else console.printf("OTA state=NOT_CHECKED polling=0 current=%s build=%u workers_deferred=1\n",VERSION,BUILD);
  otaInstaller.status(console);
}
void otaFail(const char* why){
  sampleOtaHeap();otaInstaller.permit(false);otaInstalling=false;otaLatched=true;otaRequested=false;
  outputsOff();statusDirty=true;
  otaPoll.enable(false);char msg[150];snprintf(msg,sizeof msg,"OTA_FAILED reason=%s error=%d; ota acknowledge required",why,otaInstaller.lastError());event(msg);
}
void otaStart(const suelo::OtaManifest& m){
  if(!otaSafe()||otaBlocked()||!otaReady||otaInstaller.state()!=suelo::OtaInstaller::IDLE||!otaOnline()||!otaClock()||strcmp(m.target,"SUP1")||m.build<=BUILD){event("OTA_REJECT interlock or invalid candidate");return;}
  if(!otaInstallerStarted&&!(otaInstallerStarted=otaInstaller.begin())){event("OTA_REJECT installer worker allocation failed");return;}
  // Persist OTA intent before writing inactive slot.
  statusDirty=true;outputsOff();
  otaHeapStart=otaHeapMin=ESP.getFreeHeap();otaLargestMin=largestInternal();
  if(!otaSaveTarget(m.build)){otaFail("journal_write");return;}
  otaInstalling=true;otaPoll.enable(false);otaInstaller.permit(true);
  if(!otaInstaller.start(m,BUILD)){otaFail("start");return;}
  char msg[120];snprintf(msg,sizeof msg,"OTA_DOWNLOAD_BEGIN target=SUP1 build=%lu; reset outputs inhibited",(unsigned long)m.build);event(msg);
}
void serviceOta(){
  if(otaBootPending){
    if(otaReady&&otaSafe()&&otaOnline()&&otaClock()&&mqttReady&&mqtt.connected()){
      const auto* running=esp_ota_get_running_partition();esp_ota_img_states_t st;
      if(running&&esp_ota_get_state_partition(running,&st)==ESP_OK&&st==ESP_OTA_IMG_PENDING_VERIFY){
        if(esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK){otaBootPending=false;otaFail("boot_confirm");return;}
      }
      if(!otaSaveTarget(0)){otaBootPending=false;otaFail("boot_journal_clear");return;}
      otaBootPending=false;event("OTA_BOOT_PASS; startup checks passed");
    }
    return;
  }
  if(otaInstalling){
    sampleOtaHeap();outputsOff();
    if(!otaSafe()||!otaOnline())otaInstaller.permit(false);
    auto state=otaInstaller.state();
    if(state==suelo::OtaInstaller::FAILED){otaFail("download_or_verify");return;}
    if(state==suelo::OtaInstaller::VERIFIED){
      if(!otaSafe()||!otaInstaller.allowed()||!otaInstaller.activate()){otaFail("activation");return;}
      event("OTA_VERIFY_PASS; OTA_RESTART");
      memoryReport();
      if(mqttReady&&mqtt.connected()){mqtt.publish(TOPIC_EVENT,lastEvent,false);mqtt.publish(TOPIC_AVAIL,"offline",true);mqtt.disconnect();tls.stop();}
      Serial.flush();ESP.restart();
    }
    return;
  }
  if(otaBlocked()||!otaReady)return;
  suelo::OtaManifest m;
  if(otaCheckPending){
    if(elapsed(otaRequestAt,OTA_REQUEST_MS)){otaPoll.cancelOnce();otaRequested=false;otaCheckPending=false;event("OTA_CHECK_TIMEOUT");return;}
    if(otaPoll.oncePending())return;
    bool install=otaRequested;otaRequested=false;otaCheckPending=false;
    if(otaPoll.newer(m)){if(install)otaStart(m);else event("OTA_UPDATE_AVAILABLE");}
    else event(otaPoll.stateCode()==5?"OTA_CHECK_FAILED":"OTA_NO_NEWER_BUILD");
  }
}
bool otaCommand(const String& s){
  if(!s.startsWith("ota "))return false;
  if(s=="ota status"){otaStatus();return true;}
  if(s=="ota check"||s=="ota update"){
    if(!otaReady||otaBlocked()||otaCheckPending||!otaOnline()||!otaClock()){event("OTA_REJECT unavailable, busy or fault latched");return true;}
    if(s=="ota update"&&!otaSafe()){event("OTA_REJECT interlock");return true;}
    if(!otaPollStarted&&!(otaPollStarted=otaPoll.begin("SUP1",VERSION,BUILD,otaOnline,otaClock))){event("OTA_CHECK_REJECT poll worker allocation failed");return true;}
    if(!otaPoll.requestOnce()){event("OTA_CHECK_REJECT unavailable");return true;}
    otaCheckPending=true;otaRequested=s=="ota update";otaRequestAt=millis();site.pauseCloud(true);
    event(s=="ota update"?"OTA_UPDATE_REQUESTED":"OTA_CHECK_REQUESTED");return true;
  }
  if(otaInstalling||otaBootPending||otaRequested){console.println("OTA_REJECT busy");return true;}
  if(s=="ota acknowledge"){
    if(!otaLatched||!otaSafe()){console.println("OTA_ACK_REJECT");return true;}
    if(!otaSaveTarget(0)){console.println("OTA_ACK storage failure");return true;}
    otaInstaller.clear();otaLatched=false;event("OTA_ACK");return true;
  }
  console.println("Unknown OTA command");return true;
}
void healthReport(){
  uint32_t now=millis();for(int i=0;i<2;i++){auto& t=health.t[i];char out[420];snprintf(out,sizeof out,"DEVICE=SUP1 VERSION=%s BUILD=%u HEALTH target=%s configured=%d storage_ok=%d ip=%s fresh=%d age_ms=%lu state=%s boot=%s uptime_s=%lu accepted=%lu rejected=%lu target_boot=%s",VERSION,BUILD,TARGETS[i],t.configured,healthStorageOK,t.configured?t.ip.toString().c_str():"NONE",health.fresh(i,now),(unsigned long)(t.seen?uint32_t(now-t.received):UINT32_MAX),suphealth::stateName(t.state),t.boot[0]?t.boot:"NONE",(unsigned long)t.uptime,(unsigned long)t.accepted,(unsigned long)t.rejected,suphealth::resultName(t.result));
    console.println(out);}
}
bool healthCommand(const String& s){
  if(s=="health status"){healthReport();return true;}
  if(!s.startsWith("health "))return false;
  if(pulseChannel>=0||otaBlocked()||otaRequested||rebootPending){console.println("HEALTH_REJECT reset/OTA/reboot busy");return true;}
  if(s=="health clear awg1"||s=="health clear awg2"){console.println(health.clear(s.endsWith("1")?0:1)?"HEALTH cleared":"HEALTH clear failed");return true;}
  char id[8],ip[40],key[65],extra;if(sscanf(s.c_str(),"health %7s %39s %64s %c",id,ip,key,&extra)==3&&(!strcmp(id,"awg1")||!strcmp(id,"awg2"))){console.println(health.configure(!strcmp(id,"awg1")?0:1,ip,key)?"HEALTH saved; key hidden":"HEALTH_REJECT invalid IP/key or storage failure");return true;}
  console.println("HEALTH commands: health awg1 IP KEY | health awg2 IP KEY | health clear awg1/awg2 | health status");return true;
}
void serviceHealth(){
  uint32_t now=millis();if(otaBlocked()||otaRequested)return;health.service(now);now=millis();
  for(int i=0;i<2;i++){auto& t=health.t[i];if(t.result!=suphealth::BootResult::PENDING)continue;bool after=health.fresh(i,now)&&t.accepted!=t.verifyAccepted;auto r=suphealth::bootResult(true,true,after,strcmp(t.before,t.boot)!=0,elapsed(t.verifyAt,suphealth::VERIFY_MS));if(r!=t.result){t.result=r;char msg[100];snprintf(msg,sizeof msg,"TARGET_BOOT target=%s result=%s",TARGETS[i],suphealth::resultName(r));event(msg);}}
  static const char* previous[2]={nullptr,nullptr};for(int i=0;i<2;i++){const char* state=healthLabel(i);if(!previous[i]||strcmp(previous[i],state)){previous[i]=state;statusDirty=true;}}
}
void printStatus() {
  char utc[32]="UNSYNCED"; if(clockValid()) { time_t now=time(nullptr); struct tm t; gmtime_r(&now,&t); strftime(utc,sizeof(utc),"%FT%TZ",&t); }
  console.println("===== SUP1 DIAGNOSTICS BEGIN =====");
  console.printf("DEVICE=SUP1 VERSION=%s BUILD=%u RESET=%d UPTIME_MS=%lu\n",VERSION,BUILD,int(esp_reset_reason()),(unsigned long)(esp_timer_get_time()/1000));
  console.printf("RELAY awg1_gpio=25 awg2_gpio=26 active=%d hardware_ok=%d active_target=%s pulse_ms=%lu cooldown_ms=%lu\n",ACTIVE,hardwareOK,pulseChannel<0?"NONE":TARGETS[pulseChannel],(unsigned long)PULSE_MS,(unsigned long)COOLDOWN_MS);
  console.printf("FEEDBACK contacts_resting=%d contact_faults1=%lu contact_faults2=%lu settle_ms=%lu debounce_ms=%lu\n",contactsResting(),(unsigned long)contactFaults[0],(unsigned long)contactFaults[1],(unsigned long)SETTLE_MS,(unsigned long)DEBOUNCE_MS);
  for(int i=0;i<2;i++) console.printf("CONTACT target=%s gpio=%d mode=%s level=%d commanded=%s raw=%s stable=%s passed=%lu failed=%lu close_ms=%ld open_ms=%ld closed_ms=%ld\n",TARGETS[i],int(FB[i]),feedbackMode(i),gpio_get_level(FB[i]),pulseChannel==i&&!releasing?"ON":"OFF",feedbackActive(i)?"ACTUATED":"RESTING",stableClosed[i]?"ACTUATED":"RESTING",(unsigned long)passed[i],(unsigned long)failed[i],(long)closeLatency[i],(long)openLatency[i],(long)closedDuration[i]);
  console.printf("RESET_COUNT AWG1=%lu AWG2=%lu remote_rejected=%lu\n",(unsigned long)resetCount[0],(unsigned long)resetCount[1],(unsigned long)remoteRejected);
  console.printf("WIFI configured=%d connected=%d IP=%s RSSI=%d attempts=%lu\n",wifiConfigured(),WiFi.status()==WL_CONNECTED,WiFi.localIP().toString().c_str(),WiFi.status()==WL_CONNECTED?WiFi.RSSI():0,(unsigned long)wifiAttempts);
  console.printf("TIME UTC=%s valid=%d\n",utc,clockValid());
  console.printf("MQTT configured=%d connected=%d state=%d attempts=%lu topic=%s reply_dropped=%lu reply_queued=%u\n",brokerConfigured(),mqttReady,mqtt.state(),(unsigned long)mqttAttempts,TOPIC_CMD,(unsigned long)console.lost(),unsigned(console.pendingCount()));
  console.printf("RESET_HISTORY storage_ok=%d lifetime_awg1=%lu lifetime_awg2=%lu lifetime_fail1=%lu lifetime_fail2=%lu\n",storageOK,(unsigned long)policy.counts[0],(unsigned long)policy.counts[1],(unsigned long)policy.failures[0],(unsigned long)policy.failures[1]);
  console.printf("CONFIG staged_changes=%d; credentials not displayed\n",configDirty);
  console.printf("MEM heap=%u min_heap=%u\n",ESP.getFreeHeap(),ESP.getMinFreeHeap());
  console.printf("MAINTENANCE enabled=%d wifi_drops=%lu mqtt_drops=%lu\n",maintenance,(unsigned long)wifiDrops,(unsigned long)mqttDrops);
  memoryReport();healthReport();otaStatus();site.diagnostics(console);
  console.printf("LAST_EVENT %s\n",lastEvent); console.println("===== SUP1 DIAGNOSTICS END =====");
}
void printOperational(Print& out){
  const char* reason=pulseBlocker();
  out.printf("SUP1 | Firmware %s (build %u)\n",VERSION,BUILD);
  out.printf("SUPERVISOR\nReset readiness: %s\n",reason?reason:"READY");
  for(int i=0;i<2;i++) out.printf("Relay %s: %s | Reboot: %s\n",TARGETS[i],pulseChannel==i&&!releasing?"ACTIVE":feedbackActive(i)||stableClosed[i]?"ABNORMAL":"RESTING",suphealth::resultName(health.t[i].result));
  out.printf("Lifetime hardware resets: AWG1 %lu | AWG2 %lu\n",
     (unsigned long)policy.counts[0],(unsigned long)policy.counts[1]);
  site.operational(out,health);
  out.printf("CONNECTIONS\nAWG1: %s | AWG2: %s | MQTT: %s\n",
     healthLabel(0),healthLabel(1),mqttReady&&mqtt.connected()?"ONLINE":"OFFLINE");
  out.printf("LAST EVENT\n%s\n",lastEvent);
}

void help() {
  console.println("Commands: help | version | status | diag | reset awg1 | reset awg2");
  console.println("wifi ssid VALUE | wifi password VALUE | mqtt host VALUE | mqtt user VALUE | mqtt password VALUE");
  console.println("config save | config cancel | config clear | reboot | maintenance on | maintenance off");
  console.println("lan peer IP KEY | lan clear | lan status (HMI connection)");
  console.println("ota status | ota check | ota update | ota acknowledge");
  console.println("Config applies on reboot. Reset feedback recovers automatically.");
  console.println("health awg1/awg2 IP KEY | health clear awg1/awg2 | health status | memory");
  console.println("fan auto/on/off/status | fan duty 0/50..100 | sensors status/inventory | sd on/off/status");
  console.println("shelly status | shelly awg1/awg2 on/off | shelly logging on/off (receiver v6)");
  console.println("sheets status | url URL | key KEY | save | on | off | sync status | sync now");
  console.println("pmon peer IP KEY | pmon status (read-only power telemetry)");
  console.println("schedule off/0/1/2/auto/status | schedule limits MIN_C MIN_RH SOC1 SOC2 SOLAR1_W SOLAR2_W | schedule sim SOC SOLAR_W LOAD_W | schedule sim off");
  console.println("MQTT topic suelo/rancho/sup1/cmd: same commands as USB, no tokens; replies /response, diagnostics /diag. Never retain commands.");
}
bool stageValue(const String& s,const char* prefix,char* dest,size_t cap,bool allowEmpty) {
  if(!s.startsWith(prefix)) return false;
  String v=s.substring(strlen(prefix));
  if(v.length()>=cap || (!allowEmpty && v.isEmpty())) { console.println("CONFIG_REJECT invalid length"); return true; }
  memset(dest,0,cap); memcpy(dest,v.c_str(),v.length()); configDirty=true; console.println("CONFIG staged (value hidden); config save then reboot"); return true;
}
// HMI LAN peer configuration uses USB/MQTT commands, not HMI actuator callbacks.
void hmiLanCommand(const String& s){
  if(s=="lan status"){hmiLan.status(console);return;}
  if(pulseChannel>=0||otaBlocked()||otaRequested||rebootPending){console.println("HMI_LAN_REJECT reset/OTA/reboot busy");return;}
  bool ok=false;
  if(s=="lan clear")ok=hmiLan.clear(1);
  else {char ip[16],key[65],extra;if(sscanf(s.c_str(),"lan peer %15s %64s %c",ip,key,&extra)==2)ok=hmiLan.configure(1,ip,key);memset(key,0,sizeof key);}
  console.println(ok?"HMI_LAN QUEUED; wait for SAVED":"HMI_LAN_REJECT syntax or unavailable");
}
void publishHmiLan(){
  static uint32_t last=0;uint32_t now=millis();if(now-last<500)return;last=now;
  suelo::lanproto::Sample s{};s.at=now;s.valid=true;s.fault=(!contactsResting()&&pulseChannel<0)||!hardwareOK||!storageOK||!healthStorageOK;
  // Compatibility with existing HMI wire format; these are not authorization states.
  s.supArmed=hardwareOK;s.supRemote=hardwareOK;s.supMask=3;s.supWatchdog=false;s.supCountsValid=storageOK;
  for(int i=0;i<2;i++){const auto& t=health.t[i];s.supResets[i]=policy.counts[i];bool fresh=health.fresh(i,now);s.supAge[i]=t.seen?uint32_t(now-t.received):UINT32_MAX;
    // 0 unconfigured, 1 waiting/stale, 2 fresh OK, 3 fresh BUSY, 4 fresh RESTART_SAFE.
    s.supHealth[i]=!t.configured?0:!fresh?1:t.state==suphealth::HealthState::OK?2:t.state==suphealth::HealthState::BUSY?3:t.state==suphealth::HealthState::RESTART_SAFE?4:1;}
  site.telemetry(s,health);
  hmiLan.publish(s);
}
void serialCommand(const String& s) {
  if(s.startsWith("lan ")){hmiLanCommand(s);return;}
  if(s=="help") { help(); return; }
  if(s=="version") { console.printf("DEVICE=SUP1 VERSION=%s BUILD=%u\n",VERSION,BUILD); return; }
  if(s=="status") { printOperational(console); return; }
  if(s=="diag") { printStatus(); return; }
  if(s=="memory"){memoryReport();return;}
  if(otaCommand(s)||healthCommand(s))return;
  if(!otaBlocked()&&site.command(s,health,console)){statusDirty=true;return;}
  if(s=="reset awg1" || s=="reset awg2") {
    startPulse(s.endsWith("1")?0:1,commandFromMqtt?"MQTT":"USB");return;
  }
  if(otaBlocked()){console.println("COMMAND_REJECT ota_interlock");return;}
  if(pulseChannel>=0||rebootPending){console.println("CONFIG/REBOOT requires no active pulse or pending reboot");return;}
  if(stageValue(s,"wifi ssid ",staged.ssid,sizeof(staged.ssid),false) || stageValue(s,"wifi password ",staged.wifiPass,sizeof(staged.wifiPass),true) ||
     stageValue(s,"mqtt host ",staged.host,sizeof(staged.host),false) || stageValue(s,"mqtt user ",staged.user,sizeof(staged.user),false) || stageValue(s,"mqtt password ",staged.mqttPass,sizeof(staged.mqttPass),false)) return;
  if(s=="config cancel") { staged=cfg; configDirty=false; console.println("CONFIG staging discarded"); return; }
  if(s=="config save") {
    staged.magic=CONFIG_MAGIC;
    if(prefs.begin("sup1",false)) { size_t n=prefs.putBytes("cfg",&staged,sizeof(staged)); prefs.end();
      if(n==sizeof(staged)) { console.println("CONFIG saved; reboot to apply"); configDirty=false; return; } }
    console.println("CONFIG save failed"); return;
  }
  if(s=="config clear") {
    if(prefs.begin("sup1",false)) { bool ok=prefs.remove("cfg"); prefs.end(); if(ok) { staged=Config{}; configDirty=false; console.println("CONFIG erased; reboot to apply"); return; } }
    console.println("CONFIG erase failed"); return;
  }
  if(s=="maintenance on" || s=="maintenance off") {
    maintenance=s.endsWith("on"); statusDirty=true; console.println(maintenance?"MAINTENANCE ON for this boot":"MAINTENANCE OFF"); return;
  }
  if(s=="reboot") { outputsOff(); console.println("SUP1 rebooting; outputs inactive");
    if(commandFromMqtt)rebootPending=true;else{Serial.flush();ESP.restart();}return; }
  console.println("Unknown command; type help");
}
void serviceSerial() {
  for(int budget=0;budget<128 && Serial.available();budget++) {
    char c=char(Serial.read());
    if(c=='\r' || c=='\n') {
      if(lineOverflow) console.println("SERIAL_REJECT line too long");
      else if(lineLen) { line[lineLen]=0; supcmd::normalize(line); serialCommand(String(line)); }
      memset(line,0,sizeof(line)); lineLen=0; lineOverflow=false;
      if(pulseChannel>=0) return;
    } else if((unsigned char)c<32 || (unsigned char)c>126) { lineOverflow=true; } else if(!lineOverflow) { if(lineLen<sizeof(line)-1) line[lineLen++]=c; else lineOverflow=true; }
  }
}
void onMessage(char* topic,byte* payload,unsigned int len) {
  if(strcmp(topic,TOPIC_CMD))return;
  // No publish, relay action or command execution inside the MQTT callback.
  if(commandPending||malformedPending)return;
  if(!supcmd::copyMqtt(payload,len,pending,sizeof pending)){malformedPending=true;return;}
  commandPending=true;
}
void handleRemote(){
  if(malformedPending){malformedPending=false;rejectRemote("malformed");}
  if(!commandPending)return;
  commandPending=false;
  if(!mqttReady||!mqtt.connected())return;
  String cmd(pending);memset(pending,0,sizeof pending);
  commandFromMqtt=true;
  console.start(cmd=="diag");
  serialCommand(cmd); // Exactly the USB command dispatch and hardware guards.
  console.finish();
  commandFromMqtt=false;
}
void publishUpdates(){
  if(!mqttReady||!mqtt.connected())return;
  console.send(); // MQTT replies drain after the GPIO pulse has ended.
  if(eventPending){if(mqtt.publish(TOPIC_EVENT,lastEvent,false))eventPending=false;}
  if((statusDirty||elapsed(lastStatus,STATUS_MS))&&(!statusAttempted||elapsed(lastStatusTry,1000))){
    statusAttempted=true;lastStatusTry=millis();
    StatusBuffer out;printOperational(out);
    if(mqtt.publish(TOPIC_STATUS,out.text,true)){statusDirty=false;lastStatus=millis();}
  }
}
void loseSession() {
  if(mqttReady){mqttDrops++;console.println("MQTT disconnected");}
  mqttReady=false; statusDirty=true; commandPending=false; malformedPending=false;console.discard();
  // Abrupt close preserves broker Last Will behavior (offline).
  tls.stop();if(mqttTlsOwned){suelo::HttpsTransport::mqttReleased();mqttTlsOwned=false;}
}
void serviceNetwork() {
  if(!wifiConfigured()) return;
  if(WiFi.status()!=WL_CONNECTED) {
    if(wifiWasUp || mqttReady) { health.disconnect();wifiWasUp=false; wifiDrops++; loseSession(); console.println("WIFI disconnected"); }
    if(!wifiAttempted || elapsed(lastWiFiTry,20000)) { wifiAttempted=true; lastWiFiTry=millis(); wifiAttempts++; WiFi.begin(cfg.ssid,cfg.wifiPass); console.printf("WIFI connecting attempt=%lu\n",(unsigned long)wifiAttempts); }
    return;
  }
  if(!wifiWasUp) { wifiWasUp=true; console.printf("WIFI connected IP=%s RSSI=%d\n",WiFi.localIP().toString().c_str(),WiFi.RSSI()); configTime(0,0,"pool.ntp.org","time.google.com"); mqttAttempted=false; }
  if(!brokerConfigured()) { if(mqttReady) loseSession(); return; }
  if(suelo::HttpsTransport::mqttPauseRequested()||otaInstalling){
    if(mqttReady&&mqtt.connected()){mqtt.publish(TOPIC_AVAIL,"offline",true);mqtt.disconnect();}
    if(mqttReady||mqttTlsOwned)loseSession();
    mqttAttempted=false;return;
  }
  if(!mqtt.connected()) {
    if(mqttReady||mqttTlsOwned) loseSession();
    if(mqttAttempted && !elapsed(lastMqttTry,15000)) return;
    if(!suelo::HttpsTransport::tryAcquireMqtt())return;
    mqttTlsOwned=true; mqttAttempted=true; lastMqttTry=millis(); mqttAttempts++; statusDirty=true;
    tls.stop(); tls.setInsecure(); tls.setHandshakeTimeout(8);
    bool ok=mqtt.connect(clientId,cfg.user,cfg.mqttPass,TOPIC_AVAIL,1,true,"offline",true);
    suelo::HttpsTransport::release();
    if(!ok) { console.printf("MQTT connect failed state=%d\n",mqtt.state()); loseSession(); return; }
    if(!mqtt.subscribe(TOPIC_CMD,1) || !mqtt.publish(TOPIC_AVAIL,"online",true)) { loseSession(); return; }
    mqttReady=true; console.println("MQTT connected (TLS, server verification disabled); command subscription requested");
    statusDirty=true;
  }
  if(!mqtt.loop()) { loseSession(); return; }
  handleRemote();
  if(rebootPending) {
    console.send();outputsOff();mqtt.publish(TOPIC_EVENT,"REMOTE_REBOOT accepted",false);
    mqtt.publish(TOPIC_AVAIL,"offline",true);mqtt.disconnect();tls.stop();Serial.flush();ESP.restart();return;
  }
  if(pulseChannel>=0) return; // no TLS/socket operations while relay is energized
  publishUpdates();
}
void setup() {
  // Preload inactive output latch before enabling GPIO drivers.
  bootAt=millis(); hardwareOK=true;
  for(auto p:PINS) { if(gpio_set_level(p,INACTIVE)!=ESP_OK || gpio_set_direction(p,GPIO_MODE_OUTPUT)!=ESP_OK) hardwareOK=false; }
  outputsOff();
  esp_timer_create_args_t args{}; args.callback=pulseExpired; args.name="sup_reset";
  if(esp_timer_create(&args,&pulseTimer)!=ESP_OK) hardwareOK=false;
  Serial.begin(115200);
  for(int i=0;i<2;i++) { pinMode(int(FB[i]),INPUT_PULLUP); rawClosed[i]=stableClosed[i]=feedbackActive(i); rawAt[i]=millis(); }
  // Create the namespace on a blank ESP; initialize only an absent policy, never overwrite a malformed one.
  if(prefs.begin("sup1",false)) {
    if(prefs.getBytesLength("cfg")==sizeof(cfg)) prefs.getBytes("cfg",&cfg,sizeof(cfg));
    if(prefs.isKey("policy")){
      if(prefs.getBytesLength("policy")!=sizeof(policy) || prefs.getBytes("policy",&policy,sizeof(policy))!=sizeof(policy)) storageOK=false;
    } else if(prefs.putBytes("policy",&policy,sizeof(policy))!=sizeof(policy)) storageOK=false;
    prefs.end();
  } else { storageOK=false; }
  if(policy.magic!=0x53555033) storageOK=false;
  // Retain the old NVS layout and counters; never restore obsolete permissions/faults.
  if(storageOK) {
    bool retired=policy.mask||policy.fault||policy.inFlight||policy.reason[0];
    if(policy.inFlight) event("RESET_INTERRUPTED previous boot; outputs inactive");
    policy.mask=policy.fault=policy.inFlight=0; memset(policy.reason,0,sizeof(policy.reason));
    if(retired&&!savePolicy()) console.println("RESET_COUNTER_STORAGE_ERROR");
  } else { policy=Policy{}; console.println("RESET_COUNTER_STORAGE_ERROR"); }
  for(int i=0;i<2;i++) if(stableClosed[i]) reportFeedbackFault("unexpected_actuation",i);

  if(cfg.magic!=CONFIG_MAGIC) cfg=Config{};
  cfg.ssid[sizeof(cfg.ssid)-1]=0; cfg.wifiPass[sizeof(cfg.wifiPass)-1]=0; cfg.host[sizeof(cfg.host)-1]=0; cfg.user[sizeof(cfg.user)-1]=0; cfg.mqttPass[sizeof(cfg.mqttPass)-1]=0;
  staged=cfg;
  uint64_t mac=ESP.getEfuseMac(); snprintf(clientId,sizeof(clientId),"suelo-sup1-%012llx",(unsigned long long)(mac&0xffffffffffffULL));
  WiFi.persistent(false); WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(false);
  mqtt.setServer(cfg.host,8883); mqtt.setCallback(onMessage); mqtt.setKeepAlive(30); mqtt.setSocketTimeout(5);
  if(!mqtt.setBufferSize(1536)) console.println("MQTT buffer allocation failed");
  healthStorageOK=health.load();
  if(!hmiLan.begin("SUP1",VERSION,BUILD))console.println("HMI LAN unavailable; supervisor control unchanged");
  otaRestore();
  otaPoll.enable(false);
  // Keep 16 KiB of idle OTA stacks available for SD/TLS.
  otaReady=suelo::HttpsTransport::begin()&&esp_ota_get_next_update_partition(nullptr)!=nullptr;
  if(!otaReady)console.println("OTA unavailable; verify dual application partition scheme and heap");
  site.begin(VERSION,BUILD,otaOnline,otaClock);
  console.printf("\nSUELO SUP1(r2) | %s | build=%u | INTEGRATION CANDIDATE\n",VERSION,BUILD);
  console.println("RESET OUTPUTS INACTIVE; explicit USB/MQTT resets");help();printStatus();
}
void loop() {
  finishPulse();
  // Timer task independently releases the output even if the Arduino loop stalls.
  if(pulseChannel>=0) { delay(1); return; }
  serviceSerial();
  serviceOta();
  site.pauseCloud(otaBlocked()||otaCheckPending||otaRequested);
  // Complete the short SHT reset/measurement/read sequence before blocking MQTT calls.
  if(pulseChannel<0&&!site.plenumPending()) serviceNetwork();
  if(pulseChannel<0) serviceHealth();
  if(pulseChannel<0){
    site.sensors();
    site.serviceShelly(health,!otaBlocked()&&!otaCheckPending&&!otaRequested&&!maintenance&&!rebootPending,Serial);
    if(!otaBlocked()&&!otaCheckPending&&!maintenance){site.schedule(health);char failure[128];if(site.takeFailure(failure,sizeof failure))event(failure);site.log(health);}
    if(!otaBlocked()&&!otaRequested)publishHmiLan();
  }
  delay(2);
}
