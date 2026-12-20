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
#include "broker_ca.h"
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
bool otaBootPending=false, otaLatched=false, otaRequested=false;
uint32_t otaTarget=0, otaRequestAt=0;
bool otaCheckPending=false, mqttTlsOwned=false;
constexpr uint32_t OTA_REQUEST_MS=90000;

constexpr gpio_num_t PINS[] = {GPIO_NUM_25, GPIO_NUM_26};
constexpr gpio_num_t FB[] = {GPIO_NUM_32, GPIO_NUM_33};
constexpr bool FB_NC[] = {true, true}; // Both channels use NC feedback
constexpr uint32_t SETTLE_MS=50, DEBOUNCE_MS=5;
bool feedbackFault=false, releasing=false, cycleBad=false;
bool rawClosed[2]={false,false}, stableClosed[2]={false,false};
uint32_t rawAt[2]={0,0}, releaseAt=0, closedAt=0;
int32_t closeLatency[2]={-1,-1}, openLatency[2]={-1,-1}, closedDuration[2]={-1,-1};
uint32_t passed[2]={0,0}, failed[2]={0,0};
constexpr const char* TARGETS[] = {"AWG1", "AWG2"};
constexpr int ACTIVE = 1, INACTIVE = 0; // HIGH trigger; invert only with verified inactive hardware bias
constexpr uint32_t PULSE_MS = 1000, COOLDOWN_MS = 30000;
constexpr uint32_t TOKEN_MS = 120000, STATUS_MS = 15000;
constexpr char TOPIC_CMD[] = "suelo/rancho/sup1/cmd";
constexpr char TOPIC_STATUS[] = "suelo/rancho/sup1/status";
constexpr char TOPIC_EVENT[] = "suelo/rancho/sup1/event";
constexpr char TOPIC_DIAG[] = "suelo/rancho/sup1/diag";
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
bool storageOK=true, autoPending=false;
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
bool hasPulsed = false, armed = false, remoteEnabled = false;
bool configDirty = false, hardwareOK = false, mqttReady = false;
bool wifiWasUp = false, statusDirty = true, statusAttempted = false;
uint32_t lastWiFiTry = 0, lastMqttTry = 0, lastStatusTry = 0, lastStatus = 0;
bool wifiAttempted = false, mqttAttempted = false;
uint32_t resetCount[2] = {0,0}, remoteRejected = 0, wifiAttempts = 0, mqttAttempts = 0;
char nonce[33] = {}, pending[96] = {}, clientId[48] = {};
bool maintenance=false, rebootPending=false;
uint32_t wifiDrops=0, mqttDrops=0;
bool commandPending = false, malformedPending = false;
uint32_t nonceAt = 0;
char lastEvent[160] = "BOOT: outputs inactive";
bool eventPending = false;
char line[256]; size_t lineLen = 0; bool lineOverflow = false;
suphealth::Monitor health;
bool recoveryEnabled=false, recoveryStorageOK=true, healthStorageOK=true, watchdogOpted=false, watchdogSpent=false;
char recoveryNonce[33]={}; uint32_t recoveryNonceAt=0;
uint32_t contactFaults[2]={0,0}; // session occurrence counts, not lifetime
uint32_t otaHeapStart=0,otaHeapMin=0,otaLargestMin=0;
const char* healthLabel(int i){return !health.t[i].configured?"UNCONFIGURED":!health.fresh(i,millis())?"STALE":suphealth::stateName(health.t[i].state);}
bool targetVerifyPending(){return health.t[0].result==suphealth::BootResult::PENDING||health.t[1].result==suphealth::BootResult::PENDING;}

void revokeRecovery(){recoveryNonce[0]=0;}
uint32_t largestInternal(){return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);}
void memoryReport(bool remote){
  const auto* slot=esp_ota_get_running_partition();uint32_t app=ESP.getSketchSize();
  char out[420];snprintf(out,sizeof out,"DEVICE=SUP1 VERSION=%s BUILD=%u MEM heap=%u min_heap=%u largest_internal=%lu internal_free=%u psram_total=%u psram_free=%u app_bytes=%lu slot_bytes=%lu app_util_pct_x10=%lu ota_heap_start=%lu ota_heap_min_sample=%lu ota_largest_min_sample=%lu",VERSION,BUILD,ESP.getFreeHeap(),ESP.getMinFreeHeap(),(unsigned long)largestInternal(),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),ESP.getPsramSize(),ESP.getFreePsram(),(unsigned long)app,(unsigned long)(slot?slot->size:0),(unsigned long)(slot&&slot->size?uint64_t(app)*1000/slot->size:0),(unsigned long)otaHeapStart,(unsigned long)otaHeapMin,(unsigned long)otaLargestMin);
  if(remote){if(!mqtt.publish(TOPIC_DIAG,out,false))Serial.println("MEM DIAG publish failed");}else Serial.println(out);
}
void sampleOtaHeap(){if(!otaHeapStart)return;uint32_t h=ESP.getFreeHeap(),l=largestInternal();if(h<otaHeapMin)otaHeapMin=h;if(l<otaLargestMin)otaLargestMin=l;}


bool otaBlocked(){return supota::resetBlocked(otaInstalling,otaBootPending,otaLatched,otaStorageOK);}
bool feedbackActive(int ch) { return gpio_get_level(FB[ch]) == (FB_NC[ch] ? 1 : 0); }
const char* feedbackMode(int ch) { return FB_NC[ch] ? "NC" : "NO"; }
bool savePolicy() {
  if(!prefs.begin("sup1",false)) { storageOK=false; return false; }
  size_t n=prefs.putBytes("policy",&policy,sizeof(policy)); prefs.end();
  if(n!=sizeof(policy)) storageOK=false;
  return storageOK;
}
bool elapsed(uint32_t start, uint32_t interval) { return uint32_t(millis()-start) >= interval; }
bool clockValid() { return time(nullptr) >= 1767225600; } // 2026-01-01 UTC; TLS still verifies cert validity
bool wifiConfigured() { return cfg.ssid[0] != '\0'; }
bool brokerConfigured() { return cfg.host[0] && cfg.user[0] && cfg.mqttPass[0]; }
void outputsOff() { for (auto p : PINS) gpio_set_level(p, INACTIVE); }
void pulseExpired(void*) { outputsOff(); pulseDone.store(true); }
void invalidateToken() { nonce[0]=0; statusDirty=true; }
void newToken() {
  uint8_t randomBytes[16]; esp_fill_random(randomBytes, sizeof(randomBytes));
  for (size_t i=0;i<sizeof(randomBytes);i++) snprintf(nonce+2*i,3,"%02x",unsigned(randomBytes[i]));
  nonceAt=millis(); statusDirty=true;
}
void event(const char* msg) {
  snprintf(lastEvent,sizeof(lastEvent),"%s",msg); Serial.println(lastEvent);
  eventPending=true; statusDirty=true;
}
void rejectRemote(const char* reason) {
  remoteRejected++; char msg[100]; snprintf(msg,sizeof(msg),"REMOTE_REJECT reason=%s",reason); event(msg);
}
void latchFeedback(const char* reason, int ch) {
  cycleBad=true; if(pulseChannel>=0) { outputsOff(); pulseDone.store(true); } armed=false; remoteEnabled=false; invalidateToken(); revokeRecovery(); watchdogOpted=false;
  if (!feedbackFault) {
    feedbackFault=true; autoPending=false; contactFaults[ch]++;
    char msg[120]; snprintf(msg,sizeof(msg),"[SUP1] CONTACT_FAULT target=%s reason=%s; local fault clear required",TARGETS[ch],reason); event(msg); policy.fault=1; snprintf(policy.reason,sizeof(policy.reason),"%s",msg);
    // Defer flash writes until outputs are released.
    if(pulseChannel<0) savePolicy();
  }
}
void sampleFeedback() {
  uint32_t now=millis();
  for(int i=0;i<2;i++) {
    bool raw=feedbackActive(i);
    if(raw!=rawClosed[i]) { rawClosed[i]=raw; rawAt[i]=now; }
    if(raw!=stableClosed[i] && elapsed(rawAt[i],DEBOUNCE_MS)) {
      stableClosed[i]=raw;
      Serial.printf("[SUP1] %s CONTACT %s\n",TARGETS[i],raw?"ACTUATED":"RESTING");
      if(i==pulseChannel && !releasing && raw && closeLatency[i]<0) {
        closeLatency[i]=int32_t((esp_timer_get_time()-pulseStartUs)/1000); closedAt=now;
        Serial.printf("[SUP1] %s close_latency_ms=%ld\n",TARGETS[i],(long)closeLatency[i]);
      }
      if(i==pulseChannel && releasing && !raw && closeLatency[i]>=0) {
        openLatency[i]=int32_t(now-releaseAt); closedDuration[i]=int32_t(now-closedAt);
        Serial.printf("[SUP1] %s open_latency_ms=%ld closed_ms=%ld\n",TARGETS[i],(long)openLatency[i],(long)closedDuration[i]);
      }
    }
    if(i!=pulseChannel && stableClosed[i]) latchFeedback("unexpected_actuation",i);
  }
}
void finishPulse() {
  if(pulseChannel<0) { sampleFeedback(); return; }
  int ch=pulseChannel;
  if(!releasing && (pulseDone.load() || esp_timer_get_time()-pulseStartUs>=int64_t(PULSE_MS)*1000)) {
    outputsOff(); esp_timer_stop(pulseTimer); releasing=true; releaseAt=millis();
    Serial.printf("[SUP1] %s OUTPUT OFF\n",TARGETS[ch]);
  }
  sampleFeedback();
  if(!releasing) {
    if(esp_timer_get_time()-pulseStartUs>=int64_t(SETTLE_MS)*1000 && !stableClosed[ch]) latchFeedback("failed_to_actuate_or_hold",ch);
    return;
  }
  if(!elapsed(releaseAt,SETTLE_MS)) return;
  if(stableClosed[ch] || rawClosed[ch]) latchFeedback("failed_to_return_to_rest",ch);
  if(closeLatency[ch]<0 || openLatency[ch]<0) latchFeedback("missing_transition",ch);
  pulseChannel=-1; releasing=false; lastPulseEnd=millis(); hasPulsed=true;
  resetCount[ch]++;
  if(cycleBad) { failed[ch]++; policy.failures[ch]++; } else passed[ch]++;
  policy.counts[ch]++; policy.inFlight=0;
  if(!savePolicy()) { armed=false; remoteEnabled=false; cycleBad=true; invalidateToken(); }
  health.afterPulse(ch,!cycleBad,millis());
  char msg[150]; snprintf(msg,sizeof(msg),"[SUP1] RESET_PULSE_COMPLETE target=%s result=%s close_ms=%ld open_ms=%ld target_boot=%s",TARGETS[ch],cycleBad?"FAIL":"PASS",(long)closeLatency[ch],(long)openLatency[ch],suphealth::resultName(health.t[ch].result)); event(msg);
}
const char* pulseBlocker() {
  if (otaBlocked()) return "ota_interlock";
  if (!storageOK) return "storage_fault";
  if (!elapsed(bootAt,STARTUP_MS)) return "startup_delay";
  if (!hardwareOK) return "hardware_init_failed";
  if (feedbackFault || feedbackActive(0) || feedbackActive(1)) return "feedback_fault_or_not_resting";
  if (!armed) return "disarmed";
  if (!policy.mask) return "target_not_allowed";
  if (pulseChannel>=0) return "busy";
  if (targetVerifyPending()) return "target_verification_pending";
  if (hasPulsed && !elapsed(lastPulseEnd,COOLDOWN_MS)) return "cooldown";
  return nullptr;
}
bool startPulse(int ch, const char* source) {
  if (ch<0 || ch>1) return false;
  if (!supcmd::targetAllowed(policy.mask,ch)) { Serial.println("RESET_REJECT reason=target_not_allowed"); return false; }
  if (const char* why=pulseBlocker()) { Serial.printf("RESET_REJECT reason=%s\n",why); return false; }
  invalidateToken(); outputsOff();
  policy.inFlight=ch+1;
  if(!savePolicy()) { armed=false; remoteEnabled=false; return false; }
  health.beforePulse(ch,millis());
  // Any reset consumes the bench watchdog budget; no follow-on automatic reset.
  watchdogSpent=true;watchdogOpted=false;revokeRecovery();
  pulseDone.store(false); pulseChannel=ch;
  releasing=false; cycleBad=false; closeLatency[ch]=openLatency[ch]=closedDuration[ch]=-1;
  pulseStartUs=esp_timer_get_time();
  if (gpio_set_level(PINS[ch],ACTIVE)!=ESP_OK || esp_timer_start_once(pulseTimer,uint64_t(PULSE_MS)*1000)!=ESP_OK) {
    outputsOff(); pulseChannel=-1; hardwareOK=false; armed=false; remoteEnabled=false; invalidateToken();
    policy.fault=1; snprintf(policy.reason,sizeof(policy.reason),"timer_or_gpio"); savePolicy(); event("RESET_ERROR timer_or_gpio; outputs released; service required"); return false;
  }
  char msg[100]; snprintf(msg,sizeof(msg),"RESET_PULSE_BEGIN target=%s source=%s duration_ms=%lu",TARGETS[ch],source,(unsigned long)PULSE_MS); event(msg);
  return true;
}
bool otaOnline(){return WiFi.status()==WL_CONNECTED;}
// SUP1 owns Wi-Fi and SNTP; the shared poller must not start another Wi-Fi worker.
bool otaClock(){return clockValid();}
bool otaSafe(){
  return !targetVerifyPending()&&supota::safe({hardwareOK,storageOK,otaStorageOK,feedbackFault,pulseChannel>=0,policy.inFlight!=0,
    !rawClosed[0]&&!rawClosed[1]&&!stableClosed[0]&&!stableClosed[1]&&!feedbackActive(0)&&!feedbackActive(1),
    !configDirty,maintenance,rebootPending,elapsed(bootAt,STARTUP_MS)});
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
void otaStatus(bool remote){
  char fields[400];otaFields(fields,sizeof fields);
  char msg[500];snprintf(msg,sizeof msg,"DEVICE=SUP1 VERSION=%s BUILD=%u %s",VERSION,BUILD,fields);
  if(remote){if(!mqtt.publish(TOPIC_DIAG,msg,false))Serial.println("OTA DIAG publish failed");}
  else{Serial.println(msg);otaPoll.printStatus();otaInstaller.status();}
}
void otaFail(const char* why){
  sampleOtaHeap();otaInstaller.permit(false);otaInstalling=false;otaLatched=true;otaRequested=false;
  armed=false;remoteEnabled=false;autoPending=false;outputsOff();invalidateToken();
  otaPoll.enable(false);char msg[150];snprintf(msg,sizeof msg,"OTA_FAILED reason=%s error=%d; local ota acknowledge required",why,otaInstaller.lastError());event(msg);
}
void otaStart(const suelo::OtaManifest& m){
  if(!otaSafe()||otaBlocked()||!otaReady||otaInstaller.state()!=suelo::OtaInstaller::IDLE||!otaOnline()||!otaClock()||strcmp(m.target,"SUP1")||m.build<=BUILD){event("OTA_REJECT interlock or invalid candidate");return;}
  // Persist intent before writing inactive slot. Do not change the existing reset policy.
  armed=false;remoteEnabled=false;autoPending=false;invalidateToken();revokeRecovery();watchdogOpted=false;outputsOff();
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
      otaBootPending=false;autoPending=policy.mask!=0;event("OTA_BOOT_PASS; startup checks passed");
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
      memoryReport(false);if(mqttReady&&mqtt.connected())memoryReport(true);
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
bool otaCommand(const String& s,bool remote){
  if(!s.startsWith("ota "))return false;
  if(s=="ota status"){otaStatus(remote);return true;}
  if(s=="ota check"||s=="ota update"){
    if(!otaReady||otaBlocked()||otaCheckPending||!otaOnline()||!otaClock()){event("OTA_REJECT unavailable, busy or fault latched");return true;}
    if(s=="ota update"&&!otaSafe()){event("OTA_REJECT interlock");return true;}
    if(!otaPoll.requestOnce()){event("OTA_CHECK_REJECT unavailable");return true;}
    otaCheckPending=true;otaRequested=s=="ota update";otaRequestAt=millis();
    event(s=="ota update"?"OTA_UPDATE_REQUESTED":"OTA_CHECK_REQUESTED");return true;
  }
  // Keep persistent policy changes and failure acknowledgement local.
  if(remote){rejectRemote("ota_local_only_command");return true;}
  if(otaInstalling||otaBootPending||otaRequested){Serial.println("OTA_REJECT busy");return true;}
  if(s=="ota acknowledge"){
    if(!otaLatched||!otaSafe()||armed||remoteEnabled){Serial.println("OTA_ACK_REJECT");return true;}
    if(!otaSaveTarget(0)){Serial.println("OTA_ACK storage failure");return true;}
    otaInstaller.clear();otaLatched=false;autoPending=false;event("OTA_ACK; still disarmed; explicit arm or reboot required");return true;
  }
  Serial.println("Unknown OTA command");return true;
}
bool contactsResting(){return !rawClosed[0]&&!rawClosed[1]&&!stableClosed[0]&&!stableClosed[1]&&!feedbackActive(0)&&!feedbackActive(1);}
bool recoverySafe(){return suphealth::recoverySafe({recoveryEnabled&&recoveryStorageOK,hardwareOK,storageOK,!otaBlocked()&&!otaRequested,!armed&&!remoteEnabled&&!autoPending&&pulseChannel<0,contactsResting(),elapsed(rawAt[0],suphealth::REST_MS)&&elapsed(rawAt[1],suphealth::REST_MS),elapsed(bootAt,STARTUP_MS),!configDirty,!maintenance&&!rebootPending,!policy.inFlight});}
bool recoverySave(bool enabled){Preferences p;if(!p.begin("sup1recover",false)){recoveryStorageOK=false;return false;}bool ok=p.putBool("enabled",enabled)==1;p.end();if(ok)recoveryEnabled=enabled;else recoveryStorageOK=false;revokeRecovery();return ok;}
void recoveryLoad(){Preferences p;if(!p.begin("sup1recover",false)){recoveryStorageOK=false;return;}recoveryEnabled=p.getBool("enabled",false);p.end();}
void recoveryReport(bool remote){
  if(remote){revokeRecovery();if(recoveryEnabled&&recoveryStorageOK&&!otaBlocked()&&!otaRequested){suphealth::randomHex(recoveryNonce);recoveryNonceAt=millis();}}
  char out[550];snprintf(out,sizeof out,"DEVICE=SUP1 VERSION=%s BUILD=%u RECOVERY enabled=%d storage_ok=%d safe=%d fault=%d eligible=%d policy=%lu armed=%d remote=%d session_fault1=%lu session_fault2=%lu token=%s ttl_s=%u reason=%s",VERSION,BUILD,recoveryEnabled,recoveryStorageOK,recoverySafe(),feedbackFault,feedbackFault&&suphealth::recoverable(policy.reason),(unsigned long)policy.mask,armed,remoteEnabled,(unsigned long)contactFaults[0],(unsigned long)contactFaults[1],remote&&recoveryNonce[0]?recoveryNonce:"NONE",remote&&recoveryNonce[0]?unsigned(TOKEN_MS/1000):0,policy.reason);
  if(remote){if(!mqtt.publish(TOPIC_DIAG,out,false)){revokeRecovery();Serial.println("RECOVERY DIAG publish failed");}}else Serial.println(out);
}
bool consumeRecovery(const String& token){bool ok=recoveryEnabled&&recoveryStorageOK&&recoveryNonce[0]&&!elapsed(recoveryNonceAt,TOKEN_MS)&&token==recoveryNonce;revokeRecovery();return ok;}
bool clearFeedbackFault(){
  policy.fault=0;policy.inFlight=0;policy.mask=0;policy.reason[0]=0;autoPending=false;armed=false;remoteEnabled=false;watchdogOpted=false;invalidateToken();revokeRecovery();
  if(!savePolicy())return false;
  feedbackFault=false;statusDirty=true;return true;
}
bool recoveryCommand(const String& s,bool remote){
  if(s=="fault status"||s=="policy status"||s=="recovery status"){recoveryReport(remote);return true;}
  if(!remote&&(s=="recovery on"||s=="recovery off")){
    if(armed||remoteEnabled||pulseChannel>=0||otaBlocked()||otaRequested){Serial.println("RECOVERY_REJECT disarm or OTA busy");return true;}
    Serial.println(recoverySave(s.endsWith("on"))?"RECOVERY preference saved":"RECOVERY storage failure");return true;
  }
  if(!remote)return false;
  if(!s.startsWith("fault clear ")&&!s.startsWith("policy "))return false;
  const bool clear=s.startsWith("fault clear "),on=s.startsWith("policy awg2 "),off=s.startsWith("policy off ");
  if(!clear&&!on&&!off){rejectRemote("policy_local_only_or_invalid");return true;}
  if(!consumeRecovery(s.substring(clear?12:on?12:11))){rejectRemote("invalid_recovery_token");return true;}
  if(off){if(otaInstalling||otaBootPending||pulseChannel>=0||!storageOK){rejectRemote("policy_off_interlock");return true;}armed=false;remoteEnabled=false;autoPending=false;watchdogOpted=false;maintenance=false;invalidateToken();policy.mask=0;if(savePolicy())event("REMOTE_POLICY_OFF; disarmed");else rejectRemote("policy_storage");return true;}
  if(!recoverySafe()){rejectRemote("recovery_interlock");return true;}
  if(clear){if(!feedbackFault||!suphealth::recoverable(policy.reason)){rejectRemote("fault_requires_local_inspection");return true;}if(clearFeedbackFault())event("REMOTE_FAULT_CLEAR; policy OFF; disarmed");else rejectRemote("fault_storage");return true;}
  if(feedbackFault||policy.fault||policy.mask){rejectRemote("policy_reauthorization_interlock");return true;}
  policy.mask=2;if(!savePolicy()){rejectRemote("policy_storage");return true;}armed=true;remoteEnabled=true;invalidateToken();event("REMOTE_POLICY_AWG2; armed; AWG1 remains unauthorized");return true;
}
void healthReport(bool remote){
  uint32_t now=millis();for(int i=0;i<2;i++){auto& t=health.t[i];char out[420];snprintf(out,sizeof out,"DEVICE=SUP1 VERSION=%s BUILD=%u HEALTH target=%s configured=%d storage_ok=%d ip=%s fresh=%d age_ms=%lu state=%s boot=%s uptime_s=%lu accepted=%lu rejected=%lu restart_requests=%u target_boot=%s watchdog_opt=%d watchdog_spent=%d",VERSION,BUILD,TARGETS[i],t.configured,healthStorageOK,t.configured?t.ip.toString().c_str():"NONE",health.fresh(i,now),(unsigned long)(t.seen?uint32_t(now-t.received):UINT32_MAX),suphealth::stateName(t.state),t.boot[0]?t.boot:"NONE",(unsigned long)t.uptime,(unsigned long)t.accepted,(unsigned long)t.rejected,unsigned(t.requests),suphealth::resultName(t.result),watchdogOpted,watchdogSpent);
    if(remote){if(!mqtt.publish(TOPIC_DIAG,out,false))Serial.println("HEALTH DIAG publish failed");}else Serial.println(out);}
}
bool healthCommand(const String& s,bool remote){
  if(s=="health status"||s=="watchdog status"){healthReport(remote);return true;}
  if(!s.startsWith("health ")&&!s.startsWith("watchdog "))return false;
  if(remote){rejectRemote("health_configuration_local_only");return true;}
  if(s=="watchdog off"){watchdogOpted=false;Serial.println("WATCHDOG OFF");return true;}
  if(armed||remoteEnabled||pulseChannel>=0||otaBlocked()||otaRequested||targetVerifyPending()){Serial.println("HEALTH_REJECT disarm first or wait for verification");return true;}
  if(s=="watchdog on"){Serial.println("Automatic reset retired; use explicit reset");return true;}
  if(s=="health clear awg1"||s=="health clear awg2"){watchdogOpted=false;Serial.println(health.clear(s.endsWith("1")?0:1)?"HEALTH cleared":"HEALTH clear failed");return true;}
  char id[8],ip[40],key[65],extra;if(sscanf(s.c_str(),"health %7s %39s %64s %c",id,ip,key,&extra)==3&&(!strcmp(id,"awg1")||!strcmp(id,"awg2"))){watchdogOpted=false;Serial.println(health.configure(!strcmp(id,"awg1")?0:1,ip,key)?"HEALTH saved; key hidden":"HEALTH_REJECT invalid IP/key or storage failure");return true;}
  Serial.println("HEALTH commands: health awg1 IP KEY | health awg2 IP KEY | health clear awg1/awg2 | health status | watchdog status");return true;
}
void serviceHealth(){
  uint32_t now=millis();if(otaBlocked()||otaRequested)return;health.service(now);now=millis();
  for(int i=0;i<2;i++){auto& t=health.t[i];if(t.result!=suphealth::BootResult::PENDING)continue;bool after=health.fresh(i,now)&&t.accepted!=t.verifyAccepted;auto r=suphealth::bootResult(true,true,after,strcmp(t.before,t.boot)!=0,elapsed(t.verifyAt,suphealth::VERIFY_MS));if(r!=t.result){t.result=r;char msg[100];snprintf(msg,sizeof msg,"TARGET_BOOT target=%s result=%s",TARGETS[i],suphealth::resultName(r));event(msg);}}
  static const char* previous[2]={nullptr,nullptr};for(int i=0;i<2;i++){const char* state=healthLabel(i);if(!previous[i]||strcmp(previous[i],state)){previous[i]=state;statusDirty=true;}}
}
void printStatus() {
  char utc[32]="UNSYNCED"; if(clockValid()) { time_t now=time(nullptr); struct tm t; gmtime_r(&now,&t); strftime(utc,sizeof(utc),"%FT%TZ",&t); }
  Serial.println("===== SUP1 DIAGNOSTICS BEGIN =====");
  Serial.printf("DEVICE=SUP1 VERSION=%s BUILD=%u RESET=%d UPTIME_MS=%lu\n",VERSION,BUILD,int(esp_reset_reason()),(unsigned long)(esp_timer_get_time()/1000));
  Serial.printf("RELAY awg1_gpio=25 awg2_gpio=26 active=%d hardware_ok=%d armed=%d active_target=%s pulse_ms=%lu cooldown_ms=%lu\n",ACTIVE,hardwareOK,armed,pulseChannel<0?"NONE":TARGETS[pulseChannel],(unsigned long)PULSE_MS,(unsigned long)COOLDOWN_MS);
  Serial.printf("FEEDBACK awg1_service_lock=%d fault_latched=%d settle_ms=%lu debounce_ms=%lu\n",!supcmd::targetAllowed(policy.mask,0),feedbackFault,(unsigned long)SETTLE_MS,(unsigned long)DEBOUNCE_MS);
  for(int i=0;i<2;i++) Serial.printf("CONTACT target=%s gpio=%d mode=%s level=%d commanded=%s raw=%s stable=%s passed=%lu failed=%lu close_ms=%ld open_ms=%ld closed_ms=%ld\n",TARGETS[i],int(FB[i]),feedbackMode(i),gpio_get_level(FB[i]),pulseChannel==i&&!releasing?"ON":"OFF",feedbackActive(i)?"ACTUATED":"RESTING",stableClosed[i]?"ACTUATED":"RESTING",(unsigned long)passed[i],(unsigned long)failed[i],(long)closeLatency[i],(long)openLatency[i],(long)closedDuration[i]);
  Serial.printf("RESET_COUNT AWG1=%lu AWG2=%lu remote_rejected=%lu\n",(unsigned long)resetCount[0],(unsigned long)resetCount[1],(unsigned long)remoteRejected);
  Serial.printf("WIFI configured=%d connected=%d IP=%s RSSI=%d attempts=%lu\n",wifiConfigured(),WiFi.status()==WL_CONNECTED,WiFi.localIP().toString().c_str(),WiFi.status()==WL_CONNECTED?WiFi.RSSI():0,(unsigned long)wifiAttempts);
  Serial.printf("TIME UTC=%s valid=%d\n",utc,clockValid());
  Serial.printf("MQTT configured=%d connected=%d remote=%d state=%d attempts=%lu topic=%s\n",brokerConfigured(),mqttReady,remoteEnabled,mqtt.state(),(unsigned long)mqttAttempts,TOPIC_CMD);
  Serial.printf("POLICY mask=%lu auto_pending=%d startup_ready=%d storage_ok=%d persistent_fault=%lu in_flight=%lu lifetime_awg1=%lu lifetime_awg2=%lu lifetime_fail1=%lu lifetime_fail2=%lu reason=%s\n",(unsigned long)policy.mask,autoPending,elapsed(bootAt,STARTUP_MS),storageOK,(unsigned long)policy.fault,(unsigned long)policy.inFlight,(unsigned long)policy.counts[0],(unsigned long)policy.counts[1],(unsigned long)policy.failures[0],(unsigned long)policy.failures[1],policy.reason);
  Serial.printf("CONFIG staged_changes=%d; credentials not displayed\n",configDirty);
  Serial.printf("MEM heap=%u min_heap=%u\n",ESP.getFreeHeap(),ESP.getMinFreeHeap());
  Serial.printf("MAINTENANCE enabled=%d wifi_drops=%lu mqtt_drops=%lu\n",maintenance,(unsigned long)wifiDrops,(unsigned long)mqttDrops);
  memoryReport(false);recoveryReport(false);healthReport(false);otaStatus(false);site.report(health);
  Serial.printf("LAST_EVENT %s\n",lastEvent); Serial.println("===== SUP1 DIAGNOSTICS END =====");
}
void help() {
  Serial.println("Commands: help | version | status | diag | arm | disarm | reset awg1 | reset awg2 | remote on | remote off");
  Serial.println("wifi ssid VALUE | wifi password VALUE | mqtt host VALUE | mqtt user VALUE | mqtt password VALUE");
  Serial.println("config save | config cancel | config clear | reboot | maintenance on | maintenance off");
  Serial.println("lan peer IP KEY | lan clear | lan status (local HMI only, policy off/disarmed)");
  Serial.println("ota status | ota check | ota update | ota acknowledge");
  Serial.println("Config applies on reboot. Target policy (serial and MQTT): policy off | policy awg1 | policy awg2 | policy both; fault clear (local, disarmed).");
  Serial.println("fault status | policy status | recovery on/off/status | health awg1/awg2 IP KEY | health clear awg1/awg2 | health status | watchdog status | memory");
  Serial.println("fan duty 0/50..100 | fan status | sensors status | sensors inventory | sd on/off/status");
  Serial.println("schedule off/0/1/2/auto/status | schedule limits MIN_C MIN_RH SOC1 SOC2 SOLAR1_W SOLAR2_W | schedule sim SOC SOLAR_W LOAD_W (USB only) | schedule sim off");
  Serial.println("MQTT disarm: current boot only; use existing recovery-token policy off for persistent disable. AWG1/both authorization local only.");
}
bool stageValue(const String& s,const char* prefix,char* dest,size_t cap,bool allowEmpty) {
  if(!s.startsWith(prefix)) return false;
  String v=s.substring(strlen(prefix));
  if(v.length()>=cap || (!allowEmpty && v.isEmpty())) { Serial.println("CONFIG_REJECT invalid length"); return true; }
  memset(dest,0,cap); memcpy(dest,v.c_str(),v.length()); configDirty=true; Serial.println("CONFIG staged (value hidden); config save then reboot"); return true;
}
// This interface is local serial configuration only; no relay/control callbacks.
void hmiLanCommand(const String& s){
  if(s=="lan status"){hmiLan.status();return;}
  if(armed||remoteEnabled||autoPending||policy.mask||pulseChannel>=0||otaBlocked()||otaRequested||targetVerifyPending()){Serial.println("HMI_LAN_REJECT disarm, policy off, idle required");return;}
  bool ok=false;
  if(s=="lan clear")ok=hmiLan.clear(1);
  else {char ip[16],key[65],extra;if(sscanf(s.c_str(),"lan peer %15s %64s %c",ip,key,&extra)==2)ok=hmiLan.configure(1,ip,key);memset(key,0,sizeof key);}
  Serial.println(ok?"HMI_LAN QUEUED; wait for SAVED":"HMI_LAN_REJECT syntax or unavailable");
}
void publishHmiLan(){
  static uint32_t last=0;uint32_t now=millis();if(now-last<500)return;last=now;
  suelo::lanproto::Sample s{};s.at=now;s.valid=true;s.fault=feedbackFault||!hardwareOK||!storageOK||!healthStorageOK;
  s.supArmed=armed;s.supRemote=remoteEnabled;s.supMask=uint8_t(policy.mask&3);s.supWatchdog=watchdogOpted;s.supCountsValid=storageOK;
  for(int i=0;i<2;i++){const auto& t=health.t[i];s.supResets[i]=policy.counts[i];bool fresh=health.fresh(i,now);s.supAge[i]=t.seen?uint32_t(now-t.received):UINT32_MAX;
    // 0 unconfigured, 1 waiting/stale, 2 fresh OK, 3 fresh BUSY, 4 fresh RESTART_SAFE.
    s.supHealth[i]=!t.configured?0:!fresh?1:t.state==suphealth::HealthState::OK?2:t.state==suphealth::HealthState::BUSY?3:t.state==suphealth::HealthState::RESTART_SAFE?4:1;}
  site.telemetry(s,health);
  hmiLan.publish(s);
}
void disarmForBoot() {
  autoPending=false; armed=false; remoteEnabled=false; watchdogOpted=false; maintenance=false; revokeRecovery(); invalidateToken();
}
void serialCommand(const String& s) {
  if(s.startsWith("lan ")){hmiLanCommand(s);return;}
  if(s=="help") { help(); return; }
  if(s=="version") { Serial.printf("DEVICE=SUP1 VERSION=%s BUILD=%u\n",VERSION,BUILD); return; }
  if(s=="status" || s=="diag") { printStatus(); return; }
  if(s=="memory"){memoryReport(false);return;}
  if(otaCommand(s,false)||recoveryCommand(s,false)||healthCommand(s,false))return;
  if(!otaBlocked()&&site.command(s,false,health))return;
  if(otaBlocked()&&s!="disarm"&&s!="remote off"&&!(s=="fault clear"&&!otaInstalling)){Serial.println("COMMAND_REJECT ota_interlock");return;}
  if(s=="arm") { if(!hardwareOK || !storageOK || feedbackFault || !elapsed(bootAt,STARTUP_MS) || feedbackActive(0) || feedbackActive(1)) { Serial.println("ARM_REJECT hardware or contact error"); return; } maintenance=false; invalidateToken(); armed=true; statusDirty=true; Serial.println("RESET ARMED for this boot"); return; }
  if(s=="disarm") { disarmForBoot(); Serial.println("DISARMED; any active one-second pulse will finish"); return; }
  if(s=="remote off") { autoPending=false; remoteEnabled=false;watchdogOpted=false;revokeRecovery();invalidateToken(); Serial.println("REMOTE OFF"); return; }
  if(s=="remote on") {
    if(!armed || !brokerConfigured() || !policy.mask || !storageOK || feedbackFault) { Serial.println("REMOTE_REJECT arm, configure MQTT and set target policy first"); return; }
    remoteEnabled=true; invalidateToken(); statusDirty=true; Serial.println("REMOTE ON for this boot"); return;
  }
  if(s=="reset awg1" || s=="reset awg2") { startPulse(s.endsWith("1")?0:1,"SERIAL"); return; }
  if(armed || pulseChannel>=0) { Serial.println("CONFIG/REBOOT requires disarm and no active pulse"); return; }
  const int requestedMask=supcmd::policyMask(s.c_str());
  if(requestedMask>=0) {
    autoPending=false; maintenance=false; remoteEnabled=false;watchdogOpted=false;revokeRecovery();invalidateToken();
    policy.mask=uint32_t(requestedMask);
    Serial.println(savePolicy()?"POLICY saved; reboot to auto-enable or arm and remote on locally":"POLICY save failed"); return;
  }
  if(s=="fault clear") {
    if(!hardwareOK || !storageOK || rawClosed[0] || rawClosed[1] || stableClosed[0] || stableClosed[1] || feedbackActive(0) || feedbackActive(1)) { Serial.println("FAULT_CLEAR_REJECT"); return; }
    if(clearFeedbackFault()) { Serial.println("FAULT cleared; policy OFF; requalify before enabling"); } return;
  }
  if(stageValue(s,"wifi ssid ",staged.ssid,sizeof(staged.ssid),false) || stageValue(s,"wifi password ",staged.wifiPass,sizeof(staged.wifiPass),true) ||
     stageValue(s,"mqtt host ",staged.host,sizeof(staged.host),false) || stageValue(s,"mqtt user ",staged.user,sizeof(staged.user),false) || stageValue(s,"mqtt password ",staged.mqttPass,sizeof(staged.mqttPass),false)) return;
  if(s=="config cancel") { staged=cfg; configDirty=false; Serial.println("CONFIG staging discarded"); return; }
  if(s=="config save") {
    staged.magic=CONFIG_MAGIC;
    if(prefs.begin("sup1",false)) { size_t n=prefs.putBytes("cfg",&staged,sizeof(staged)); prefs.end();
      if(n==sizeof(staged)) { Serial.println("CONFIG saved; reboot to apply"); configDirty=false; return; } }
    Serial.println("CONFIG save failed"); return;
  }
  if(s=="config clear") {
    policy.mask=0; autoPending=false; if(!savePolicy()) { Serial.println("POLICY save failed"); return; }
    if(prefs.begin("sup1",false)) { bool ok=prefs.remove("cfg"); prefs.end(); if(ok) { staged=Config{}; configDirty=false; Serial.println("CONFIG erased; reboot to apply"); return; } }
    Serial.println("CONFIG erase failed"); return;
  }
  if(s=="maintenance on" || s=="maintenance off") {
    maintenance=s.endsWith("on"); invalidateToken(); Serial.println(maintenance?"MAINTENANCE ON for this boot":"MAINTENANCE OFF"); return;
  }
  if(s=="reboot") { outputsOff(); Serial.println("SUP1 rebooting; outputs inactive"); Serial.flush(); ESP.restart(); return; }
  Serial.println("Unknown command; type help");
}
void serviceSerial() {
  for(int budget=0;budget<128 && Serial.available();budget++) {
    char c=char(Serial.read());
    if(c=='\r' || c=='\n') {
      if(lineOverflow) Serial.println("SERIAL_REJECT line too long");
      else if(lineLen) { line[lineLen]=0; supcmd::normalize(line); serialCommand(String(line)); }
      memset(line,0,sizeof(line)); lineLen=0; lineOverflow=false;
      if(pulseChannel>=0) return;
    } else if((unsigned char)c<32 || (unsigned char)c>126) { lineOverflow=true; } else if(!lineOverflow) { if(lineLen<sizeof(line)-1) line[lineLen++]=c; else lineOverflow=true; }
  }
}
void onMessage(char* topic,byte* payload,unsigned int len) {
  if(strcmp(topic,TOPIC_CMD)!=0) return;
  // No publish or GPIO work inside the PubSubClient callback.
  if(commandPending || malformedPending) return;
  if(len==0 || len>=sizeof(pending) || memchr(payload,0,len)) { malformedPending=true; return; }
  for(unsigned i=0;i<len;i++) if(payload[i]<32 || payload[i]>126) { malformedPending=true; return; }
  memcpy(pending,payload,len); pending[len]=0; commandPending=true;
}
void handleRemote() {
  if(malformedPending) { malformedPending=false; rejectRemote("malformed"); }
  if(!commandPending) return;
  commandPending=false;
  supcmd::normalize(pending);
  if(mqttReady && mqtt.connected() && WiFi.status()==WL_CONNECTED && clockValid()) {
    String cmd(pending);
    // Disarm is fail-safe and available to the authenticated MQTT command publisher
    // even without a reset/recovery token. It does not alter persistent policy.
    if(cmd=="disarm"){disarmForBoot();event("REMOTE_DISARM; policy unchanged; disarmed for this boot");return;}
    if(cmd=="memory"){memoryReport(true);return;}
    if(otaCommand(cmd,true)||recoveryCommand(cmd,true)||healthCommand(cmd,true))return;
    if(!otaBlocked()&&site.command(cmd,true,health)){char b[480];site.fields(b,sizeof b,health);mqtt.publish(TOPIC_DIAG,b,false);statusDirty=true;return;}
    if(strcmp(pending,"diag")==0 || strcmp(pending,"status")==0 || strcmp(pending,"version")==0) {
      char d[768];
      snprintf(d,sizeof(d),"device=SUP1 version=%s build=%u uptime_s=%llu reset_reason=%d heap=%u min_heap=%u rssi=%d wifi_attempts=%lu mqtt_attempts=%lu wifi_drops=%lu mqtt_drops=%lu armed=%d remote=%d maintenance=%d mask=%lu fault=%d storage_ok=%d fb1=NC fb2=NC awg1_service_lock=%d contact1=%s contact2=%s lifetime_awg1=%lu lifetime_awg2=%lu lifetime_fail1=%lu lifetime_fail2=%lu in_flight=%lu",VERSION,BUILD,(unsigned long long)(esp_timer_get_time()/1000000),int(esp_reset_reason()),ESP.getFreeHeap(),ESP.getMinFreeHeap(),WiFi.RSSI(),(unsigned long)wifiAttempts,(unsigned long)mqttAttempts,(unsigned long)wifiDrops,(unsigned long)mqttDrops,armed,remoteEnabled,maintenance,(unsigned long)policy.mask,feedbackFault,storageOK,!supcmd::targetAllowed(policy.mask,0),stableClosed[0]?"ACTUATED":"RESTING",stableClosed[1]?"ACTUATED":"RESTING",(unsigned long)policy.counts[0],(unsigned long)policy.counts[1],(unsigned long)policy.failures[0],(unsigned long)policy.failures[1],(unsigned long)policy.inFlight);
      if(!mqtt.publish(TOPIC_DIAG,d,false)) Serial.println("DIAG publish failed");
      memoryReport(true);healthReport(true);otaStatus(true);char b[480];site.fields(b,sizeof b,health);mqtt.publish(TOPIC_DIAG,b,false);return;
    }
    if(strncmp(pending,"reboot ",7)==0) {
      if(otaBlocked() || !maintenance || armed || remoteEnabled || autoPending || policy.mask || feedbackFault || !storageOK || !hardwareOK || configDirty || pulseChannel>=0 || policy.inFlight || !elapsed(bootAt,STARTUP_MS) || feedbackActive(0) || feedbackActive(1)) { rejectRemote("maintenance_interlock"); return; }
      if(!nonce[0] || elapsed(nonceAt,TOKEN_MS) || strcmp(pending+7,nonce)!=0) { rejectRemote("invalid_maintenance_token"); return; }
      invalidateToken(); maintenance=false; outputsOff(); event("REMOTE_REBOOT accepted"); rebootPending=true; return;
    }
  }
  if(strncmp(pending,"reset",5)!=0 || (pending[5] && pending[5]!=' ')) { rejectRemote("unknown_command"); return; }
  const char* token=nullptr; int ch=supcmd::resetTarget(pending,token);
  if(ch<0 || !token || !*token) { rejectRemote("reset_syntax"); return; }
  if(!mqttReady || !mqtt.connected() || WiFi.status()!=WL_CONNECTED || !remoteEnabled || !armed || !clockValid()) { rejectRemote("not_armed_or_offline"); return; }
  if(!supcmd::targetAllowed(policy.mask,ch)) { rejectRemote("target_not_allowed"); return; }
  if(!nonce[0] || elapsed(nonceAt,TOKEN_MS)) { rejectRemote("expired_token"); return; }
  if(strcmp(token,nonce)!=0) { rejectRemote("invalid_token"); return; }
  if(const char* why=pulseBlocker()) { rejectRemote(why); return; }
  // Consume token before energizing. It cannot be reused even if acknowledgement is lost.
  invalidateToken();
  if(!startPulse(ch,"MQTT")) rejectRemote("pulse_start_failed");
}
void publishUpdates() {
  if(!mqttReady || !mqtt.connected()) return;
  if(remoteEnabled && armed && clockValid() && policy.mask && !pulseBlocker()) { if(!nonce[0] || elapsed(nonceAt,TOKEN_MS)) newToken(); }
  else if(!otaBlocked() && maintenance && !armed && !remoteEnabled && !autoPending && !policy.mask && storageOK && hardwareOK && !feedbackFault && !configDirty && !policy.inFlight && elapsed(bootAt,STARTUP_MS) && clockValid() && !rawClosed[0] && !rawClosed[1]) { if(!nonce[0] || elapsed(nonceAt,TOKEN_MS)) newToken(); }
  else if(nonce[0]) invalidateToken();
  if(eventPending) { if(mqtt.publish(TOPIC_EVENT,lastEvent,false)) eventPending=false; }
  if((statusDirty || elapsed(lastStatus,STATUS_MS)) && (!statusAttempted || elapsed(lastStatusTry,1000))) {
    statusAttempted=true; lastStatusTry=millis();
    const char* why=pulseBlocker(); char data[1400];
    uint32_t age=uint32_t(millis()-nonceAt); unsigned long ttl=nonce[0]&&age<TOKEN_MS ? (TOKEN_MS-age)/1000 : 0;
    snprintf(data,sizeof(data),"device=SUP1 version=%s build=%u armed=%d remote=%d ready=%d blocked=%s token=%s ttl_s=%lu awg1_resets=%lu awg2_resets=%lu rejected=%lu mask=%lu fault=%d lifetime_awg1=%lu lifetime_awg2=%lu storage_ok=%d maintenance=%d uptime_s=%llu heap=%u rssi=%d wifi_drops=%lu mqtt_drops=%lu last=%s",VERSION,BUILD,armed,remoteEnabled,!why&&remoteEnabled&&clockValid()&&nonce[0]&&policy.mask,why?why:"NONE",nonce[0]?nonce:"NONE",ttl,(unsigned long)resetCount[0],(unsigned long)resetCount[1],(unsigned long)remoteRejected,(unsigned long)policy.mask,feedbackFault,(unsigned long)policy.counts[0],(unsigned long)policy.counts[1],storageOK,maintenance,(unsigned long long)(esp_timer_get_time()/1000000),ESP.getFreeHeap(),WiFi.RSSI(),(unsigned long)wifiDrops,(unsigned long)mqttDrops,lastEvent);
    size_t used=strlen(data);snprintf(data+used,sizeof(data)-used," ota_state=%s ota_auto=%d ota_candidate=%lu health1=%s health2=%s boot1=%s boot2=%s recovery=%d watchdog=%d",otaState(),0,(unsigned long)otaPoll.candidateBuild(),healthLabel(0),healthLabel(1),suphealth::resultName(health.t[0].result),suphealth::resultName(health.t[1].result),recoveryEnabled,watchdogOpted);
    used=strlen(data);if(used+1<sizeof data){data[used++]=' ';site.fields(data+used,sizeof(data)-used,health);}
    if(mqtt.publish(TOPIC_STATUS,data,true)) { statusDirty=false; lastStatus=millis(); }
  }
}
void loseSession() {
  if(mqttReady) { mqttDrops++; Serial.println("MQTT disconnected; previous token invalidated"); }
  mqttReady=false; invalidateToken();revokeRecovery();watchdogOpted=false; commandPending=false; malformedPending=false;
  // Abrupt close preserves broker Last Will behavior (offline).
  tls.stop();if(mqttTlsOwned){suelo::HttpsTransport::mqttReleased();mqttTlsOwned=false;}
}
void serviceNetwork() {
  if(!wifiConfigured()) return;
  if(WiFi.status()!=WL_CONNECTED) {
    if(wifiWasUp || mqttReady) { health.disconnect();wifiWasUp=false; wifiDrops++; loseSession(); Serial.println("WIFI disconnected"); }
    if(!wifiAttempted || elapsed(lastWiFiTry,20000)) { wifiAttempted=true; lastWiFiTry=millis(); wifiAttempts++; WiFi.begin(cfg.ssid,cfg.wifiPass); Serial.printf("WIFI connecting attempt=%lu\n",(unsigned long)wifiAttempts); }
    return;
  }
  if(!wifiWasUp) { wifiWasUp=true; Serial.printf("WIFI connected IP=%s RSSI=%d\n",WiFi.localIP().toString().c_str(),WiFi.RSSI()); configTime(0,0,"pool.ntp.org","time.google.com"); mqttAttempted=false; }
  if(!brokerConfigured() || !clockValid()) { if(mqttReady) loseSession(); return; }
  if(suelo::HttpsTransport::mqttPauseRequested()||otaInstalling){
    if(mqttReady&&mqtt.connected()){mqtt.publish(TOPIC_AVAIL,"offline",true);mqtt.disconnect();}
    if(mqttReady||mqttTlsOwned)loseSession();
    mqttAttempted=false;return;
  }
  if(!mqtt.connected()) {
    if(mqttReady||mqttTlsOwned) loseSession();
    if(mqttAttempted && !elapsed(lastMqttTry,15000)) return;
    if(!suelo::HttpsTransport::tryAcquireMqtt())return;
    mqttTlsOwned=true; mqttAttempted=true; lastMqttTry=millis(); mqttAttempts++; invalidateToken();
    tls.stop(); tls.setCACert(BROKER_CA); tls.setHandshakeTimeout(8);
    bool ok=mqtt.connect(clientId,cfg.user,cfg.mqttPass,TOPIC_AVAIL,1,true,"offline",true);
    suelo::HttpsTransport::release();
    if(!ok) { Serial.printf("MQTT connect failed state=%d\n",mqtt.state()); loseSession(); return; }
    if(!mqtt.subscribe(TOPIC_CMD,1) || !mqtt.publish(TOPIC_AVAIL,"online",true)) { loseSession(); return; }
    mqttReady=true; Serial.println("MQTT connected (TLS); command subscription requested");
    statusDirty=true;
  }
  if(!mqtt.loop()) { loseSession(); return; }
  handleRemote();
  if(rebootPending) {
    outputsOff(); mqtt.publish(TOPIC_EVENT,"REMOTE_REBOOT accepted",false); mqtt.publish(TOPIC_AVAIL,"offline",true); mqtt.disconnect(); tls.stop(); Serial.flush(); ESP.restart(); return;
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
  policy.reason[sizeof(policy.reason)-1]=0;
  if(policy.magic!=0x53555033 || policy.mask>3 || policy.inFlight>2) storageOK=false;
  if(policy.inFlight) { policy.fault=1; snprintf(policy.reason,sizeof(policy.reason),"interrupted reset; inspect target"); if(storageOK) savePolicy(); }
  feedbackFault=policy.fault!=0; sampleFeedback();
  autoPending=storageOK && !feedbackFault && policy.mask!=0;
  if(cfg.magic!=CONFIG_MAGIC) cfg=Config{};
  cfg.ssid[sizeof(cfg.ssid)-1]=0; cfg.wifiPass[sizeof(cfg.wifiPass)-1]=0; cfg.host[sizeof(cfg.host)-1]=0; cfg.user[sizeof(cfg.user)-1]=0; cfg.mqttPass[sizeof(cfg.mqttPass)-1]=0;
  staged=cfg;
  uint64_t mac=ESP.getEfuseMac(); snprintf(clientId,sizeof(clientId),"suelo-sup1-%012llx",(unsigned long long)(mac&0xffffffffffffULL));
  WiFi.persistent(false); WiFi.mode(WIFI_STA); WiFi.setAutoReconnect(false);
  mqtt.setServer(cfg.host,8883); mqtt.setCallback(onMessage); mqtt.setKeepAlive(30); mqtt.setSocketTimeout(5);
  if(!mqtt.setBufferSize(1536)) { hardwareOK=false; Serial.println("MQTT buffer allocation failed; reset disabled"); }
  recoveryLoad();healthStorageOK=health.load();
  if(!hmiLan.begin("SUP1",VERSION,BUILD))Serial.println("HMI LAN unavailable; supervisor control unchanged");
  otaRestore();
  if(otaBlocked())autoPending=false;
  otaPoll.enable(false);
  otaReady=suelo::HttpsTransport::begin()&&otaPoll.begin("SUP1",VERSION,BUILD,otaOnline,otaClock)&&otaInstaller.begin();
  if(!otaReady)Serial.println("OTA unavailable; verify dual application partition scheme and heap");
  site.begin();
  Serial.printf("\nSUELO SUP1(r2) | %s | build=%u | INTEGRATION CANDIDATE\n",VERSION,BUILD);
  Serial.println("RESET OUTPUTS INACTIVE; startup guard; watchdog OFF by default"); help(); printStatus();
}
void loop() {
  finishPulse();
  // Timer task independently releases the output even if the Arduino loop stalls.
  if(pulseChannel>=0) { delay(1); return; }
  serviceSerial();
  serviceOta();
  if(autoPending && !otaBlocked() && elapsed(bootAt,STARTUP_MS) && mqttReady && mqtt.connected() && WiFi.status()==WL_CONNECTED && clockValid() && hardwareOK && storageOK && !feedbackFault && !rawClosed[0] && !rawClosed[1]) {
    autoPending=false; maintenance=false; armed=true; remoteEnabled=true; invalidateToken(); event("AUTO_ARM persistent policy active");
  }
  if(pulseChannel<0) serviceNetwork();
  if(pulseChannel<0) serviceHealth();
  if(pulseChannel<0){
    site.sensors();
    if(!otaBlocked()&&!otaCheckPending&&!maintenance){site.schedule(health);site.log(health);}
    if(!otaBlocked()&&!otaRequested)publishHmiLan();
  }
  delay(2);
}
