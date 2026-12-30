/*
  SUELO Resiliente — Dual Victron + Zetawale, persistent microSD queue
  Arduino IDE; target: classic ESP32 DevKit (ESP32-D0WD-V3)

  UART1 RX GPIO26 -> ADuM1201 isolated output (southeast MPPT)
  UART0 RX GPIO27 -> ADuM1201 isolated output (southwest MPPT); no wire move from v1.6.3
  UART0 TX GPIO1 -> onboard USB-UART diagnostic console at 19200 baud
  UART1 idle/unconnected TX moved to GPIO25 (avoid UART1 default TX=GPIO27)
  SD SPI: CS 13, SCK 18, MISO 19, MOSI 23 (ESP32 side only)
  Zetawale read-only signal input: GPIO32 via tested 2N3904 interface
  Hardware UART2 RX GPIO16 / TX GPIO17 -> 3.3V auto-direction RS485 for EP48100 BMS

  Delivery protocol:
    1. Append an ID + CRC + JSON record to /queue.log; flush to SD.
    2. POST JSON to the Apps Script /exec endpoint (302 is NOT success).
    3. GET ?op=ack[|ack_v2|ack_v3]&id=...&token=... and follow GET redirects.
    4. v1.6 new schema 3 samples require ACK_V3 confirming SE, SW, INV and BMS.
       Existing schema 2 samples require ACK_V2 SE/SW/INV;
       legacy samples require ACK SE/SW.
    5. Advance persistent queue cursor only on exact server acknowledgment.
    6. Apps Script deduplicates by Sample_ID in each target tab.

  UART0 receives USB commands only during boot setup, then hardware SW Victron.
  SoftwareSerial is not required.
  UART0 is used as a combined SW receiver + diagnostic output at 19200 baud.
  Arduino Serial Monitor at 19200; ROM boot lines may still be 115200.
  EP48100 battery telemetry is added to microSD/cloud in schema version 3.
  Keep deployed receiver up to date before uploading this firmware.
  Legacy uploads disabled. Wi-Fi/MQTT credentials are provisioned in NVS.
*/

#include <Arduino.h>
#include <HardwareSerial.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <time.h>
#include "ZetawaleProbe.h"
#include "EP48100Monitor.h"  // Includes EP48100Pace.h

// -------------------- USER CONFIGURATION --------------------
// No embedded credentials. USB boot setup provisions NVS.
// Legacy SD record identity is retained. No legacy cloud credentials are imported.
constexpr char DEVICE_ID[]="SUELO-POWER-01";
constexpr char SITE_ID[]="rancho";
constexpr char SCRIPT_URL[]="";
constexpr char API_TOKEN[]="";
#include <SueloCore.h>
#include <services/ConnectivityService.h>
#include <services/AwgMqttService.h>
#include <services/AwgLanService.h>
#include <services/SdService.h>
#include <services/GoogleSheetsService.h>
#include <services/HttpsTransport.h>
#include <services/OtaPollService.h>
#include <services/OtaInstaller.h>
#include <esp_ota_ops.h>
#include "PmonVersion.h"
static suelo::ConnectivityService net;
static suelo::AwgMqttService mqtt;
static suelo::AwgLanService pmonLan;
static suelo::SdService fieldSd;
static suelo::GoogleSheetsService cloud;
static bool cloudReady=false,cloudWanted=false;
static uint32_t lastFieldSample=0;
static suelo::OtaPollService otaPoll;
static suelo::OtaInstaller otaInstaller;
static bool networkReady=false, otaReady=false, otaCheckPending=false, otaInstallRequested=false, otaInstalling=false;
static uint32_t otaRequestAt=0, lastMqttSnapshot=0;


// Set this to false for field deployment AFTER implementing certificate
// verification for both script.google.com and script.googleusercontent.com.
// With false, this sketch deliberately refuses HTTPS rather than silently
// falling back to insecure transport.
const bool BENCH_INSECURE_TLS = false; // Legacy uploads intentionally disabled.

constexpr int PIN_VIC_SE_RX = 26;
constexpr int PIN_VIC_SW_RX = 27;   // UART0 RX input, existing SW isolator output
constexpr int PIN_USB_DIAG_TX = 1; // UART0 TX to onboard USB-UART bridge
constexpr int PIN_VIC_SE_TX_UNUSED = 25; // UART1 TX idle; leave GPIO25 UNWIRED
constexpr uint32_t VE_DIRECT_BAUD = 19200;
constexpr int PIN_BMS_RX = 16;   // RS485 transceiver TXD -> ESP32 RX
constexpr int PIN_BMS_TX = 17;   // ESP32 TX -> RS485 transceiver RXD
constexpr int SD_CS = 13, SD_SCK = 18, SD_MISO = 19, SD_MOSI = 23;
constexpr uint32_t SAMPLE_INTERVAL_MS = 30000;
constexpr uint32_t SEND_RETRY_MS = 5000;
constexpr uint32_t FAILED_RETRY_MIN_MS = 15000;
constexpr uint32_t FAILED_RETRY_MAX_MS = 60000;
uint32_t nextRetryDelayMs = SEND_RETRY_MS;
constexpr uint32_t STATUS_INTERVAL_MS = 10000;
constexpr uint32_t STALE_MS = 10000;
constexpr uint32_t MAX_QUEUE_BYTES = 128UL * 1024UL * 1024UL;
constexpr size_t MAX_QUEUE_LINE = 3600; // v1.6 battery payload expands each queued record

const char *QUEUE_PATH = "/queue.log";
const char *BAD_PATH = "/corrupt.log";
const char *CURSOR_0 = "/ack0.txt";
const char *CURSOR_1 = "/ack1.txt";

HardwareSerial SerialVictronSE(1);
// UART0 (Serial) receives southwest VE.Direct on GPIO27 and prints USB diagnostics on GPIO1.
// Do NOT create a second HardwareSerial(0) object: it would compete with Serial.
// Hardware UART2 belongs exclusively to ExpertPower BMS.
HardwareSerial batteryUart(2);
ep48100::Monitor battery(batteryUart, 1);
SemaphoreHandle_t batteryMutex = nullptr;
bool batteryPollReady = false;
SPIClass sdSPI(VSPI);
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
bool idReady = false;
uint32_t bootNumber = 0;
uint32_t sampleNumber = 0;
String chipID;
uint32_t queueCursor = 0;
uint32_t cursorGeneration = 0;
uint32_t quarantinedLines = 0;
uint32_t successfulAcks = 0;
uint32_t lastSample = 0, lastSend = 0, lastStatus = 0, lastWifiRetry = 0;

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

// Background task keeps reading serial even when HTTPS requests take seconds.
void victronReaderTask(void *parameter) {
  (void)parameter;
  for (;;) {
    if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      drainPort(SerialVictronSE, controllerSE);
      drainPort(Serial, controllerSW); // GPIO27 UART0 RX, while GPIO1 UART0 TX prints diagnostics
      xSemaphoreGive(dataMutex);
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

String jsonEscape(const String &s) {
  String out = "\"";
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if ((uint8_t)c < 32) out += ' ';
    else out += c;
  }
  out += '"';
  return out;
}

String controllerJSON(const VictronData &d) {
  String s;
  s.reserve(410);
  s += "{\"online\":";
  s += isFresh(d) ? "true" : "false";
  s += ",\"battery_voltage\":" + String(d.batteryVoltage, 3);
  s += ",\"charge_current\":" + String(d.chargeCurrent, 3);
  s += ",\"pv_voltage\":" + String(d.pvVoltage, 3);
  s += ",\"pv_power\":" + String(d.pvPower);
  s += ",\"charger_state\":" + String(d.chargerState);
  s += ",\"mppt_state\":" + String(d.mpptState);
  s += ",\"error_code\":" + String(d.errorCode);
  s += ",\"yield_today_kwh\":" + String(d.yieldToday, 2);
  s += ",\"yield_total_kwh\":" + String(d.yieldTotal, 2);
  s += ",\"relay\":" + jsonEscape(d.relay);
  s += ",\"load\":" + jsonEscape(d.load);
  s += ",\"pid\":" + jsonEscape(d.pid);
  s += ",\"serial\":" + jsonEscape(d.serialNumber);
  s += ",\"valid_frames\":" + String(d.validFrames);
  s += ",\"invalid_frames\":" + String(d.invalidFrames);
  s += '}';
  return s;
}

// -------------------- ZETAWALE READ-ONLY CLOUD TELEMETRY --------------------
// v1.4: ALWAYS include an inverter object. Even if the decoder is offline,
// the server persists an INV row with Online=false. This permits complete
// three-record ACKs without reporting stale values as current.
String inverterJSON() {
  const SueloZetawale::Reading r = SueloZetawale::latestReading();
  const SueloZetawale::DecoderStats s = SueloZetawale::latestStats();
  const bool online = r.available && r.fresh;
  String j;
  j.reserve(480);
  j += "{\"online\":";
  j += online ? "true" : "false";
  j += ",\"decoder_version\":\"1.3.1\"";
  j += ",\"power_divisor\":6.4";
  j += ",\"good_frames\":" + String(s.goodFrames);
  j += ",\"bad_frames\":" + String(s.badFrames);
  j += ",\"raw_edges\":" + String(s.rawEdges);
  j += ",\"ring_overflows\":" + String(SueloZetawale::overflowCount());
  j += ",\"age_ms\":";
  j += r.available ? String(r.ageMs) : "null";
  if (online) {
    j += ",\"dc_voltage\":" + String(r.dcVolts, 3);
    j += ",\"ac_voltage\":" + String(r.acVolts);
    j += ",\"ac_watts\":" + String(r.acWatts, 1);
    j += ",\"raw_power\":" + String(r.rawPower);
    j += ",\"fan\":" + jsonEscape(SueloZetawale::fanText(r.fanCode));
    j += ",\"status\":" + jsonEscape(SueloZetawale::systemText(r.systemCode));
    j += ",\"system_code\":" + String(r.systemCode);
    j += ",\"fan_code\":" + String(r.fanCode);
  } else {
    j += ",\"dc_voltage\":null,\"ac_voltage\":null,\"ac_watts\":null";
    j += ",\"raw_power\":null,\"fan\":\"\",\"status\":\"\"";
    j += ",\"system_code\":null,\"fan_code\":null";
  }
  j += '}';
  return j;
}

// -------------------- EP48100 BATTERY READ-ONLY CLOUD TELEMETRY --------------------
// The BMS poll task owns UART2; copy its data under batteryMutex, then
// serialize the snapshot without holding the mutex during SD/HTTPS operations.
// Even when offline, include a battery object so the receiver can append an
// OFFLINE row and safely ACK this four-device sample.
String batteryJSON(const ep48100::Telemetry *t, uint32_t now) {
  const bool available = (t != nullptr);
  const bool af = available && t->analogFresh(now);
  const bool sf = available && t->statusFresh(now);
  String j;
  j.reserve(720);
  j += "{\"address\":1";
  j += ",\"link_state\":";
  j += jsonEscape(available ? ep48100::linkText(t->linkState(now)) : "OFFLINE");
  j += ",\"operating_mode\":";
  j += jsonEscape(available ? ep48100::modeText(t->mode(now)) : "UNKNOWN");
  j += ",\"analog_fresh\":"; j += af ? "true" : "false";
  j += ",\"status_fresh\":"; j += sf ? "true" : "false";
  j += ",\"analog_ok\":" + String(available ? t->okAnalog : 0);
  j += ",\"status_ok\":" + String(available ? t->okStatus : 0);
  j += ",\"comm_errors\":" + String(available ? t->errors : 0);
  j += ",\"consecutive_errors\":" + String(available ? t->consecutiveErrors : 0);
  j += ",\"last_ok_age_ms\":";
  j += (available && t->lastSuccessfulReadMs) ? String(now - t->lastSuccessfulReadMs) : "null";
  j += ",\"analog_age_ms\":";
  j += (available && t->everAnalog) ? String(now - t->analogAtMs) : "null";
  j += ",\"status_age_ms\":";
  j += (available && t->everStatus) ? String(now - t->statusAtMs) : "null";
  j += ",\"status_raw31_hex\":";
  if (sf) {
    char code[5];
    snprintf(code, sizeof(code), "0x%02X", (unsigned)t->status.activityByte);
    j += jsonEscape(String(code));
  } else j += "null";
  j += ",\"charging_activity_bit\":";
  j += sf ? (t->status.chargingActivity ? "true" : "false") : "null";
  // On this battery firmware, other alarm bit meanings have NOT been verified.
  j += ",\"alarm_flags_verified\":false";
  if (af) {
    const auto &a=t->analog;
    j += ",\"pack_voltage_v\":" + String(a.voltageV(),3);
    j += ",\"pack_current_a\":" + String(a.currentA(),2);
    j += ",\"pack_power_w\":" + String(a.powerW(),1);
    j += ",\"soc_pct\":" + String(a.socPct(),2);
    j += ",\"remaining_ah\":" + String(a.remainingAh(),2);
    j += ",\"full_ah\":" + String(a.fullAh(),2);
    j += ",\"design_ah\":" + String(a.designAh(),2);
    j += ",\"soh_ratio_pct\":" + String(a.sohPct(),2);
    j += ",\"cycle_count\":" + String(a.cycles);
    j += ",\"cell_count\":" + String(a.cellCount);
    j += ",\"cell_min_mv\":" + String(a.minCellMv);
    j += ",\"cell_max_mv\":" + String(a.maxCellMv);
    j += ",\"cell_delta_mv\":" + String(a.imbalanceMv());
    j += ",\"temperature_count\":" + String(a.temperatureCount);
    j += ",\"cell_mv\":[";
    for (uint8_t i=0; i<a.cellCount && i<ep48100::MAX_CELLS; i++) {
      if (i) j += ',';
      j += String(a.cellMillivolts[i]);
    }
    j += "],\"temperature_c\":[";
    for (uint8_t i=0; i<a.temperatureCount && i<ep48100::MAX_TEMPS; i++) {
      if (i) j += ',';
      j += String(a.temperatureC[i],1);
    }
    j += ']';
  } else {
    // Explicit nulls distinguish offline telemetry from actual zero current.
    j += ",\"pack_voltage_v\":null,\"pack_current_a\":null,\"pack_power_w\":null";
    j += ",\"soc_pct\":null,\"remaining_ah\":null,\"full_ah\":null";
    j += ",\"design_ah\":null,\"soh_ratio_pct\":null,\"cycle_count\":null";
    j += ",\"cell_count\":null,\"cell_min_mv\":null,\"cell_max_mv\":null";
    j += ",\"cell_delta_mv\":null,\"temperature_count\":null";
    j += ",\"cell_mv\":[],\"temperature_c\":[]";
  }
  j += '}';
  return j;
}

// -------------------- UNIQUE IDS & UTC TIMESTAMPS --------------------
bool prepareIdentity() {
  uint64_t mac = ESP.getEfuseMac();
  char macString[17];
  snprintf(macString, sizeof(macString), "%012llX", (unsigned long long)(mac & 0xFFFFFFFFFFFFULL));
  chipID = String(macString);

  Preferences preferences;
  if (!preferences.begin("suelo-power", false)) return false;
  uint32_t oldBoot = preferences.getUInt("boot", 0);
  if (oldBoot == UINT32_MAX) { preferences.end(); return false; }
  bootNumber = oldBoot + 1;
  size_t saved = preferences.putUInt("boot", bootNumber);
  preferences.end();
  return saved == sizeof(uint32_t);
}

String nextSampleId() {
  sampleNumber++;
  return String(DEVICE_ID) + "-" + chipID + "-" + String(bootNumber) + "-" + String(sampleNumber);
}

String utcTimestamp(bool &valid) {
  time_t now = time(nullptr);
  valid = (now > 1735689600); // 2025-01-01 UTC; unsynced boot => false.
  if (!valid) return "";
  struct tm utc;
  gmtime_r(&now, &utc);
  char buf[25];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return String(buf);
}

String sampleJSON(const String &id, const VictronData &se, const VictronData &sw,
                  const ep48100::Telemetry *bmsSnapshot, uint32_t sampleMs) {
  bool clockValid;
  String timestamp = utcTimestamp(clockValid);
  String data;
  data.reserve(2700);
  // Store no API secret on the removable SD card. Add token only for POST.
  data += "{\"schema_version\":3,\"id\":" + jsonEscape(id);
  data += ",\"site\":" + jsonEscape(SITE_ID);
  data += ",\"device\":" + jsonEscape(DEVICE_ID);
  data += ",\"captured_at\":" + jsonEscape(timestamp);
  data += ",\"time_valid\":";
  data += clockValid ? "true" : "false";
  data += ",\"uptime_ms\":" + String(millis());
  data += ",\"rssi_dbm\":" + String(WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : -127);
  data += ",\"victron_se\":" + controllerJSON(se);
  data += ",\"victron_sw\":" + controllerJSON(sw);
  data += ",\"inverter\":" + inverterJSON();
  data += ",\"battery\":" + batteryJSON(bmsSnapshot, sampleMs);
  data += '}';
  return data;
}

// -------------------- SD QUEUE & CRASH-TOLERANT CURSOR --------------------
uint32_t fnv1a(const String &text) {
  uint32_t hash = 2166136261UL;
  for (size_t i = 0; i < text.length(); ++i) {
    hash ^= (uint8_t)text[i];
    hash *= 16777619UL;
  }
  return hash;
}

uint32_t queueFileSize() {
  if (!SD.exists(QUEUE_PATH)) return 0;
  File file = SD.open(QUEUE_PATH, FILE_READ);
  if (!file) return 0;
  uint32_t size = (uint32_t)file.size();
  file.close();
  return size;
}

bool readCheckpoint(const char *path, uint32_t &generation, uint32_t &offset) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  f.setTimeout(100);
  String content = f.readStringUntil('\n');
  f.close();
  unsigned long gen = 0, off = 0, check = 0;
  if (sscanf(content.c_str(), "%lu,%lu,%lx", &gen, &off, &check) != 3) return false;
  if ((uint32_t)check != ((uint32_t)gen ^ (uint32_t)off ^ 0xB7E45D21UL)) return false;
  generation = (uint32_t)gen;
  offset = (uint32_t)off;
  return true;
}

bool saveCheckpoint(uint32_t newOffset) {
  uint32_t gen = cursorGeneration + 1;
  const char *path = (gen & 1) ? CURSOR_1 : CURSOR_0;
  // The *other* slot remains intact throughout this write.
  SD.remove(path);
  File f = SD.open(path, FILE_WRITE);
  if (!f) { Serial.println("ERROR: checkpoint open failed"); return false; }
  uint32_t check = gen ^ newOffset ^ 0xB7E45D21UL;
  size_t written = f.printf("%lu,%lu,%08lX\n",
    (unsigned long)gen, (unsigned long)newOffset, (unsigned long)check);
  f.flush();
  f.close();
  uint32_t checkGen = 0, checkOff = 0;
  if (!written || !readCheckpoint(path, checkGen, checkOff) ||
      checkGen != gen || checkOff != newOffset) {
    Serial.println("ERROR: checkpoint verification failed");
    return false;
  }
  cursorGeneration = gen;
  queueCursor = newOffset;
  return true;
}

void loadCheckpoint() {
  uint32_t gen0=0, off0=0, gen1=0, off1=0;
  bool valid0 = readCheckpoint(CURSOR_0, gen0, off0);
  bool valid1 = readCheckpoint(CURSOR_1, gen1, off1);
  if (valid0 && (!valid1 || (int32_t)(gen0-gen1) > 0)) {
    cursorGeneration = gen0; queueCursor = off0;
  } else if (valid1) {
    cursorGeneration = gen1; queueCursor = off1;
  }
  uint32_t size = queueFileSize();
  if (queueCursor > size) {
    // Prior queue was deleted after verified delivery, and power went out
    // before a zero cursor could be saved. Or the log was truncated.
    Serial.println("WARNING: queue cursor exceeds file size; resetting to 0");
    saveCheckpoint(0);
  }
  Serial.printf("SD queue: size=%lu, cursor=%lu, generation=%lu\n",
    (unsigned long)size, (unsigned long)queueCursor,
    (unsigned long)cursorGeneration);
}

bool repairUnterminatedTail() {
  File f = SD.open(QUEUE_PATH, FILE_READ);
  if (!f) return !SD.exists(QUEUE_PATH);
  uint32_t n = (uint32_t)f.size();
  if (n == 0) { f.close(); return true; }
  bool seekOK = f.seek(n-1);
  int last = seekOK ? f.read() : -1;
  f.close();
  if (last == '\n') return true;
  Serial.println("WARNING: restoring newline after interrupted queue write");
  File w = SD.open(QUEUE_PATH, FILE_APPEND);
  if (!w) return false;
  bool ok = (w.write((uint8_t)'\n') == 1);
  w.flush(); w.close();
  return ok;
}

bool appendSample(const String &id, const String &payload) {
  if (!sdReady || !idReady) return false;
  if (!repairUnterminatedTail()) return false;
  if (queueFileSize() + id.length() + payload.length() + 16 >= MAX_QUEUE_BYTES) {
    Serial.println("CRITICAL: SD queue capacity limit reached; unacked records preserved");
    return false;
  }
  String integrityText = id + "\t" + payload;
  String line = id + "\t" + String(fnv1a(integrityText), HEX) + "\t" + payload + "\n";
  uint32_t before = queueFileSize();
  File f = SD.open(QUEUE_PATH, FILE_APPEND);
  if (!f) return false;
  size_t written = f.print(line);
  f.flush();
  uint32_t after = (uint32_t)f.size();
  f.close();
  if (written != line.length() || after != before + line.length()) {
    Serial.println("ERROR: queue append not fully verified; possible partial tail");
    return false;
  }
  Serial.printf("SD saved %s (%lu pending bytes)\n",
    id.c_str(), (unsigned long)(after-queueCursor));
  return true;
}

struct QueueRecord {
  String id;
  String payload;
  String raw;
  uint32_t endOffset = 0;
  bool complete = false;
  bool valid = false;
};

bool readNextRecord(QueueRecord &record) {
  File f = SD.open(QUEUE_PATH, FILE_READ);
  if (!f) return false;
  uint32_t size = (uint32_t)f.size();
  if (queueCursor >= size || !f.seek(queueCursor)) { f.close(); return false; }

  record.raw.reserve(2900);
  while (f.available()) {
    int c = f.read();
    if (c == '\n') { record.complete = true; break; }
    if (record.raw.length() < MAX_QUEUE_LINE) record.raw += (char)c;
    else { // Consume oversized corrupt record without excessive RAM use.
      do { c = f.read(); } while (c != '\n' && c >= 0);
      record.complete = (c == '\n');
      break;
    }
  }
  record.endOffset = (uint32_t)f.position();
  f.close();
  if (!record.complete) return true; // Retry after next boot/recovery.
  if (record.raw.endsWith("\r")) record.raw.remove(record.raw.length()-1);
  int tab1 = record.raw.indexOf('\t');
  int tab2 = record.raw.indexOf('\t', tab1+1);
  if (tab1 < 1 || tab2 <= tab1+1) return true;
  record.id = record.raw.substring(0, tab1);
  String checksumText = record.raw.substring(tab1+1, tab2);
  record.payload = record.raw.substring(tab2+1);
  if (record.id.length() > 100 || record.payload.length() == 0 ||
      !record.payload.startsWith("{")) return true;
  char *endptr = nullptr;
  uint32_t expected = (uint32_t)strtoul(checksumText.c_str(), &endptr, 16);
  if (!endptr || *endptr != '\0') return true;
  record.valid = fnv1a(record.id + "\t" + record.payload) == expected;
  // The checksum was validated. The raw line duplicates the JSON payload;
  // release its heap allocation before opening any TLS connection.
  record.raw = String();
  return true;
}

bool quarantineRecord(const QueueRecord &record) {
  File bad = SD.open(BAD_PATH, FILE_APPEND);
  if (!bad) return false;
  size_t n = bad.println(record.raw);
  bad.flush(); bad.close();
  return n > record.raw.length();
}

void deleteDrainedQueue() {
  uint32_t size = queueFileSize();
  if (size == 0 || queueCursor != size) return;
  if (!SD.remove(QUEUE_PATH)) {
    Serial.println("WARNING: could not remove fully acknowledged queue");
    return;
  }
  if (!saveCheckpoint(0)) Serial.println("WARNING: zero cursor checkpoint needs recovery on next boot");
  else Serial.println("SD queue drained and recycled");
}

// -------------------- GOOGLE APPS SCRIPT HTTP --------------------
bool createClient(WiFiClientSecure &client) {
  if (!BENCH_INSECURE_TLS) {
    Serial.println("TLS cert verification not configured: upload disabled");
    return false;
  }
  client.setInsecure(); // BENCH ONLY: vulnerable to interception or forged acks.
  client.setTimeout(20000); // longer ACK window for growing Google Sheets
  return true;
}

void postSample(const String &json) {
  WiFiClientSecure client;
  if (!createClient(client)) return;
  HTTPClient http;
  http.setTimeout(20000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!http.begin(client, SCRIPT_URL)) { Serial.println("POST: begin failed"); return; }
  http.addHeader("Content-Type", "application/json");
  // Inject the token into the network request, not the persistent SD record.
  String body = "{\"token\":" + jsonEscape(API_TOKEN) + "," + json.substring(1);
  int code = http.POST(body);
  Serial.printf("POST: HTTP %d (302 is redirect, NOT an acknowledgment)\n", code);
  if (code < 0) Serial.println(http.errorToString(code));
  http.end();
}

// Manual Apps Script acknowledgement redirects (v1.6.1 bench fix).
// The Apps Script /exec origin often returns HTTP 302 to a different
// hostname (script.googleusercontent.com). A fresh TLS client is created
// for EACH hop instead of relying on HTTPClient's automatic cross-host
// redirect handling. Never print a Location URL: its query may be sensitive.
int ackGetOneHop(const String &url, const char *hop, String &reply, String &nextUrl) {
  // The caller enforces the allowed host for any redirect. Every call creates
  // and disposes of its own HTTPClient and WiFiClientSecure on the stack.
  int code = -1;
  {
    WiFiClientSecure client;
    if (!createClient(client)) return -1;
    HTTPClient http;
    http.setTimeout(20000);
    http.setReuse(false);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    if (!http.begin(client, url)) {
      Serial.printf("ACK %s: begin failed\n", hop);
      return -1;
    }
    if (strcmp(hop, "googleusercontent") == 0) {
      Serial.printf("ACK second-hop pre: urlLen=%u free=%u maxBlock=%u\n",
        (unsigned)url.length(), (unsigned)ESP.getFreeHeap(),
        (unsigned)ESP.getMaxAllocHeap());
    }
    code = http.GET();
    if (code == HTTP_CODE_OK) reply = http.getString();
    if (code == HTTP_CODE_FOUND || code == HTTP_CODE_SEE_OTHER ||
        code == HTTP_CODE_MOVED_PERMANENTLY || code == HTTP_CODE_TEMPORARY_REDIRECT) {
      nextUrl = http.getLocation();
    }
    if (code < 0) {
      char tlsError[160] = {0};
      int tlsCode = client.lastError(tlsError, sizeof(tlsError));
      Serial.printf("ACK %s: HTTP %d (%s), TLS error=%d detail=%s, freeHeap=%u maxBlock=%u\n",
        hop, code, http.errorToString(code).c_str(), tlsCode,
        tlsError[0] ? tlsError : "(none)",
        (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    } else {
      Serial.printf("ACK %s: HTTP %d, freeHeap=%u maxBlock=%u\n",
        hop, code,
        (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    }
    http.end();
    client.stop();
  }
  return code;
}

// Only permit Apps Script's documented HTTPS content-delivery hostname.
// Reject HTTP or arbitrary redirect destinations to avoid sending network
// requests to untrusted hosts. Do not log the signed URL or API token.
bool trustedAckRedirect(const String &url) {
  return url.startsWith("https://script.googleusercontent.com/") &&
    url.length() <= 8192;
}

bool verifyServerAck(const String &id, bool requireInverter, bool requireBattery) {
  String url = String(SCRIPT_URL) + "?op=" +
    (requireBattery ? "ack_v3" : (requireInverter ? "ack_v2" : "ack"))
      + "&id=" + id + "&token=" + API_TOKEN;
  String reply;
  String redirect;
  int code = ackGetOneHop(url, "origin", reply, redirect);
  if (code == HTTP_CODE_FOUND || code == HTTP_CODE_SEE_OTHER ||
      code == HTTP_CODE_MOVED_PERMANENTLY || code == HTTP_CODE_TEMPORARY_REDIRECT) {
    if (!trustedAckRedirect(redirect)) {
      Serial.println("ACK: unexpected/missing redirect destination; keeping SD record");
      code = -1;
    } else {
      // The first TLS connection is fully closed before this next one opens.
      String furtherRedirect;
      code = ackGetOneHop(redirect, "googleusercontent", reply, furtherRedirect);
      if (code >= 300 && code < 400) {
        Serial.println("ACK: unexpected second redirect; keeping SD record");
        code = -1;
      }
    }
  }
  reply.trim();
  String expected = requireBattery
    ? "{\"ok\":true,\"id\":\"" + id + "\",\"found\":true,\"inv\":true,\"bms\":true}"
    : (requireInverter
      ? "{\"ok\":true,\"id\":\"" + id + "\",\"found\":true,\"inv\":true}"
      : "{\"ok\":true,\"id\":\"" + id + "\",\"found\":true}");
  bool confirmed = (code == HTTP_CODE_OK && reply == expected);
  Serial.printf("ACK GET %s: HTTP %d; %s\n",
    requireBattery ? "V3(SE+SW+INV+BMS)" :
      (requireInverter ? "V2(SE+SW+INV)" : "LEGACY(SE+SW)"), code,
    confirmed ? "SERVER CONFIRMED REQUIRED ROWS" : "not confirmed; retaining SD record");
  if (!confirmed && reply.length()) {
    Serial.print("ACK response (first 220 chars): ");
    Serial.println(reply.substring(0, 220));
  }
  return confirmed;
}

void processQueue() {
  if (!SCRIPT_URL[0] || !API_TOKEN[0] || !sdReady || !idReady || WiFi.status() != WL_CONNECTED) return;
  deleteDrainedQueue();
  if (queueCursor >= queueFileSize()) return;
  QueueRecord record;
  if (!readNextRecord(record) || !record.complete) return;

  if (!record.valid) {
    Serial.printf("WARNING: corrupted queue line at offset %lu\n", (unsigned long)queueCursor);
    if (quarantineRecord(record) && saveCheckpoint(record.endOffset)) {
      quarantinedLines++;
      Serial.println("Corrupt line quarantined; proceeding (data may be incomplete)");
    }
    return;
  }

  // A retry may POST the same sample again. Apps Script deduplicates it.
  // This reduces traffic versus a preflight GET for every new sample.
  postSample(record.payload);
  // Legacy and v1.4 backlogs keep their original two/three-row ACK contract.
  // Only v1.6 schema=3 samples require the added Battery_Log row.
  bool requireBattery = record.payload.indexOf("\"schema_version\":3") >= 0;
  bool requireInverter = requireBattery || record.payload.indexOf("\"schema_version\":2") >= 0;
  // Release the full JSON copy before TLS handshakes for ACK origin + redirect.
  record.payload = String();
  Serial.printf("ACK memory preflight: free=%u maxBlock=%u\n",
    (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
  if (verifyServerAck(record.id, requireInverter, requireBattery)) {
    nextRetryDelayMs = SEND_RETRY_MS;
    if (saveCheckpoint(record.endOffset)) {
      successfulAcks++;
      Serial.printf("DELIVERED %s, total acknowledgments: %lu\n",
        record.id.c_str(), (unsigned long)successfulAcks);
      deleteDrainedQueue();
    }
  } else {
    nextRetryDelayMs = (nextRetryDelayMs < FAILED_RETRY_MIN_MS)
      ? FAILED_RETRY_MIN_MS
      : ((nextRetryDelayMs >= FAILED_RETRY_MAX_MS / 2)
          ? FAILED_RETRY_MAX_MS : nextRetryDelayMs * 2);
    Serial.printf("ACK retry backoff: %lu ms\n", (unsigned long)nextRetryDelayMs);
  }
}

// -------------------- ESP32 INIT AND LOOP --------------------
void printStatus(const char *name, const VictronData &d) {
  Serial.printf("%s: %s | Battery %.2f V | Charge %.2f A | PV %.2f V / %d W | Valid %lu | Invalid %lu\n",
    name, isFresh(d) ? "ONLINE" : "OFFLINE",
    d.batteryVoltage, d.chargeCurrent, d.pvVoltage, d.pvPower,
    (unsigned long)d.validFrames, (unsigned long)d.invalidFrames);
}

// -------------------- EXPERTPOWER BMS POLL TASK + SNAPSHOTS --------------------
// The user-validated Monitor implementation owns UART2 (GPIO16/17) in ONE
// FreeRTOS task. The main loop can block on Google HTTPS for seconds, so
// calling battery.update() only from loop() would miss many 9600-baud replies.
// Keep the battery single-owner; main thread reads a protected POD snapshot.
void batteryReaderTask(void *parameter) {
  (void)parameter;
  for (;;) {
    if (xSemaphoreTake(batteryMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      battery.update();
      xSemaphoreGive(batteryMutex);
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

bool copyBatterySnapshot(ep48100::Telemetry &copy) {
  if (!batteryPollReady || !batteryMutex) return false;
  if (xSemaphoreTake(batteryMutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
  copy = battery.telemetry();
  xSemaphoreGive(batteryMutex);
  return true;
}

// Copy both peers and discovery state atomically. SD schema 3 continues to
// serialize address 1 only; no changes to old queue/ACK semantics.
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
static bool bmsUsable(const ep48100::Telemetry& t,uint32_t now) {
  return t.linkState(now)==ep48100::LinkState::Online &&
    t.analog.cellCount==16 && t.analog.fullCentiAh>0 &&
    t.analog.remainingCentiAh<=t.analog.fullCentiAh;
}
static void formatBmsPair(char* out,size_t cap,const BatteryPair& p,uint32_t now) {
  char one[24]="N/A",two[24]="N/A",bank[100]="UNAVAILABLE (need two fresh valid peers)";
  if(p.first.analogFresh(now)&&p.first.analog.fullCentiAh)snprintf(one,sizeof one,"%.2f",p.first.analog.socPct());
  if(p.second.analogFresh(now)&&p.second.analog.fullCentiAh)snprintf(two,sizeof two,"%.2f",p.second.analog.socPct());
  if(bmsUsable(p.first,now)&&bmsUsable(p.second,now)) {
    const auto& a=p.first.analog;const auto& b=p.second.analog;
    const float remain=a.remainingAh()+b.remainingAh(), full=a.fullAh()+b.fullAh();
    snprintf(bank,sizeof bank,"SOC=%.2f%% I=%+.2fA P=%+.1fW Ah=%.2f/%.2f (candidate)",100.0f*remain/full,a.currentA()+b.currentA(),a.powerW()+b.powerW(),remain,full);
  }
  char found[64]="";size_t used=0;
  for(uint8_t a=1;a<=15;++a)if(p.found&(1u<<a)) {
    int n=snprintf(found+used,sizeof found-used,"%s%u",used?",":"",unsigned(a));
    if(n>0 && size_t(n)<sizeof found-used)used+=size_t(n);
  }
  snprintf(out,cap,"BMS scan=%s checked=0x%04X responding=%s\nBMS addr=1 %s SOC=%s errors=%lu | addr=%u %s SOC=%s errors=%lu\nBMS BANK %s",p.scanning?"RUNNING":"DONE",unsigned(p.checked),used?found:"none",ep48100::linkText(p.first.linkState(now)),one,(unsigned long)p.first.errors,unsigned(p.peer),ep48100::linkText(p.second.linkState(now)),two,(unsigned long)p.second.errors,bank);
}
// USB console reporter, separate from the version-3 SD/cloud battery record.
void printBatteryStatus(const ep48100::Telemetry &t, uint32_t now, uint8_t address=1) {
  Serial.printf("BMS ADDRESS %u\n",unsigned(address));
  const bool af=t.analogFresh(now);
  const bool sf=t.statusFresh(now);
  const char *link=ep48100::linkText(t.linkState(now));
  const char *mode=ep48100::modeText(t.mode(now));
  Serial.printf("BMS: %s | mode %s | analog %s | status %s | ok(A/S) %lu/%lu | errors %lu consecutive %lu | last_ok_age ",
    link, mode, af?"FRESH":"STALE", sf?"FRESH":"STALE",
    (unsigned long)t.okAnalog, (unsigned long)t.okStatus,
    (unsigned long)t.errors, (unsigned long)t.consecutiveErrors);
  if (t.lastSuccessfulReadMs) Serial.printf("%lums\n", (unsigned long)(now-t.lastSuccessfulReadMs));
  else Serial.println("NEVER");
  if (!af) {
    Serial.println("BMS DATA: withheld (analog stale/not received)");
  } else {
    const auto &x=t.analog;
    Serial.printf("BMS DATA: V %.3f | I %+.2f A | P %+.1f W | SOC %.2f%% | Ah remain %.2f full %.2f design %.2f | SOH ratio %.2f%% | cycles %u\n",
      x.voltageV(), x.currentA(), x.powerW(), x.socPct(), x.remainingAh(),
      x.fullAh(), x.designAh(), x.sohPct(), (unsigned)x.cycles);
    Serial.printf("BMS CELLS: %u cells | min %u max %u delta %u mV\n",
      (unsigned)x.cellCount, (unsigned)x.minCellMv,
      (unsigned)x.maxCellMv, (unsigned)x.imbalanceMv());
    for (uint8_t i=0;i<x.cellCount;i++) {
      Serial.printf("  C%02u=%u mV%s",(unsigned)(i+1),(unsigned)x.cellMillivolts[i],
        ((i+1)%4==0 || i+1==x.cellCount)?"\n":" | ");
    }
    Serial.print("BMS TEMP:");
    for (uint8_t i=0;i<x.temperatureCount;i++) {
      Serial.printf(" %s=%.1f C%s",ep48100::temperatureLabel(i),x.temperatureC[i],
        i+1==x.temperatureCount?"\n":" |");
    }
    if (!x.temperatureCount) Serial.println(" none");
  }
  if (sf) {
    Serial.printf("BMS STATUS: raw[31]=0x%02X (CHG bit 0x20=%s); alarm bits UNVERIFIED\n",
      (unsigned)t.status.activityByte, t.status.chargingActivity?"SET":"clear");
  } else Serial.println("BMS STATUS: withheld (status stale/not received)");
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
  SueloZetawale::Reading inv{};
};
static FieldPower fieldPower(uint32_t now) {
  FieldPower p;
  for(float& v:p.row.values)v=NAN;
  bool got=copySnapshots(p.se,p.sw);p.seOk=got&&isFresh(p.se);p.swOk=got&&isFresh(p.sw);
  auto& v=p.row.values;v[0]=p.seOk;v[4]=p.swOk;
  if(p.seOk){v[1]=p.se.pvVoltage;v[2]=p.se.pvPower;v[3]=p.se.chargeCurrent;}
  if(p.swOk){v[5]=p.sw.pvVoltage;v[6]=p.sw.pvPower;v[7]=p.sw.chargeCurrent;}
  p.lan.at=now;p.lan.valid=true;p.lan.equipmentKnown=true;p.lan.displayState="OK";
  if(p.seOk||p.swOk)p.lan.knownSolarW=(p.seOk?p.se.pvPower:0)+(p.swOk?p.sw.pvPower:0);
  p.lan.solarComplete=p.seOk&&p.swOk;
  if(p.lan.solarComplete){p.lan.solarW=p.lan.knownSolarW;v[22]=p.lan.solarW;}
  p.gotPair=copyBatteryPair(p.pair);
  if(p.gotPair){
    for(unsigned i=0;i<2;i++){
      const auto& t=i?p.pair.second:p.pair.first;
      if(!t.analogFresh(now)||!t.analog.fullCentiAh||t.analog.remainingCentiAh>t.analog.fullCentiAh)continue;
      unsigned k=8+5*i;const auto& a=t.analog;
      v[k]=a.voltageV();v[k+1]=a.currentA();v[k+2]=a.socPct();v[k+3]=a.remainingAh();v[k+4]=a.fullAh();
    }
    if(bmsUsable(p.pair.first,now)&&bmsUsable(p.pair.second,now)){
      const auto& a=p.pair.first.analog;const auto& b=p.pair.second.analog;
      v[18]=100.0f*(a.remainingAh()+b.remainingAh())/(a.fullAh()+b.fullAh());
      v[19]=a.currentA()+b.currentA();v[20]=a.powerW()+b.powerW();
      p.lan.soc10=lroundf(v[18]*10);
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
  uint32_t now=millis();auto p=fieldPower(now);PmonReplyPrint out(true);
  out.printf("DEVICE=PMON VERSION=%s BUILD=%lu uptime_s=%lu IP=%s RSSI=%ld heap=%lu min_heap=%lu\n",VERSION,(unsigned long)BUILD,(unsigned long)(now/1000),WiFi.localIP().toString().c_str(),(long)WiFi.RSSI(),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap());
  for(unsigned i=0;i<2;i++){const auto& d=i?p.sw:p.se;bool ok=i?p.swOk:p.seOk;
    out.printf("VICTRON %s online=%d pv_v=%.2f pv_w=%.1f battery_v=%.2f charge_a=%.2f age_ms=%lu valid=%lu invalid=%lu\n",i?"SW":"SE",ok,ok?d.pvVoltage:NAN,ok?float(d.pvPower):NAN,ok?d.batteryVoltage:NAN,ok?d.chargeCurrent:NAN,(unsigned long)(d.validFrames?now-d.lastValidFrame:UINT32_MAX),(unsigned long)d.validFrames,(unsigned long)d.invalidFrames);}
  if(p.gotPair)for(unsigned i=0;i<2;i++){const auto& t=i?p.pair.second:p.pair.first;const auto& a=t.analog;bool ok=t.analogFresh(now);
    out.printf("BMS addr=%u %s v=%.3f a=%.2f w=%.1f soc=%.2f remaining_ah=%.2f full_ah=%.2f cycles=%d cell_delta_mv=%d age_ms=%lu errors=%lu\n",i?p.pair.peer:1,ep48100::linkText(t.linkState(now)),ok?a.voltageV():NAN,ok?a.currentA():NAN,ok?a.powerW():NAN,ok&&a.fullCentiAh?a.socPct():NAN,ok?a.remainingAh():NAN,ok?a.fullAh():NAN,ok?int(a.cycles):-1,ok?int(a.imbalanceMv()):-1,(unsigned long)(t.lastSuccessfulReadMs?now-t.lastSuccessfulReadMs:UINT32_MAX),(unsigned long)t.errors);}
  auto& v=p.row.values;
  out.printf("BANK soc=%.2f current_a=%.2f power_w=%.1f known_solar_w=%ld complete=%d\n",v[18],v[19],v[20],(long)p.lan.knownSolarW,p.lan.solarComplete);
  auto stats=SueloZetawale::latestStats();
  out.printf("INVERTER online=%d ac_w=%.1f calibration=PROVISIONAL age_ms=%lu good=%lu bad=%lu SD_ready=%d cloud_ready=%d OTA_ready=%d\n",p.inv.available&&p.inv.fresh,v[21],(unsigned long)p.inv.ageMs,(unsigned long)stats.goodFrames,(unsigned long)stats.badFrames,sdReady,cloudReady,otaReady);
}
static bool fieldCommand(const char* s) {
  PmonReplyPrint out;
  if(!strcmp(s,"lan status")){pmonLan.status(out);return true;}
  if(!strncmp(s,"lan ",4)){
    char peer[8]{},ip[16]{},key[65]{},extra;
    bool ok=sscanf(s,"lan %7s %15s %64s %c",peer,ip,key,&extra)==3&&(!strcmp(peer,"sup")||!strcmp(peer,"hmi"))&&pmonLan.configure(!strcmp(peer,"hmi"),ip,key);
    memset(key,0,sizeof key);out.println(ok?"LAN configuration queued; verify lan status":"LAN configuration rejected");return ok;
  }
  if(!strcmp(s,"sheets status")){if(cloudReady){cloud.printStatus(out);cloud.printSyncStatus(out);}else out.println("Sheets service unavailable");return true;}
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
  VictronData se,sw; bool pair=copySnapshots(se,sw); bool seOk=pair&&isFresh(se), swOk=pair&&isFresh(sw);
  ep48100::Telemetry bms; bool bmsOk=copyBatterySnapshot(bms)&&bms.analogFresh(millis());
  auto inv=SueloZetawale::latestReading(); bool invOk=inv.available&&inv.fresh;
  char a[24]="N/A",b[24]="N/A",soc[24]="N/A",load[24]="N/A",solar[24]="N/A";
  if(seOk)snprintf(a,sizeof a,"%d",se.pvPower); if(swOk)snprintf(b,sizeof b,"%d",sw.pvPower);
  if(seOk&&swOk)snprintf(solar,sizeof solar,"%ld",long(se.pvPower)+long(sw.pvPower));
  if(bmsOk)snprintf(soc,sizeof soc,"%.2f",bms.analog.socPct());
  if(invOk)snprintf(load,sizeof load,"%.1f",inv.acWatts);
  snprintf(out,cap,"DEVICE=PMON VERSION=%s BUILD=%lu\nSE pv_w=%s\nSW pv_w=%s\nsolar_w=%s\nBMS address=1 soc_pct=%s (single battery; not bank SOC)\ninverter_ac_w=%s (provisional calibration)\nSD ready=%d; field journal\nIP=%s; OTA ready=%d",VERSION,(unsigned long)BUILD,a,b,solar,soc,load,int(sdReady),net.connected()?WiFi.localIP().toString().c_str():"UNAVAILABLE",int(otaReady));
}
static void pmonReply(const char* s,bool diag=false) {Serial.println(s);mqtt.reply(s,diag);}
static void pmonOtaStatus(){
  char s[230];snprintf(s,sizeof s,"OTA ready=%d state=%u candidate=%lu http=%d installer=%d bytes=%lu error=%d",int(otaReady),unsigned(otaPoll.stateCode()),(unsigned long)otaPoll.candidateBuild(),otaPoll.lastHttp(),int(otaInstaller.state()),(unsigned long)otaInstaller.bytesWritten(),otaInstaller.lastError());pmonReply(s);
}
static void servicePmonNetwork(uint32_t now){
  if(uint32_t(now-lastMqttSnapshot)>=1000 || !lastMqttSnapshot){lastMqttSnapshot=now;suelo::AwgMqttService::Snapshot snap{};snap.at=now;snap.valid=true;snap.blocked=otaInstalling;makePmonStatus(snap.text,sizeof snap.text);mqtt.publish(snap);}
  suelo::AwgMqttService::Request req{};
  if(mqtt.take(req,otaInstalling)){
    const char* s=req.command; bool accepted=true;
    if(!strcmp(s,"status")){char report[380];makePmonStatus(report,sizeof report);pmonReply(report);}
    else if(!strcmp(s,"diag"))fieldDiag();
    else if(!strncmp(s,"lan ",4)||!strncmp(s,"sheets ",7)||!strncmp(s,"sync ",5))accepted=fieldCommand(s);
    else if(!strcmp(s,"bms status")){BatteryPair p;char report[480];if(copyBatteryPair(p)){formatBmsPair(report,sizeof report,p,now);pmonReply(report);}else{pmonReply("BMS unavailable");accepted=false;}}
    else if(!strcmp(s,"bms scan")){accepted=requestBmsScan();pmonReply(accepted?"BMS read-only scan started (1..15); use bms status":"BMS scan busy or unavailable");}
    else if(!strncmp(s,"bms peer ",9)){char* end=nullptr;long a=strtol(s+9,&end,10);accepted=end!=s+9&&*end=='\0'&&a>=2&&a<=15&&setBmsPeer(uint8_t(a));pmonReply(accepted?"BMS peer saved; verify physical identity":"BMS peer rejected; use 2..15");}
    else if(!strcmp(s,"help"))pmonReply("status | diag | version | wifi status | bms scan/status/peer N | lan status/hmi IP KEY/sup IP KEY | sheets status/url/key/save/on/off | sync status/now | ota status/check/update | reboot");
    else if(!strcmp(s,"version")){char b[100];snprintf(b,sizeof b,"DEVICE=PMON VERSION=%s BUILD=%lu",VERSION,(unsigned long)BUILD);pmonReply(b);}
    else if(!strcmp(s,"wifi status")){char b[100];snprintf(b,sizeof b,"WIFI connected=%d IP=%s",int(net.connected()),net.connected()?WiFi.localIP().toString().c_str():"UNAVAILABLE");pmonReply(b);}
    else if(!strcmp(s,"ota status"))pmonOtaStatus();
    else if(!strcmp(s,"ota check")||!strcmp(s,"ota update")){
      if(!otaReady||!net.connected()||!net.clockSynced()||otaCheckPending||otaPoll.oncePending()) {pmonReply("OTA rejected: check network/time/partition or pending request");accepted=false;}
      else if(otaPoll.requestOnce()){otaCheckPending=true;otaInstallRequested=!strcmp(s,"ota update");otaRequestAt=now;pmonReply("OTA check requested");}
      else {pmonReply("OTA request rejected");accepted=false;}
    } else if(!strcmp(s,"reboot")&&!otaCheckPending&&!otaInstalling){pmonReply("REBOOT accepted; SD queue retained");Serial.flush();ESP.restart();}
    else {pmonReply("Unsupported or busy command");accepted=false;}
    mqtt.finish(req,accepted);
  }
  if(otaCheckPending){
    if(uint32_t(now-otaRequestAt)>90000){otaPoll.cancelOnce();otaCheckPending=false;pmonReply("OTA check timeout");}
    else if(!otaPoll.oncePending()){
      otaCheckPending=false;suelo::OtaManifest m{};
      if(!otaPoll.newer(m)){pmonReply("OTA no newer validated manifest");pmonOtaStatus();}
      else if(!otaInstallRequested){pmonOtaStatus();}
      else {if(cloudReady)cloud.disable();otaInstaller.clear();otaInstaller.permit(true);if(otaInstaller.start(m,BUILD)){otaInstalling=true;pmonReply("OTA download requested");}else{otaInstaller.permit(false);pmonReply("OTA installer rejected");if(cloudReady&&cloudWanted)cloud.enable();}}
    }
  }
  if(otaInstalling){
    if(!net.connected())otaInstaller.permit(false);
    auto state=otaInstaller.state();
    if(state==suelo::OtaInstaller::VERIFIED){if(otaInstaller.activate()){Serial.println("OTA verified; rebooting");Serial.flush();ESP.restart();}else{otaInstaller.permit(false);otaInstalling=false;pmonReply("OTA activation failed");if(cloudReady&&cloudWanted)cloud.enable();}}
    else if(state==suelo::OtaInstaller::FAILED){otaInstaller.permit(false);otaInstalling=false;pmonReply("OTA failed; running image retained");if(cloudReady&&cloudWanted)cloud.enable();pmonOtaStatus();}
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
  // UART0 RX was already initialized on GPIO27, using its hardware FIFO.
  // The existing 2 ms background reader drains both hardware UARTs.
  BaseType_t taskResult = xTaskCreatePinnedToCore(
    victronReaderTask, "VictronRX", 8192, nullptr, 2, nullptr, 1);
  if (taskResult != pdPASS) {
    Serial.println("FATAL: UART reader task allocation failed");
    return;
  }

  batteryMutex = xSemaphoreCreateMutex();
  if (!batteryMutex) {
    Serial.println("ERROR: BMS mutex allocation failed (BMS disabled; Victrons continue)");
  } else {
    battery.setPeriods(5000, 15000);
    battery.begin(9600, PIN_BMS_RX, PIN_BMS_TX); // Hardware UART2, 8N1
    Preferences p;if(p.begin("pmonfield",true)){uint8_t a=p.getUChar("bms_peer",2);if(a>=2&&a<=15)battery.setPeer(a);p.end();}
    BaseType_t bmsTask = xTaskCreatePinnedToCore(
      batteryReaderTask, "EP48100", 8192, nullptr, 2, nullptr, 1);
    batteryPollReady = (bmsTask == pdPASS);
    Serial.printf("BMS UART2: %s | RX=%d TX=%d | 9600 8N1 | peers 1,2 | read-only scan 1..15 at boot\n",
      batteryPollReady ? "POLLING" : "TASK FAILED", PIN_BMS_RX, PIN_BMS_TX);
    if (!batteryPollReady) batteryUart.end();
  }

  // Retire the old uploader/queue path; never erase legacy /queue.log or checkpoints.
  // One filesystem owner: shared SD worker only.
  sdReady=fieldSd.begin(SD_CS,SD_SCK,SD_MOSI,SD_MISO);
  pmonLan.begin("PMON",VERSION,BUILD);
  // ConnectivityService is the only Wi-Fi/SNTP owner.
  const bool transportReady=suelo::HttpsTransport::begin();
  if(networkReady && transportReady && !mqtt.begin("PMON",VERSION,BUILD,net)) Serial.println("MQTT initialization failed");
  cloudReady=transportReady&&cloud.begin("PMON",net,fieldSd,sdReady,VERSION,BUILD);
  if(cloudReady){cloud.setStorageEnabled(sdReady);Preferences p;if(p.begin("pmonfield",true)){cloudWanted=p.getBool("sheets_on",false);p.end();}if(cloudWanted)cloud.enable();}
  otaPoll.enable(false);
  otaReady=networkReady && transportReady && otaPoll.begin("PMON",net,VERSION,BUILD) && otaInstaller.begin();
  if(!otaReady) Serial.println("OTA unavailable (check partition layout / service initialization)");
  Serial.println("PMON field journal; legacy SD files retained. SUP live acquisition read-only.");
  lastSample = millis();
  lastSend = millis();
  lastStatus = millis();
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
    if(!otaInstalling&&cloudReady&&cloud.samplingEnabled()&&uint32_t(now-lastFieldSample)>=60000){lastFieldSample=now;if(!cloud.enqueue(p.row))Serial.println("PMON telemetry sample not queued");}}
  if(uint32_t(now-lastStatus)>=STATUS_INTERVAL_MS){lastStatus=now;VictronData se,sw;if(copySnapshots(se,sw)){printStatus("SE",se);printStatus("SW",sw);}SueloZetawale::report();}
  servicePmonNetwork(now);
  delay(5);
}
