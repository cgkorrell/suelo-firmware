/* SUELO SUP1 v0.4.0 | build 40001 | supervised bench qualification
 * ESP32 Dev Module, Arduino-ESP32 3.3.x; PubSubClient 2.8
 * Outputs GPIO21/25: active HIGH relay interface; external inactive bias required.
 * No automatic resets. No AWG compressor commands. Reset is not an emergency stop.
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

constexpr char VERSION[] = "0.4.0";
constexpr unsigned BUILD = 40001;
constexpr gpio_num_t PINS[] = {GPIO_NUM_21, GPIO_NUM_25};
constexpr gpio_num_t FB[] = {GPIO_NUM_32, GPIO_NUM_33};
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
  cycleBad=true; if(pulseChannel>=0) { outputsOff(); pulseDone.store(true); } armed=false; remoteEnabled=false; invalidateToken();
  if (!feedbackFault) {
    feedbackFault=true; autoPending=false;
    char msg[120]; snprintf(msg,sizeof(msg),"[SUP1] CONTACT_FAULT target=%s reason=%s; local fault clear required",TARGETS[ch],reason); event(msg); policy.fault=1; snprintf(policy.reason,sizeof(policy.reason),"%s",msg);
    // Defer flash writes until outputs are released.
    if(pulseChannel<0) savePolicy();
  }
}
void sampleFeedback() {
  uint32_t now=millis();
  for(int i=0;i<2;i++) {
    bool raw=gpio_get_level(FB[i])==0;
    if(raw!=rawClosed[i]) { rawClosed[i]=raw; rawAt[i]=now; }
    if(raw!=stableClosed[i] && elapsed(rawAt[i],DEBOUNCE_MS)) {
      stableClosed[i]=raw;
      Serial.printf("[SUP1] %s CONTACT %s\n",TARGETS[i],raw?"CLOSED":"OPEN");
      if(i==pulseChannel && !releasing && raw && closeLatency[i]<0) {
        closeLatency[i]=int32_t((esp_timer_get_time()-pulseStartUs)/1000); closedAt=now;
        Serial.printf("[SUP1] %s close_latency_ms=%ld\n",TARGETS[i],(long)closeLatency[i]);
      }
      if(i==pulseChannel && releasing && !raw && closeLatency[i]>=0) {
        openLatency[i]=int32_t(now-releaseAt); closedDuration[i]=int32_t(now-closedAt);
        Serial.printf("[SUP1] %s open_latency_ms=%ld closed_ms=%ld\n",TARGETS[i],(long)openLatency[i],(long)closedDuration[i]);
      }
    }
    if(i!=pulseChannel && stableClosed[i]) latchFeedback("unexpected_closed",i);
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
    if(esp_timer_get_time()-pulseStartUs>=int64_t(SETTLE_MS)*1000 && !stableClosed[ch]) latchFeedback("failed_to_close_or_hold",ch);
    return;
  }
  if(!elapsed(releaseAt,SETTLE_MS)) return;
  if(stableClosed[ch] || rawClosed[ch]) latchFeedback("failed_to_open",ch);
  if(closeLatency[ch]<0 || openLatency[ch]<0) latchFeedback("missing_transition",ch);
  pulseChannel=-1; releasing=false; lastPulseEnd=millis(); hasPulsed=true;
  resetCount[ch]++;
  if(cycleBad) { failed[ch]++; policy.failures[ch]++; } else passed[ch]++;
  policy.counts[ch]++; policy.inFlight=0;
  if(!savePolicy()) { armed=false; remoteEnabled=false; cycleBad=true; invalidateToken(); }
  char msg[150]; snprintf(msg,sizeof(msg),"[SUP1] RESET_PULSE_COMPLETE target=%s result=%s close_ms=%ld open_ms=%ld target_boot=UNVERIFIED",TARGETS[ch],cycleBad?"FAIL":"PASS",(long)closeLatency[ch],(long)openLatency[ch]); event(msg);
}
const char* pulseBlocker() {
  if (!storageOK) return "storage_fault";
  if (!elapsed(bootAt,STARTUP_MS)) return "startup_delay";
  if (!hardwareOK) return "hardware_init_failed";
  if (feedbackFault || gpio_get_level(FB[0])==0 || gpio_get_level(FB[1])==0) return "feedback_fault_or_contact_closed";
  if (!armed) return "disarmed";
  if (pulseChannel>=0) return "busy";
  if (hasPulsed && !elapsed(lastPulseEnd,COOLDOWN_MS)) return "cooldown";
  return nullptr;
}
bool startPulse(int ch, const char* source) {
  if (ch<0 || ch>1) return false;
  if (const char* why=pulseBlocker()) { Serial.printf("RESET_REJECT reason=%s\n",why); return false; }
  invalidateToken(); outputsOff();
  policy.inFlight=ch+1;
  if(!savePolicy()) { armed=false; remoteEnabled=false; return false; }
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
void printStatus() {
  char utc[32]="UNSYNCED"; if(clockValid()) { time_t now=time(nullptr); struct tm t; gmtime_r(&now,&t); strftime(utc,sizeof(utc),"%FT%TZ",&t); }
  Serial.println("===== SUP1 DIAGNOSTICS BEGIN =====");
  Serial.printf("DEVICE=SUP1 VERSION=%s BUILD=%u RESET=%d UPTIME_MS=%lu\n",VERSION,BUILD,int(esp_reset_reason()),(unsigned long)(esp_timer_get_time()/1000));
  Serial.printf("RELAY awg1_gpio=21 awg2_gpio=25 active=%d hardware_ok=%d armed=%d active_target=%s pulse_ms=%lu cooldown_ms=%lu\n",ACTIVE,hardwareOK,armed,pulseChannel<0?"NONE":TARGETS[pulseChannel],(unsigned long)PULSE_MS,(unsigned long)COOLDOWN_MS);
  Serial.printf("FEEDBACK fault_latched=%d settle_ms=%lu debounce_ms=%lu\n",feedbackFault,(unsigned long)SETTLE_MS,(unsigned long)DEBOUNCE_MS);
  for(int i=0;i<2;i++) Serial.printf("CONTACT target=%s gpio=%d commanded=%s raw=%s stable=%s passed=%lu failed=%lu close_ms=%ld open_ms=%ld closed_ms=%ld\n",TARGETS[i],int(FB[i]),pulseChannel==i&&!releasing?"ON":"OFF",gpio_get_level(FB[i])==0?"CLOSED":"OPEN",stableClosed[i]?"CLOSED":"OPEN",(unsigned long)passed[i],(unsigned long)failed[i],(long)closeLatency[i],(long)openLatency[i],(long)closedDuration[i]);
  Serial.printf("RESET_COUNT AWG1=%lu AWG2=%lu remote_rejected=%lu\n",(unsigned long)resetCount[0],(unsigned long)resetCount[1],(unsigned long)remoteRejected);
  Serial.printf("WIFI configured=%d connected=%d IP=%s RSSI=%d attempts=%lu\n",wifiConfigured(),WiFi.status()==WL_CONNECTED,WiFi.localIP().toString().c_str(),WiFi.status()==WL_CONNECTED?WiFi.RSSI():0,(unsigned long)wifiAttempts);
  Serial.printf("TIME UTC=%s valid=%d\n",utc,clockValid());
  Serial.printf("MQTT configured=%d connected=%d remote=%d state=%d attempts=%lu topic=%s\n",brokerConfigured(),mqttReady,remoteEnabled,mqtt.state(),(unsigned long)mqttAttempts,TOPIC_CMD);
  Serial.printf("POLICY mask=%lu auto_pending=%d startup_ready=%d storage_ok=%d persistent_fault=%lu in_flight=%lu lifetime_awg1=%lu lifetime_awg2=%lu lifetime_fail1=%lu lifetime_fail2=%lu reason=%s\n",(unsigned long)policy.mask,autoPending,elapsed(bootAt,STARTUP_MS),storageOK,(unsigned long)policy.fault,(unsigned long)policy.inFlight,(unsigned long)policy.counts[0],(unsigned long)policy.counts[1],(unsigned long)policy.failures[0],(unsigned long)policy.failures[1],policy.reason);
  Serial.printf("CONFIG staged_changes=%d; credentials not displayed\n",configDirty);
  Serial.printf("MEM heap=%u min_heap=%u\n",ESP.getFreeHeap(),ESP.getMinFreeHeap());
  Serial.printf("MAINTENANCE enabled=%d wifi_drops=%lu mqtt_drops=%lu\n",maintenance,(unsigned long)wifiDrops,(unsigned long)mqttDrops);
  Serial.printf("LAST_EVENT %s\n",lastEvent); Serial.println("===== SUP1 DIAGNOSTICS END =====");
}
void help() {
  Serial.println("Commands: help | version | status | diag | arm | disarm | reset awg1 | reset awg2 | remote on | remote off");
  Serial.println("wifi ssid VALUE | wifi password VALUE | mqtt host VALUE | mqtt user VALUE | mqtt password VALUE");
  Serial.println("config save | config cancel | config clear | reboot | maintenance on | maintenance off");
  Serial.println("Config applies on reboot. Persistent remote policy is opt-in. policy awg2 | policy awg1 | policy both | policy off | fault clear (local, disarmed).");
}
bool stageValue(const String& s,const char* prefix,char* dest,size_t cap,bool allowEmpty) {
  if(!s.startsWith(prefix)) return false;
  String v=s.substring(strlen(prefix));
  if(v.length()>=cap || (!allowEmpty && v.isEmpty())) { Serial.println("CONFIG_REJECT invalid length"); return true; }
  memset(dest,0,cap); memcpy(dest,v.c_str(),v.length()); configDirty=true; Serial.println("CONFIG staged (value hidden); config save then reboot"); return true;
}
void serialCommand(const String& s) {
  if(s=="help") { help(); return; }
  if(s=="version") { Serial.printf("DEVICE=SUP1 VERSION=%s BUILD=%u\n",VERSION,BUILD); return; }
  if(s=="status" || s=="diag") { printStatus(); return; }
  if(s=="arm") { if(!hardwareOK || !storageOK || feedbackFault || !elapsed(bootAt,STARTUP_MS) || gpio_get_level(FB[0])==0 || gpio_get_level(FB[1])==0) { Serial.println("ARM_REJECT hardware or contact error"); return; } maintenance=false; invalidateToken(); armed=true; statusDirty=true; Serial.println("RESET ARMED for this boot"); return; }
  if(s=="disarm") { autoPending=false; armed=false; remoteEnabled=false; invalidateToken(); Serial.println("DISARMED; any active one-second pulse will finish"); return; }
  if(s=="remote off") { autoPending=false; remoteEnabled=false; invalidateToken(); Serial.println("REMOTE OFF"); return; }
  if(s=="remote on") {
    if(!armed || !brokerConfigured() || !policy.mask || !storageOK || feedbackFault) { Serial.println("REMOTE_REJECT arm, configure MQTT and set target policy first"); return; }
    remoteEnabled=true; invalidateToken(); statusDirty=true; Serial.println("REMOTE ON for this boot"); return;
  }
  if(s=="reset awg1" || s=="reset awg2") { startPulse(s.endsWith("1")?0:1,"SERIAL"); return; }
  if(armed || pulseChannel>=0) { Serial.println("CONFIG/REBOOT requires disarm and no active pulse"); return; }
  if(s=="policy off" || s=="policy awg1" || s=="policy awg2" || s=="policy both") {
    autoPending=false; maintenance=false; remoteEnabled=false; invalidateToken();
    policy.mask=s=="policy off"?0:s=="policy awg1"?1:s=="policy awg2"?2:3;
    Serial.println(savePolicy()?"POLICY saved; reboot to auto-enable or arm and remote on locally":"POLICY save failed"); return;
  }
  if(s=="fault clear") {
    if(!hardwareOK || !storageOK || rawClosed[0] || rawClosed[1] || stableClosed[0] || stableClosed[1] || gpio_get_level(FB[0])==0 || gpio_get_level(FB[1])==0) { Serial.println("FAULT_CLEAR_REJECT"); return; }
    policy.fault=0; policy.inFlight=0; policy.mask=0; policy.reason[0]=0; autoPending=false;
    if(savePolicy()) { feedbackFault=false; Serial.println("FAULT cleared; policy OFF; requalify before enabling"); } return;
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
      else if(lineLen) { line[lineLen]=0; serialCommand(String(line)); }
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
  memcpy(pending,payload,len); pending[len]=0; commandPending=true;
}
void handleRemote() {
  if(malformedPending) { malformedPending=false; rejectRemote("malformed"); }
  if(!commandPending) return;
  commandPending=false;
  if(mqttReady && mqtt.connected() && WiFi.status()==WL_CONNECTED && clockValid()) {
    if(strcmp(pending,"diag")==0 || strcmp(pending,"status")==0 || strcmp(pending,"version")==0) {
      char d[768];
      snprintf(d,sizeof(d),"device=SUP1 version=%s build=%u uptime_s=%llu reset_reason=%d heap=%u min_heap=%u rssi=%d wifi_attempts=%lu mqtt_attempts=%lu wifi_drops=%lu mqtt_drops=%lu armed=%d remote=%d maintenance=%d mask=%lu fault=%d storage_ok=%d contact1=%s contact2=%s lifetime_awg1=%lu lifetime_awg2=%lu lifetime_fail1=%lu lifetime_fail2=%lu in_flight=%lu",VERSION,BUILD,(unsigned long long)(esp_timer_get_time()/1000000),int(esp_reset_reason()),ESP.getFreeHeap(),ESP.getMinFreeHeap(),WiFi.RSSI(),(unsigned long)wifiAttempts,(unsigned long)mqttAttempts,(unsigned long)wifiDrops,(unsigned long)mqttDrops,armed,remoteEnabled,maintenance,(unsigned long)policy.mask,feedbackFault,storageOK,stableClosed[0]?"CLOSED":"OPEN",stableClosed[1]?"CLOSED":"OPEN",(unsigned long)policy.counts[0],(unsigned long)policy.counts[1],(unsigned long)policy.failures[0],(unsigned long)policy.failures[1],(unsigned long)policy.inFlight);
      if(!mqtt.publish(TOPIC_DIAG,d,false)) Serial.println("DIAG publish failed"); return;
    }
    if(strncmp(pending,"reboot ",7)==0) {
      if(!maintenance || armed || remoteEnabled || autoPending || policy.mask || feedbackFault || !storageOK || !hardwareOK || configDirty || pulseChannel>=0 || policy.inFlight || !elapsed(bootAt,STARTUP_MS) || gpio_get_level(FB[0])==0 || gpio_get_level(FB[1])==0) { rejectRemote("maintenance_interlock"); return; }
      if(!nonce[0] || elapsed(nonceAt,TOKEN_MS) || strcmp(pending+7,nonce)!=0) { rejectRemote("invalid_maintenance_token"); return; }
      invalidateToken(); maintenance=false; outputsOff(); event("REMOTE_REBOOT accepted"); rebootPending=true; return;
    }
  }
  if(!mqttReady || !mqtt.connected() || WiFi.status()!=WL_CONNECTED || !remoteEnabled || !armed || !clockValid()) { rejectRemote("not_armed_or_offline"); return; }
  if(!nonce[0] || elapsed(nonceAt,TOKEN_MS)) { rejectRemote("expired_token"); return; }
  int ch=-1; char expected[80];
  for(int i=0;i<2;i++) { snprintf(expected,sizeof(expected),"reset %s %s",TARGETS[i],nonce); if(strcmp(pending,expected)==0) ch=i; }
  if(ch<0) { rejectRemote("invalid_command_or_token"); return; }
  if(!(policy.mask & (1u<<ch))) { rejectRemote("target_not_allowed"); return; }
  if(const char* why=pulseBlocker()) { rejectRemote(why); return; }
  // Consume token before energizing. It cannot be reused even if acknowledgement is lost.
  invalidateToken();
  if(!startPulse(ch,"MQTT")) rejectRemote("pulse_start_failed");
}
void publishUpdates() {
  if(!mqttReady || !mqtt.connected()) return;
  if(remoteEnabled && armed && clockValid() && policy.mask && !pulseBlocker()) { if(!nonce[0] || elapsed(nonceAt,TOKEN_MS)) newToken(); }
  else if(maintenance && !armed && !remoteEnabled && !autoPending && !policy.mask && storageOK && hardwareOK && !feedbackFault && !configDirty && !policy.inFlight && elapsed(bootAt,STARTUP_MS) && clockValid() && !rawClosed[0] && !rawClosed[1]) { if(!nonce[0] || elapsed(nonceAt,TOKEN_MS)) newToken(); }
  else if(nonce[0]) invalidateToken();
  if(eventPending) { if(mqtt.publish(TOPIC_EVENT,lastEvent,false)) eventPending=false; }
  if((statusDirty || elapsed(lastStatus,STATUS_MS)) && (!statusAttempted || elapsed(lastStatusTry,1000))) {
    statusAttempted=true; lastStatusTry=millis();
    const char* why=pulseBlocker(); char data[800];
    uint32_t age=uint32_t(millis()-nonceAt); unsigned long ttl=nonce[0]&&age<TOKEN_MS ? (TOKEN_MS-age)/1000 : 0;
    snprintf(data,sizeof(data),"device=SUP1 version=%s build=%u armed=%d remote=%d ready=%d blocked=%s token=%s ttl_s=%lu awg1_resets=%lu awg2_resets=%lu rejected=%lu mask=%lu fault=%d lifetime_awg1=%lu lifetime_awg2=%lu storage_ok=%d maintenance=%d uptime_s=%llu heap=%u rssi=%d wifi_drops=%lu mqtt_drops=%lu last=%s",VERSION,BUILD,armed,remoteEnabled,!why&&remoteEnabled&&clockValid()&&nonce[0]&&policy.mask,why?why:"NONE",nonce[0]?nonce:"NONE",ttl,(unsigned long)resetCount[0],(unsigned long)resetCount[1],(unsigned long)remoteRejected,(unsigned long)policy.mask,feedbackFault,(unsigned long)policy.counts[0],(unsigned long)policy.counts[1],storageOK,maintenance,(unsigned long long)(esp_timer_get_time()/1000000),ESP.getFreeHeap(),WiFi.RSSI(),(unsigned long)wifiDrops,(unsigned long)mqttDrops,lastEvent);
    if(mqtt.publish(TOPIC_STATUS,data,true)) { statusDirty=false; lastStatus=millis(); }
  }
}
void loseSession() {
  if(mqttReady) { mqttDrops++; Serial.println("MQTT disconnected; previous token invalidated"); }
  mqttReady=false; invalidateToken(); commandPending=false; malformedPending=false;
  // Abrupt close preserves broker Last Will behavior (offline).
  tls.stop();
}
void serviceNetwork() {
  if(!wifiConfigured()) return;
  if(WiFi.status()!=WL_CONNECTED) {
    if(wifiWasUp || mqttReady) { wifiWasUp=false; wifiDrops++; loseSession(); Serial.println("WIFI disconnected"); }
    if(!wifiAttempted || elapsed(lastWiFiTry,20000)) { wifiAttempted=true; lastWiFiTry=millis(); wifiAttempts++; WiFi.begin(cfg.ssid,cfg.wifiPass); Serial.printf("WIFI connecting attempt=%lu\n",(unsigned long)wifiAttempts); }
    return;
  }
  if(!wifiWasUp) { wifiWasUp=true; Serial.printf("WIFI connected IP=%s RSSI=%d\n",WiFi.localIP().toString().c_str(),WiFi.RSSI()); configTime(0,0,"pool.ntp.org","time.google.com"); mqttAttempted=false; }
  if(!brokerConfigured() || !clockValid()) { if(mqttReady) loseSession(); return; }
  if(!mqtt.connected()) {
    if(mqttReady) loseSession();
    if(mqttAttempted && !elapsed(lastMqttTry,15000)) return;
    mqttAttempted=true; lastMqttTry=millis(); mqttAttempts++; invalidateToken();
    tls.stop(); tls.setCACert(BROKER_CA); tls.setHandshakeTimeout(8);
    bool ok=mqtt.connect(clientId,cfg.user,cfg.mqttPass,TOPIC_AVAIL,1,true,"offline",true);
    if(!ok) { Serial.printf("MQTT connect failed state=%d\n",mqtt.state()); tls.stop(); return; }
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
  for(int i=0;i<2;i++) { pinMode(int(FB[i]),INPUT_PULLUP); rawClosed[i]=stableClosed[i]=gpio_get_level(FB[i])==0; rawAt[i]=millis(); }
  if(prefs.begin("sup1",true)) {
    if(prefs.getBytesLength("cfg")==sizeof(cfg)) prefs.getBytes("cfg",&cfg,sizeof(cfg));
    size_t n=prefs.getBytesLength("policy");
    if(n && (n!=sizeof(policy) || prefs.getBytes("policy",&policy,sizeof(policy))!=sizeof(policy))) storageOK=false;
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
  if(!mqtt.setBufferSize(1024)) { hardwareOK=false; Serial.println("MQTT buffer allocation failed; reset disabled"); }
  Serial.printf("\nSUELO SUP1 | %s | build=%u | BENCH QUALIFICATION\n",VERSION,BUILD);
  Serial.println("RESET OUTPUTS INACTIVE; startup guard; no automatic target resets"); help(); printStatus();
}
void loop() {
  finishPulse();
  // Timer task independently releases the output even if the Arduino loop stalls.
  if(pulseChannel>=0) { delay(1); return; }
  serviceSerial();
  if(autoPending && elapsed(bootAt,STARTUP_MS) && mqttReady && mqtt.connected() && WiFi.status()==WL_CONNECTED && clockValid() && hardwareOK && storageOK && !feedbackFault && !rawClosed[0] && !rawClosed[1]) {
    autoPending=false; maintenance=false; armed=true; remoteEnabled=true; invalidateToken(); event("AUTO_ARM persistent policy active");
  }
  if(pulseChannel<0) serviceNetwork();
  delay(2);
}
