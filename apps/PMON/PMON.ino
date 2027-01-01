/*
  SUELO Resiliente — Dual Victron + Zetawale, persistent microSD queue
  Firmware: 0.1.5 | Build: 10501 | 2026-12-31
  Version reference: PmonVersion.h (authoritative; keep this comment synchronized).
  Arduino IDE; target: classic ESP32 DevKit (ESP32-D0WD-V3)

  UART1 RX GPIO26 -> ADuM1201 isolated output (southeast MPPT)
  UART0 RX GPIO27 -> ADuM1201 isolated output (southwest MPPT); no wire move from v1.6.3
  UART0 TX GPIO1 -> onboard USB-UART diagnostic console at 19200 baud
  UART1 idle/unconnected TX moved to GPIO25 (avoid UART1 default TX=GPIO27)
  SD SPI: CS 13, SCK 18, MISO 19, MOSI 23 (ESP32 side only)
  Zetawale read-only signal input: GPIO32 via tested 2N3904 interface
  Hardware UART2 RX GPIO16 / TX GPIO17 -> 3.3V auto-direction RS485 for EP48100 BMS

  Field telemetry: shared SD journal and receiver v5, 60-second samples.
  Legacy /queue.log and checkpoint files are retained, not read or uploaded.
  Read-only authenticated local power telemetry to SUP1 and HMI1.

  UART0 receives USB commands only during boot setup, then hardware SW Victron.
  SoftwareSerial is not required.
  UART0 is used as a combined SW receiver + diagnostic output at 19200 baud.
  Arduino Serial Monitor at 19200; ROM boot lines may still be 115200.
  Receiver v5 required for PMON cloud uploads. Wi-Fi/MQTT credentials remain in NVS.
*/

#include <Arduino.h>
#include <HardwareSerial.h>
#include <WiFi.h>
#include <Preferences.h>
#include <time.h>
#include "ZetawaleProbe.h"
#include "EP48100Monitor.h"  // Includes EP48100Pace.h
#include "PmonSoc.h"

#include <SueloCore.h>
#include <services/ConnectivityService.h>
#include <services/AwgMqttService.h>
#include <services/AwgLanService.h>
#include <services/SdService.h>
#include <services/GoogleSheetsService.h>
#include <services/HttpsTransport.h>
#include <services/OtaManifest.h>
#include <services/GithubRoots.h>
#include <config/OTAConfig.h>
#include <esp_random.h>
#include <services/OtaInstaller.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>
#include "PmonVersion.h"
static suelo::ConnectivityService net;
static suelo::AwgMqttService mqtt;
static suelo::AwgLanService pmonLan;
static suelo::SdService fieldSd;
static suelo::GoogleSheetsService cloud;
static bool cloudReady=false,cloudWanted=false;
static uint32_t lastFieldSample=0;
static suelo::OtaInstaller otaInstaller;
static bool networkReady=false, otaReady=false, otaCheckPending=false, otaInstallRequested=false, otaInstalling=false;
static bool otaWorker=false;
static std::atomic<bool> otaDone{false};
static std::atomic<uint8_t> otaState{0};
static std::atomic<uint32_t> otaCandidate{0};
static std::atomic<int> otaHttp{0};
static TaskHandle_t acquisitionTask=nullptr;
static uint32_t otaRequestAt=0, lastMqttSnapshot=0;


constexpr int PIN_VIC_SE_RX = 26;
constexpr int PIN_VIC_SW_RX = 27;   // UART0 RX input, existing SW isolator output
constexpr int PIN_USB_DIAG_TX = 1; // UART0 TX to onboard USB-UART bridge
constexpr int PIN_VIC_SE_TX_UNUSED = 25; // UART1 TX idle; leave GPIO25 UNWIRED
constexpr uint32_t VE_DIRECT_BAUD = 19200;
constexpr int PIN_BMS_RX = 16;   // RS485 transceiver TXD -> ESP32 RX
constexpr int PIN_BMS_TX = 17;   // ESP32 TX -> RS485 transceiver RXD
constexpr int SD_CS = 13, SD_SCK = 18, SD_MISO = 19, SD_MOSI = 23;
constexpr uint32_t STALE_MS=10000;

HardwareSerial SerialVictronSE(1);
// UART0 (Serial) receives southwest VE.Direct on GPIO27 and prints USB diagnostics on GPIO1.
// Do NOT create a second HardwareSerial(0) object: it would compete with Serial.
// Hardware UART2 belongs exclusively to ExpertPower BMS.
HardwareSerial batteryUart(2);
ep48100::Monitor battery(batteryUart, 1);
SemaphoreHandle_t batteryMutex = nullptr;
bool batteryPollReady = false;
SemaphoreHandle_t dataMutex = nullptr;

struct VictronData {
  String pid = "";
  String serialNumber = "";
  float batteryVoltage = 0;
  float chargeCurrent = 0;
  float pvVoltage = 0;
  int pvPower = 0;
  int chargerState = -1;
  int mpptState = -1;
  int errorCode = -1;
  float yieldToday = 0;
  float yieldTotal = 0;
  String relay = "";
  String load = "";
  uint32_t lastValidFrame = 0;
  uint32_t validFrames = 0;
  uint32_t invalidFrames = 0;
};

struct VictronParser {
  enum State : uint8_t {
    WAIT_CR, WAIT_LF, READ_NAME, READ_VALUE, READ_CHECKSUM, SKIP_HEX
  };
  State state = WAIT_CR;
  State resumeState = WAIT_CR;
  uint8_t checksum = 0;
  char fieldName[32] = {};
  char fieldValue[128] = {};
  size_t nameLen = 0;
  size_t valueLen = 0;
  bool hasFields = false;
  VictronData pending;
  VictronData latest;
};

VictronParser controllerSE, controllerSW;
bool sdReady = false;

// -------------------- VE.DIRECT TEXT PARSER --------------------
void parseField(VictronData &d, const String &line) {
  int tab = line.indexOf('\t');
  if (tab < 0) return;
  String key = line.substring(0, tab);
  String value = line.substring(tab + 1);
  if (key == "PID") d.pid = value;
  else if (key == "SER#") d.serialNumber = value;
  else if (key == "V") d.batteryVoltage = value.toFloat() / 1000.0f;
  else if (key == "I") d.chargeCurrent = value.toFloat() / 1000.0f;
  else if (key == "VPV") d.pvVoltage = value.toFloat() / 1000.0f;
  else if (key == "PPV") d.pvPower = value.toInt();
  else if (key == "CS") d.chargerState = value.toInt();
  else if (key == "MPPT") d.mpptState = value.toInt();
  else if (key == "ERR") d.errorCode = value.toInt();
  else if (key == "H19") d.yieldTotal = value.toFloat() / 100.0f;
  else if (key == "H20") d.yieldToday = value.toFloat() / 100.0f;
  else if (key == "Relay") d.relay = value;
  else if (key == "LOAD") d.load = value;
}

void resetFrame(VictronParser &p) {
  p.state = VictronParser::WAIT_CR;
  p.checksum = 0;
  p.nameLen = 0;
  p.valueLen = 0;
  p.hasFields = false;
}

void beginFrame(VictronParser &p) {
  p.checksum = 0x0D + 0x0A;
  p.pending = p.latest; // Retain fields from other valid TEXT blocks.
  p.nameLen = 0;
  p.valueLen = 0;
  p.hasFields = false;
  p.state = VictronParser::READ_NAME;
}

void processByte(VictronParser &p, uint8_t c) {
  if (p.state == VictronParser::SKIP_HEX) {
    if (c == '\n') p.state = p.resumeState;
    return;
  }
  if (c == ':' && p.state != VictronParser::READ_CHECKSUM) {
    p.resumeState = p.state;
    p.state = VictronParser::SKIP_HEX;
    return;
  }
  switch (p.state) {
    case VictronParser::WAIT_CR:
      if (c == '\r') p.state = VictronParser::WAIT_LF;
      break;
    case VictronParser::WAIT_LF:
      if (c == '\n') beginFrame(p);
      else if (c != '\r') p.state = VictronParser::WAIT_CR;
      break;
    case VictronParser::READ_NAME:
      p.checksum += c;
      if (c == '\t') {
        p.fieldName[p.nameLen] = '\0';
        if (strcmp(p.fieldName, "Checksum") == 0) {
          p.state = VictronParser::READ_CHECKSUM;
        } else {
          p.valueLen = 0;
          p.state = VictronParser::READ_VALUE;
        }
      } else if (c == '\r' || c == '\n' || p.nameLen >= sizeof(p.fieldName)-1) {
        p.latest.invalidFrames++;
        resetFrame(p);
      } else p.fieldName[p.nameLen++] = (char)c;
      break;
    case VictronParser::READ_VALUE:
      p.checksum += c;
      if (c == '\n') {
        p.fieldValue[p.valueLen] = '\0';
        parseField(p.pending, String(p.fieldName) + "\t" + String(p.fieldValue));
        p.hasFields = true;
        p.nameLen = 0;
        p.valueLen = 0;
        p.state = VictronParser::READ_NAME;
      } else if (c != '\r') {
        if (p.valueLen < sizeof(p.fieldValue)-1) p.fieldValue[p.valueLen++] = (char)c;
        else { p.latest.invalidFrames++; resetFrame(p); }
      }
      break;
    case VictronParser::READ_CHECKSUM:
      // Single RAW binary checksum byte ends a TEXT block. No newline follows.
      p.checksum += c;
      if (p.checksum == 0 && p.hasFields) {
        p.pending.lastValidFrame = millis();
        p.pending.validFrames = p.latest.validFrames + 1;
        p.pending.invalidFrames = p.latest.invalidFrames;
        p.latest = p.pending;
      } else p.latest.invalidFrames++;
      resetFrame(p);
      break;
    case VictronParser::SKIP_HEX:
      break;
  }
}

// Stream is implemented by both HardwareSerial UART1 (SE) and Serial/UART0 (SW).
void drainPort(Stream &port, VictronParser &parser) {
  int count = 0;
  while (port.available() && count++ < 768) {
    processByte(parser, (uint8_t)port.read());
  }
}

// Both UART readers are bounded, nonblocking state machines. Share one stack
// on core 1; retain independent mutexes and the 2 ms / 10 ms polling cadence.
// HTTPS and MQTT remain outside acquisition.
void acquisitionReaderTask(void *parameter) {
  (void)parameter;
  uint32_t lastBms=0;
  for (;;) {
    if (xSemaphoreTake(dataMutex, 0) == pdTRUE) {
      drainPort(SerialVictronSE, controllerSE);
      drainPort(Serial, controllerSW);
      xSemaphoreGive(dataMutex);
    }
    uint32_t now=millis();
    if (batteryPollReady && uint32_t(now-lastBms)>=10 &&
        xSemaphoreTake(batteryMutex, 0)==pdTRUE) {
      lastBms=now;
      battery.update();
      xSemaphoreGive(batteryMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

bool copySnapshots(VictronData &se, VictronData &sw) {
  if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(200)) != pdTRUE) return false;
  se = controllerSE.latest;
  sw = controllerSW.latest;
  xSemaphoreGive(dataMutex);
  return true;
}

bool isFresh(const VictronData &d) {
  return d.validFrames > 0 && (millis() - d.lastValidFrame < STALE_MS);
}


// -------------------- EXPERTPOWER BMS POLL TASK + SNAPSHOTS --------------------
// The acquisition task is the sole UART2 polling owner. Keep protected snapshots
// and read-only peer selection; no change to the battery protocol.

// Copy both read-only BMS peers and discovery state atomically.
struct BatteryPair {
  ep48100::Telemetry first, second;
  uint8_t peer=2;
  bool scanning=false;
  uint16_t found=0, checked=0;
};
bool copyBatteryPair(BatteryPair& p) {
  if(!batteryPollReady || !batteryMutex)return false;
  if(xSemaphoreTake(batteryMutex,pdMS_TO_TICKS(100))!=pdTRUE)return false;
  p.peer=battery.peer(); p.first=battery.telemetry(); p.second=battery.telemetry(p.peer);
  p.scanning=battery.scanning(); p.found=battery.scanFound(); p.checked=battery.scanChecked();
  xSemaphoreGive(batteryMutex); return true;
}
static bool requestBmsScan() {
  if(!batteryPollReady || !batteryMutex)return false;
  if(xSemaphoreTake(batteryMutex,pdMS_TO_TICKS(100))!=pdTRUE)return false;
  bool ok=battery.requestScan(); xSemaphoreGive(batteryMutex);return ok;
}
static bool setBmsPeer(uint8_t address) {
  if(!batteryPollReady || !batteryMutex)return false;
  if(xSemaphoreTake(batteryMutex,pdMS_TO_TICKS(100))!=pdTRUE)return false;
  bool ok=battery.setPeer(address);xSemaphoreGive(batteryMutex);
  if(ok){Preferences p;ok=p.begin("pmonfield",false);if(ok){ok=p.putUChar("bms_peer",address)==1;p.end();}}return ok;
}
static pmon::BankEstimate bankEstimate(const BatteryPair& p,uint32_t now) {
  return pmon::estimate(p.first.analog,p.first.analogFresh(now),
                        p.second.analog,p.second.analogFresh(now));
}
static bool bmsCurrentUsable(const ep48100::Telemetry& t,uint32_t now) {
  return t.analogFresh(now)&&t.analog.valid&&t.analog.cellCount==16;
}
static void formatBmsPair(char* out,size_t cap,const BatteryPair& p,uint32_t now) {
  char one[24]="N/A",two[24]="N/A",bank[150]="UNAVAILABLE (no fresh usable SOC)";
  if(p.first.analogFresh(now)&&p.first.analog.fullCentiAh)snprintf(one,sizeof one,"%.2f",p.first.analog.socPct());
  if(p.second.analogFresh(now)&&p.second.analog.fullCentiAh)snprintf(two,sizeof two,"%.2f",p.second.analog.socPct());
  const auto est=bankEstimate(p,now);
  if(est.peers)snprintf(bank,sizeof bank,"SOC=%.2f%% source=%s capped=%d",est.soc,pmon::source(est),int(est.capped));
  if(bmsCurrentUsable(p.first,now)&&bmsCurrentUsable(p.second,now)){
    const auto& a=p.first.analog;const auto& b=p.second.analog;
    size_t n=strlen(bank);snprintf(bank+n,sizeof bank-n," I=%+.2fA P=%+.1fW",a.currentA()+b.currentA(),a.powerW()+b.powerW());
  }
  char found[64]="";size_t used=0;
  for(uint8_t a=1;a<=15;++a)if(p.found&(1u<<a)) {
    int n=snprintf(found+used,sizeof found-used,"%s%u",used?",":"",unsigned(a));
    if(n>0 && size_t(n)<sizeof found-used)used+=size_t(n);
  }
  snprintf(out,cap,"BMS scan=%s checked=0x%04X responding=%s\nBMS addr=1 %s SOC=%s errors=%lu | addr=%u %s SOC=%s errors=%lu\nBMS BANK %s",p.scanning?"RUNNING":"DONE",unsigned(p.checked),used?found:"none",ep48100::linkText(p.first.linkState(now)),one,(unsigned long)p.first.errors,unsigned(p.peer),ep48100::linkText(p.second.linkState(now)),two,(unsigned long)p.second.errors,bank);
}
// UART0 is USB RX only before the SW VE.Direct hardware reader starts.
// Never parse USB commands from the operating Victron receive stream.
static void bootConfig() {
  Serial.println("PMON USB setup: 19200 baud, newline. Send help within 8 seconds to enter setup; run resumes monitoring.");
  uint32_t started=millis(); bool active=false, overflow=false; char line[320]{}; size_t n=0;
  while(active || uint32_t(millis()-started)<8000) {
    while(Serial.available()) {
      int ch=Serial.read();
      if(ch=='\r'||ch=='\n') {
        if(overflow){Serial.println("Command too long");overflow=false;n=0;continue;}
        if(!n)continue; line[n]=0;
        String cmd(line); memset(line,0,sizeof line); n=0; cmd.trim();
        if(cmd=="run")return;
        active=true;
        if(cmd=="help") Serial.println("help | wifi ssid VALUE | wifi password VALUE | config save | wifi status | mqtt configure pmon PASSWORD | reboot | run");
        else if(cmd.startsWith("wifi ssid ")) Serial.println(networkReady&&net.stageSSID(cmd.c_str()+10)?"SSID staged":"SSID rejected");
        else if(cmd.startsWith("wifi password ")) Serial.println(networkReady&&net.stagePassword(cmd.c_str()+14)?"Password staged":"Password rejected");
        else if(cmd=="config save"||cmd=="wifi save") Serial.println(networkReady&&net.saveCredentials()?"CONFIG saved; reboot to apply":"CONFIG save failed: check credentials/NVS");
        else if(cmd=="wifi status")net.printWifi();
        else if(cmd.startsWith("mqtt configure pmon ")) Serial.println(suelo::AwgMqttService::configure("PMON",cmd.c_str()+15)?"MQTT saved; reboot to apply":"MQTT configuration rejected");
        else if(cmd=="reboot"){Serial.println("REBOOT accepted");Serial.flush();ESP.restart();}
        else Serial.println("Unknown setup command; help");
      }else if(ch>=32&&ch<=126&&!overflow){if(n+1<sizeof line)line[n++]=char(ch);else{overflow=true;n=0;memset(line,0,sizeof line);}}
    }
    delay(10);
  }
}


struct FieldPower {
  suelo::lanproto::Sample lan{};
  suelo::CloudSample row{};
  VictronData se,sw;
  BatteryPair pair{};
  bool seOk=false,swOk=false,gotPair=false;
  pmon::BankEstimate bank;
  SueloZetawale::Reading inv{};
};
static FieldPower fieldPower(uint32_t now) {
  FieldPower p;
  for(float& v:p.row.values)v=NAN;
  bool got=copySnapshots(p.se,p.sw);p.seOk=got&&isFresh(p.se);p.swOk=got&&isFresh(p.sw);
  auto& v=p.row.values;v[0]=p.seOk;v[4]=p.swOk;
  if(p.seOk){v[1]=p.se.pvVoltage;v[2]=p.se.pvPower;v[3]=p.se.chargeCurrent;}
  if(p.swOk){v[5]=p.sw.pvVoltage;v[6]=p.sw.pvPower;v[7]=p.sw.chargeCurrent;}
  p.lan.at=millis();p.lan.valid=true;p.lan.equipmentKnown=true;p.lan.displayState="OK";
  if(p.seOk||p.swOk)p.lan.knownSolarW=(p.seOk?p.se.pvPower:0)+(p.swOk?p.sw.pvPower:0);
  p.lan.solarComplete=p.seOk&&p.swOk;
  if(p.lan.solarComplete){p.lan.solarW=p.lan.knownSolarW;v[22]=p.lan.solarW;}
  p.gotPair=copyBatteryPair(p.pair);now=millis();
  if(p.gotPair){
    for(unsigned i=0;i<2;i++){
      const auto& t=i?p.pair.second:p.pair.first;
      if(!bmsCurrentUsable(t,now))continue;
      unsigned k=8+5*i;const auto& a=t.analog;
      v[k]=a.voltageV();v[k+1]=a.currentA();
      if(a.fullCentiAh){v[k+3]=a.remainingAh();v[k+4]=a.fullAh();}
      if(pmon::usableSoc(a,true))v[k+2]=pmon::boundedSoc(a);
    }
    p.bank=bankEstimate(p.pair,now);
    if(p.bank.peers){v[18]=p.bank.soc;p.lan.soc10=lroundf(v[18]*10);}
    // Do not extrapolate single-pack current or power to the full bank.
    if(bmsCurrentUsable(p.pair.first,now)&&bmsCurrentUsable(p.pair.second,now)){
      const auto& a=p.pair.first.analog;const auto& b=p.pair.second.analog;
      v[19]=a.currentA()+b.currentA();v[20]=a.powerW()+b.powerW();
    }
  }
  p.inv=SueloZetawale::latestReading();
  if(p.inv.available&&p.inv.fresh&&isfinite(p.inv.acWatts)&&p.inv.acWatts>=0){
    v[21]=p.inv.acWatts;p.lan.loadW=lroundf(p.inv.acWatts);p.lan.loadProvisional=true;
  }
  return p;
}
class PmonReplyPrint : public Print {
  char line[370]{};size_t n=0;bool diagnostic;
public:
  explicit PmonReplyPrint(bool d=false):diagnostic(d){}
  using Print::write;
  size_t write(uint8_t c) override {
    if(c=='\r')return 1;
    if(c=='\n'||n==sizeof line-1){if(n){line[n]=0;Serial.println(line);mqtt.reply(line,diagnostic);n=0;}if(c=='\n')return 1;}
    line[n++]=char(c);return 1;
  }
};
static void fieldDiag() {
  uint32_t now=millis();auto p=fieldPower(now);now=millis();PmonReplyPrint out(true);
  out.printf("DEVICE=PMON VERSION=%s BUILD=%lu uptime_s=%lu IP=%s RSSI=%ld heap=%lu min_heap=%lu\n",VERSION,(unsigned long)BUILD,(unsigned long)(now/1000),WiFi.localIP().toString().c_str(),(long)WiFi.RSSI(),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap());
  for(unsigned i=0;i<2;i++){const auto& d=i?p.sw:p.se;bool ok=i?p.swOk:p.seOk;
    out.printf("VICTRON %s online=%d pv_v=%.2f pv_w=%.1f battery_v=%.2f charge_a=%.2f age_ms=%lu valid=%lu invalid=%lu\n",i?"SW":"SE",ok,ok?d.pvVoltage:NAN,ok?float(d.pvPower):NAN,ok?d.batteryVoltage:NAN,ok?d.chargeCurrent:NAN,(unsigned long)(d.validFrames?now-d.lastValidFrame:UINT32_MAX),(unsigned long)d.validFrames,(unsigned long)d.invalidFrames);}
  if(p.gotPair)for(unsigned i=0;i<2;i++){const auto& t=i?p.pair.second:p.pair.first;const auto& a=t.analog;bool ok=t.analogFresh(now);
    out.printf("BMS addr=%u %s v=%.3f a=%.2f w=%.1f soc=%.2f remaining_ah=%.2f full_ah=%.2f cycles=%d cell_delta_mv=%d age_ms=%lu errors=%lu\n",i?p.pair.peer:1,ep48100::linkText(t.linkState(now)),ok?a.voltageV():NAN,ok?a.currentA():NAN,ok?a.powerW():NAN,ok&&a.fullCentiAh?a.socPct():NAN,ok?a.remainingAh():NAN,ok?a.fullAh():NAN,ok?int(a.cycles):-1,ok?int(a.imbalanceMv()):-1,(unsigned long)(t.lastSuccessfulReadMs?now-t.lastSuccessfulReadMs:UINT32_MAX),(unsigned long)t.errors);}
  auto& v=p.row.values;
  out.printf("BANK soc=%.2f source=%s soc_capped=%d current_a=%.2f power_w=%.1f known_solar_w=%.1f complete=%d\n",v[18],pmon::source(p.bank),int(p.bank.capped),v[19],v[20],p.lan.knownSolarW==suelo::lanproto::MISSING?NAN:float(p.lan.knownSolarW),p.lan.solarComplete);
  auto stats=SueloZetawale::latestStats();
  out.printf("INVERTER online=%d dc_v=%.2f ac_v=%u ac_w=%.1f calibration=PROVISIONAL age_ms=%lu good=%lu bad=%lu SD_ready=%d cloud_ready=%d OTA_ready=%d\n",p.inv.available&&p.inv.fresh,p.inv.fresh?p.inv.dcVolts:NAN,p.inv.fresh?unsigned(p.inv.acVolts):0,v[21],(unsigned long)p.inv.ageMs,(unsigned long)stats.goodFrames,(unsigned long)stats.badFrames,sdReady,cloudReady,otaReady);
  const auto* running=esp_ota_get_running_partition();const auto* next=esp_ota_get_next_update_partition(nullptr);
  out.printf("OTA running=%s next=%s slot=%lu state=%u candidate=%lu largest_internal=%lu internal_free=%lu rx_stack_free=%lu cloud_stack_free=%lu ota_worker=%d sd_ok=%d\n",running?running->label:"N/A",next?next->label:"N/A",next?(unsigned long)next->size:0UL,unsigned(otaState.load()),(unsigned long)otaCandidate.load(),(unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned long)(acquisitionTask?uxTaskGetStackHighWaterMark(acquisitionTask):0),(unsigned long)cloud.stackFree(),otaWorker,fieldSd.healthy());
}
static bool fieldCommand(const char* s) {
  PmonReplyPrint out;
  if(!strcmp(s,"sd status")){fieldSd.status(sdReady,out);return true;}
  if(!strcmp(s,"mqtt status")){mqtt.status(out);return true;}
  if(!strcmp(s,"lan status")){pmonLan.status(out);return true;}
  if(!strncmp(s,"lan ",4)){
    char peer[8]{},ip[16]{},key[65]{},extra;
    bool ok=sscanf(s,"lan %7s %15s %64s %c",peer,ip,key,&extra)==3&&(!strcmp(peer,"sup")||!strcmp(peer,"hmi"))&&pmonLan.configure(!strcmp(peer,"hmi"),ip,key);
    memset(key,0,sizeof key);out.println(ok?"LAN configuration queued; verify lan status":"LAN configuration rejected");return ok;
  }
  if(!strcmp(s,"sheets status")){if(cloudReady){cloud.printStatus(out);}else out.println("Sheets service unavailable");return true;}
  if(!strcmp(s,"sync status")){if(cloudReady)cloud.printSyncStatus(out);else out.println("Journal unavailable");return true;}
  if(!strcmp(s,"sync now")){bool ok=cloudReady&&cloud.syncNow();out.println(ok?"SYNC replay requested":"SYNC unavailable");return ok;}
  if(!strncmp(s,"sheets url ",11)){bool ok=cloudReady&&cloud.stageUrl(s+11);out.println(ok?"Sheets URL staged":"Sheets URL rejected");return ok;}
  if(!strncmp(s,"sheets key ",11)){bool ok=cloudReady&&cloud.stageKey(s+11);out.println(ok?"Sheets key staged":"Sheets key rejected");return ok;}
  if(!strcmp(s,"sheets save")){bool ok=cloudReady&&!cloudWanted&&cloud.save();out.println(ok?"Sheets saved; reboot to apply":"Sheets save rejected; turn uploads off first");return ok;}
  if(!strcmp(s,"sheets on")||!strcmp(s,"sheets off")){
    bool on=!strcmp(s,"sheets on");bool ok=cloudReady&&(!on||cloud.enable());if(ok){if(!on)cloud.disable();cloudWanted=on;Preferences p;ok=p.begin("pmonfield",false);if(ok){ok=p.putBool("sheets_on",on)==1;p.end();}}out.println(ok?"Sheets setting saved":"Sheets setting rejected");return ok;
  }
  return false;
}

static void makePmonStatus(char* out,size_t cap) {
  auto p=fieldPower(millis());auto& v=p.row.values;
  char a[16]="N/A",b[16]="N/A",total[16]="N/A",known[16]="N/A",one[16]="N/A",bank[16]="N/A",load[16]="N/A";
  if(p.seOk)snprintf(a,sizeof a,"%d",p.se.pvPower);
  if(p.swOk)snprintf(b,sizeof b,"%d",p.sw.pvPower);
  if(p.lan.solarComplete)snprintf(total,sizeof total,"%ld",(long)p.lan.solarW);
  if(p.lan.knownSolarW!=suelo::lanproto::MISSING)snprintf(known,sizeof known,"%ld",(long)p.lan.knownSolarW);
  if(isfinite(v[10]))snprintf(one,sizeof one,"%.2f",v[10]);
  if(isfinite(v[18]))snprintf(bank,sizeof bank,"%.2f",v[18]);
  if(isfinite(v[21]))snprintf(load,sizeof load,"%.1f",v[21]);
  snprintf(out,cap,"DEVICE=PMON VERSION=%s BUILD=%lu\nSE pv_w=%s SW pv_w=%s\nsolar_w=%s known_solar_w=%s complete=%d\nBMS1 soc_pct=%s bank_soc_pct=%s soc_source=%s soc_capped=%d\ninverter_ac_w=%s (provisional)\nSD ready=%d ok=%d IP=%s OTA ready=%d",VERSION,(unsigned long)BUILD,a,b,total,known,p.lan.solarComplete,one,bank,pmon::source(p.bank),int(p.bank.capped),load,int(sdReady),int(fieldSd.healthy()),net.connected()?WiFi.localIP().toString().c_str():"UNAVAILABLE",int(otaReady));
}
static void pmonReply(const char* s,bool diag=false) {Serial.println(s);mqtt.reply(s,diag);}
static void pmonOtaStatus(){
  char s[230];snprintf(s,sizeof s,"OTA ready=%d state=%u candidate=%lu http=%d installer=%d bytes=%lu error=%d",int(otaReady),unsigned(otaState.load()),(unsigned long)otaCandidate.load(),otaHttp.load(),int(otaInstaller.state()),(unsigned long)otaInstaller.bytesWritten(),otaInstaller.lastError());pmonReply(s);
}
// One short-lived task for a manual check or check+install. No polling at boot.
static void pmonOtaWorker(void*){
  suelo::OtaManifest m{};
  bool lease=false;uint32_t start=millis();
  while(net.connected()&&uint32_t(millis()-start)<30000){
    if(suelo::HttpsTransport::tryAcquire()){lease=true;break;}
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  int code=-1;bool valid=false;
  if(lease){
    {
      char url[224];snprintf(url,sizeof url,"%sPMON/manifest.txt?nocache=%08lx",suelo::OTAConfig::BASE_URL,(unsigned long)esp_random());
      String body,location;
      code=suelo::HttpsTransport::request(url,nullptr,body,location,suelo::GITHUB_ROOTS,1024);
      const auto* next=esp_ota_get_next_update_partition(nullptr);
      valid=code==200&&next&&suelo::parseOtaManifest(body.c_str(),body.length(),"PMON",next->size,m);
    }
    suelo::HttpsTransport::release();
  }
  otaHttp.store(code);otaCandidate.store(valid?m.build:0);
  otaState.store(!valid?5:m.build>BUILD?3:m.build==BUILD?2:4);
  if(valid&&m.build>BUILD&&otaInstallRequested)
    otaInstaller.installOnce(m,BUILD);
  otaDone.store(true); // no more access to task-owned state
  vTaskDelete(nullptr);
}
static void servicePmonNetwork(uint32_t now){
  if(uint32_t(now-lastMqttSnapshot)>=1000 || !lastMqttSnapshot){lastMqttSnapshot=now;suelo::AwgMqttService::Snapshot snap{};snap.at=now;snap.valid=true;snap.blocked=otaInstalling;makePmonStatus(snap.text,sizeof snap.text);mqtt.publish(snap);}
  suelo::AwgMqttService::Request req{};
  if(mqtt.take(req,otaInstalling)){
    const char* s=req.command; bool accepted=true;
    if(!strcmp(s,"status")){char report[380];makePmonStatus(report,sizeof report);pmonReply(report);}
    else if(!strcmp(s,"diag"))fieldDiag();
    else if(!strncmp(s,"lan ",4)||!strncmp(s,"sheets ",7)||!strncmp(s,"sync ",5)||!strcmp(s,"sd status")||!strcmp(s,"mqtt status"))accepted=fieldCommand(s);
    else if(!strcmp(s,"bms status")){BatteryPair p;char report[480];if(copyBatteryPair(p)){formatBmsPair(report,sizeof report,p,now);pmonReply(report);}else{pmonReply("BMS unavailable");accepted=false;}}
    else if(!strcmp(s,"bms scan")){accepted=requestBmsScan();pmonReply(accepted?"BMS read-only scan started (1..15); use bms status":"BMS scan busy or unavailable");}
    else if(!strncmp(s,"bms peer ",9)){char* end=nullptr;long a=strtol(s+9,&end,10);accepted=end!=s+9&&*end=='\0'&&a>=2&&a<=15&&setBmsPeer(uint8_t(a));pmonReply(accepted?"BMS peer saved; verify physical identity":"BMS peer rejected; use 2..15");}
    else if(!strcmp(s,"help"))pmonReply("status | diag | version | wifi status | bms scan/status/peer N | lan status/hmi IP KEY/sup IP KEY | sheets status/url/key/save/on/off | sync status/now | sd status | mqtt status | ota status/check/update | reboot");
    else if(!strcmp(s,"version")){char b[100];snprintf(b,sizeof b,"DEVICE=PMON VERSION=%s BUILD=%lu",VERSION,(unsigned long)BUILD);pmonReply(b);}
    else if(!strcmp(s,"wifi status")){char b[100];snprintf(b,sizeof b,"WIFI connected=%d IP=%s",int(net.connected()),net.connected()?WiFi.localIP().toString().c_str():"UNAVAILABLE");pmonReply(b);}
    else if(!strcmp(s,"ota status"))pmonOtaStatus();
    else if(!strcmp(s,"ota check")||!strcmp(s,"ota update")){
      if(!otaReady||!net.connected()||!net.clockSynced()||otaCheckPending||otaWorker){
        pmonReply("OTA rejected: network/time/partition or busy");accepted=false;
      }else{
        otaCheckPending=true;otaInstallRequested=!strcmp(s,"ota update");otaRequestAt=now;
        pmonReply("OTA requested; waiting for current logging transaction");
      }
    } else if(!strcmp(s,"reboot")&&!otaCheckPending&&!otaWorker){pmonReply("REBOOT accepted; SD journal retained");Serial.flush();ESP.restart();}
    else {pmonReply("Unsupported or busy command");accepted=false;}
    mqtt.finish(req,accepted);
  }
  if(otaCheckPending){
    if(uint32_t(now-otaRequestAt)>90000||!net.connected()){
      otaCheckPending=false;pmonReply("OTA preparation timeout or network unavailable");
    }else if(!cloudReady||cloud.quiesceForOta()){
      otaCheckPending=false;otaDone.store(false);otaState.store(1);otaCandidate.store(0);otaHttp.store(0);
      otaInstaller.clear();otaInstaller.permit(otaInstallRequested);
      otaInstalling=otaInstallRequested;otaWorker=true;
      if(xTaskCreatePinnedToCore(pmonOtaWorker,"pmon-ota",8192,nullptr,tskIDLE_PRIORITY,nullptr,0)!=pdPASS){
        otaWorker=false;otaInstalling=false;otaState.store(5);otaInstaller.permit(false);
        if(cloudReady)cloud.resume();
        pmonReply("OTA worker allocation failed");
      }
    }
  }
  if(otaWorker){
    if(!net.connected())otaInstaller.permit(false);
    if(otaDone.load()){
      if(otaInstalling&&otaInstaller.state()==suelo::OtaInstaller::VERIFIED&&otaInstaller.activate()){
        Serial.println("OTA verified; rebooting");Serial.flush();ESP.restart();
      }
      otaInstaller.permit(false);otaInstalling=false;otaWorker=false;
      if(cloudReady)cloud.resume();
      pmonOtaStatus();
    }
  }
}

void setup() {
  // UART0 shares a baud clock for RX and TX: VE.Direct SW + USB diagnostics at 19200.
  // USB-to-UART programming still uses ROM default GPIO3/GPIO1 BEFORE this remap.
  // Do not initialize another UART0 instance or use GPIO3 for SW signal wiring.
  Serial.setRxBufferSize(1024);
  Serial.begin(VE_DIRECT_BAUD, SERIAL_8N1, 3, PIN_USB_DIAG_TX);
  networkReady=net.begin("PMON");
  bootConfig();
  Serial.flush(); Serial.end(); delay(50);
  Serial.setRxBufferSize(1024);
  Serial.begin(VE_DIRECT_BAUD, SERIAL_8N1, PIN_VIC_SW_RX, PIN_USB_DIAG_TX);
  delay(1000);
  Serial.printf("\nDEVICE=PMON VERSION=%s BUILD=%lu | FIELD INTEGRATION CANDIDATE\n",VERSION,(unsigned long)BUILD);
  Serial.printf("UART0 shared: SW VE.Direct RX GPIO%d / USB console TX GPIO%d / %lu baud\n",
    PIN_VIC_SW_RX, PIN_USB_DIAG_TX, (unsigned long)VE_DIRECT_BAUD);
  Serial.printf("UART1 SE RX GPIO%d; UART1 unused TX GPIO%d must remain UNWIRED\n",
    PIN_VIC_SE_RX, PIN_VIC_SE_TX_UNUSED);
  SueloZetawale::begin();

  dataMutex = xSemaphoreCreateMutex();
  if (!dataMutex) { Serial.println("FATAL: mutex allocation failed"); return; }

  SerialVictronSE.setRxBufferSize(2048);
  // Explicitly assign UART1 TX to *unwired* GPIO25: Arduino-ESP32 3.x
  // otherwise can default UART1 TX to GPIO27, conflicting with UART0 SW RX.
  // No transmit() calls are made on this SE UART; keep GPIO25 disconnected.
  SerialVictronSE.begin(VE_DIRECT_BAUD, SERIAL_8N1,
    PIN_VIC_SE_RX, PIN_VIC_SE_TX_UNUSED, false);
  batteryMutex = xSemaphoreCreateMutex();
  if (!batteryMutex) {
    Serial.println("ERROR: BMS mutex allocation failed (BMS disabled; Victrons continue)");
  } else {
    battery.setPeriods(5000, 15000);
    battery.begin(9600, PIN_BMS_RX, PIN_BMS_TX); // Hardware UART2, 8N1
    Preferences p;if(p.begin("pmonfield",true)){uint8_t a=p.getUChar("bms_peer",2);if(a>=2&&a<=15)battery.setPeer(a);p.end();}
    batteryPollReady=true;
  }
  if (xTaskCreatePinnedToCore(acquisitionReaderTask,"PMON-RX",6144,nullptr,2,&acquisitionTask,1)!=pdPASS) {
    batteryPollReady=false;
    if(batteryMutex)batteryUart.end();
    Serial.println("FATAL: acquisition task allocation failed");
    return;
  }
  Serial.printf("BMS UART2: %s | RX=%d TX=%d | 9600 8N1 | peers 1,2 | read-only scan 1..15 at boot\n",
      batteryPollReady ? "POLLING" : "DISABLED", PIN_BMS_RX, PIN_BMS_TX);

  // Retire the old uploader/queue path; never erase legacy /queue.log or checkpoints.
  // One filesystem owner: shared SD worker only.
  sdReady=fieldSd.begin(SD_CS,SD_SCK,SD_MOSI,SD_MISO,true);
  pmonLan.begin("PMON",VERSION,BUILD);
  // ConnectivityService is the only Wi-Fi/SNTP owner.
  const bool transportReady=suelo::HttpsTransport::begin();
  if(networkReady && transportReady && !mqtt.begin("PMON",VERSION,BUILD,net)) Serial.println("MQTT initialization failed");
  cloudReady=transportReady&&cloud.begin("PMON",net,fieldSd,sdReady,VERSION,BUILD);
  if(cloudReady){cloud.setStorageEnabled(sdReady);Preferences p;if(p.begin("pmonfield",true)){cloudWanted=p.getBool("sheets_on",false);p.end();}if(cloudWanted)cloud.enable();}
  // Explicit MQTT OTA commands allocate one temporary task.
  otaReady=networkReady && transportReady && esp_ota_get_next_update_partition(nullptr)!=nullptr;
  if(!otaReady) Serial.println("OTA unavailable (check partition layout / service initialization)");
  Serial.println("PMON field journal; legacy SD files retained. SUP live acquisition read-only.");
  const esp_partition_t* running=esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if(running && esp_ota_get_state_partition(running,&state)==ESP_OK && state==ESP_OTA_IMG_PENDING_VERIFY) {
    // Read-only PMON: boot is healthy if both Victron reader and main setup reached this point.
    esp_ota_mark_app_valid_cancel_rollback();
  }
}

void loop() {
  uint32_t now=millis();
  static uint32_t lastLan=0;
  if(!lastLan||uint32_t(now-lastLan)>=1000){lastLan=now;auto p=fieldPower(now);pmonLan.publish(p.lan);
    if(!otaWorker&&cloudReady&&cloud.samplingEnabled()&&uint32_t(now-lastFieldSample)>=60000){lastFieldSample=now;if(!cloud.enqueue(p.row))Serial.println("PMON telemetry sample not queued");}}
  servicePmonNetwork(now);
  delay(5);
}
