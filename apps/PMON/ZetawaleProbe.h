#pragma once
/*
 * SUELO Zetawale GXTK-48V-2500 receiver v1.4 — GPIO32, passive / read-only.
 *
 * BENCH CIRCUIT (NOT ISOLATED):
 *   RED 5V data -> 47k -> 2N3904 base
 *   BLACK -> 2N3904 emitter AND ESP32 GND ONLY if grounds verified safe
 *   collector -> ESP32 GPIO32; 10k pullup GPIO32 to ESP32 3.3V
 *   YELLOW 12V: NOT CONNECTED; GREEN: NOT CONNECTED
 *
 * ISR only enqueues timestamps; worker task filters glitches/decodes.
 * Repeated byte pairs + conservative sanity check prevent reporting garbage.
 * Latest packet is published with its original receive timestamp.
 * This header does not modify SD records, cloud uploads or other UARTs.
 *
 * Requires ZetawaleDecoderCore.h in the same sketch directory.
 */
#include <Arduino.h>
#include "ZetawaleDecoderCore.h"

namespace SueloZetawale {

static constexpr uint8_t PIN = 32;
static constexpr uint16_t RING_LENGTH = 2048; // power of two
static constexpr uint16_t RING_MASK = RING_LENGTH - 1;
static constexpr uint32_t FRESH_MS = 5000;

struct Edge {
  uint32_t timeUs;
  uint8_t level;
};

static Edge edgeRing[RING_LENGTH];
static volatile uint16_t writeHead = 0;
static volatile uint16_t readTail = 0;
static volatile uint32_t ringOverflows = 0;
static volatile uint32_t taskLoops = 0;
static volatile uint16_t maxRingUsed = 0;

static DecoderCore decoder;
static portMUX_TYPE publishedMux = portMUX_INITIALIZER_UNLOCKED;
static DecoderStats publishedStats;
static Packet publishedPacket;
static bool publishedPacketValid = false;
static bool begun = false;

static void IRAM_ATTR onEdge() {
  uint16_t h = writeHead;
  uint16_t next = (h + 1) & RING_MASK;
  if (next == readTail) {
    ++ringOverflows;
    return;
  }
  edgeRing[h].timeUs = micros();
  edgeRing[h].level = (uint8_t)digitalRead(PIN);
  writeHead = next;
}

static void publishSnapshot() {
  Packet p;
  bool available = decoder.latest(p);
  portENTER_CRITICAL(&publishedMux);
  publishedStats = decoder.counters;
  if (available) {
    publishedPacket = p;
    publishedPacketValid = true;
  }
  portEXIT_CRITICAL(&publishedMux);
}

static void receiverTask(void *) {
  uint32_t lastPublishAt = millis();
  for (;;) {
    uint16_t queuedBefore = (writeHead - readTail) & RING_MASK;
    if (queuedBefore > maxRingUsed) maxRingUsed = queuedBefore;
    uint16_t drained = 0;
    while (readTail != writeHead && drained < 768) {
      uint16_t index = readTail;
      Edge e = edgeRing[index];
      readTail = (index + 1) & RING_MASK;
      decoder.onRawEdge(e.timeUs, e.level);
      ++drained;
    }
    uint16_t used = (writeHead - readTail) & RING_MASK;
    if (used > maxRingUsed) maxRingUsed = used;
    if (used == 0) decoder.flush(micros());
    if ((uint32_t)(millis() - lastPublishAt) >= 100UL) {
      publishSnapshot();
      lastPublishAt = millis();
    }
    ++taskLoops;
    if (used == 0) vTaskDelay(1);
    else taskYIELD();
  }
}

static bool begin() {
  if (begun) return true;
  pinMode(PIN, INPUT);  // relies on external 10k pullup
  decoder.reset((uint8_t)digitalRead(PIN));
  if (xTaskCreatePinnedToCore(receiverTask, "ZetawaleRX", 5120,
                              nullptr, 2, nullptr, 1) != pdPASS) {
    Serial.println("ZET: ERROR — capture task allocation failed");
    return false;
  }
  attachInterrupt(digitalPinToInterrupt(PIN), onEdge, CHANGE);
  begun = true;
  Serial.println("ZET v1.4: GPIO32 read-only, glitch filter + paired-byte validation enabled");
  Serial.println("ZET v1.4: Local USB diagnostics only; SD/Google format unchanged");
  return true;
}

struct Reading {
  bool available = false;
  bool fresh = false;
  uint32_t ageMs = 0;
  float dcVolts = 0;
  uint8_t acVolts = 0;
  float acWatts = 0;
  uint16_t rawPower = 0;
  uint8_t systemCode = 0;
  uint8_t fanCode = 0;
  uint8_t packet[6] = {};
};

static Reading latestReading() {
  Reading r;
  Packet p;
  portENTER_CRITICAL(&publishedMux);
  r.available = publishedPacketValid;
  p = publishedPacket;
  portEXIT_CRITICAL(&publishedMux);
  if (!r.available) return r;
  memcpy(r.packet, p.bytes, 6);
  r.ageMs = (uint32_t)(micros() - p.receivedUs) / 1000UL;
  r.fresh = r.ageMs <= FRESH_MS;
  const uint16_t dcCounts = (uint16_t(p.bytes[1]) << 4) | (p.bytes[2] >> 4);
  r.dcVolts = dcCounts / 48.0f;
  r.acVolts = p.bytes[3];
  r.rawPower = (uint16_t(p.bytes[4]) << 8) | p.bytes[5];
  r.acWatts = r.rawPower / 6.4f; // Provisional local calibration, not a revenue meter
  r.systemCode = p.bytes[0] & 0x0F;
  r.fanCode = p.bytes[2] & 0x0F;
  return r;
}

static const char *systemText(uint8_t code) {
  switch (code) {
    case 2: return "NORMAL";
    case 1: return "SHUTTING_DOWN";
    case 4: return "BUTTON_DOWN";
    case 8: return "SHUTDOWN";
    default: return "UNKNOWN";
  }
}

static const char *fanText(uint8_t code) {
  switch (code) {
    case 0xB: return "OFF";
    case 0xF: return "ON";
    case 0x5: return "INV_OFF";
    default: return "UNKNOWN";
  }
}

// v1.4: read diagnostics without exposing the decoder task's mutable counters.
static DecoderStats latestStats() {
  DecoderStats stats;
  portENTER_CRITICAL(&publishedMux);
  stats = publishedStats;
  portEXIT_CRITICAL(&publishedMux);
  return stats;
}

static uint32_t overflowCount() { return ringOverflows; }

static void report() {
  static uint32_t lastGood = 0;
  static uint32_t lastBad = 0;
  static uint32_t lastGlitches = 0;
  static uint32_t lastInvalid = 0;

  DecoderStats s;
  portENTER_CRITICAL(&publishedMux);
  s = publishedStats;
  portEXIT_CRITICAL(&publishedMux);
  uint32_t overflows = ringOverflows;
  uint32_t goodDelta = s.goodFrames - lastGood;
  uint32_t badDelta = s.badFrames - lastBad;
  Serial.printf(
    "ZET RX: raw_edges=%lu clean_edges=%lu glitches=%lu (+%lu) early_rises=%lu "
    "bad_widths=%lu (+%lu) timing_faults=%lu ring_overflows=%lu ring_max_used=%u/%u\n",
    (unsigned long)s.rawEdges, (unsigned long)s.cleanEdges,
    (unsigned long)s.glitchesRejected,
    (unsigned long)(s.glitchesRejected - lastGlitches),
    (unsigned long)s.earlyRisesIgnored,
    (unsigned long)s.invalidWidths,
    (unsigned long)(s.invalidWidths - lastInvalid),
    (unsigned long)s.invalidTiming,
    (unsigned long)overflows,
    (unsigned int)maxRingUsed, (unsigned int)(RING_LENGTH - 1));
  Serial.printf(
    "ZET FRAME: good=%lu (+%lu) bad=%lu (+%lu) pair_mismatch=%lu improbable=%lu "
    "accepted=%lu gap=%lu cells=%lu bit_us=%lu high_us=%lu\n",
    (unsigned long)s.goodFrames, (unsigned long)goodDelta,
    (unsigned long)s.badFrames, (unsigned long)badDelta,
    (unsigned long)s.pairMismatchFrames, (unsigned long)s.improbableFrames,
    (unsigned long)s.acceptedPackets, (unsigned long)s.gapEvents,
    (unsigned long)s.validCells, (unsigned long)s.lastCellUs,
    (unsigned long)s.lastHighUs);
  lastGood = s.goodFrames;
  lastBad = s.badFrames;
  lastGlitches = s.glitchesRejected;
  lastInvalid = s.invalidWidths;

  Reading r = latestReading();
  if (!r.available) {
    Serial.println("ZET DATA: no validated packet yet");
    return;
  }
  Serial.printf(
    "ZET PACKET: %02X %02X %02X %02X %02X %02X | age=%lums\n",
    r.packet[0], r.packet[1], r.packet[2], r.packet[3],
    r.packet[4], r.packet[5], (unsigned long)r.ageMs);
  if (!r.fresh) {
    Serial.printf("ZET DATA: STALE (%lums), values withheld\n", (unsigned long)r.ageMs);
    return;
  }
  Serial.printf(
    "ZET DATA: DC %.2f V | AC %u V | output ~%.1f W (raw=%u, /6.4 provisional) "
    "| fan %s | status %s | age %lums\n",
    r.dcVolts, (unsigned int)r.acVolts, r.acWatts,
    (unsigned int)r.rawPower, fanText(r.fanCode),
    systemText(r.systemCode), (unsigned long)r.ageMs);
}

} // namespace SueloZetawale
