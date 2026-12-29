#pragma once
/*
  SUELO Zetawale GXTK-48V-2500 passive remote decoder v1.3.
  Hardware-independent decoder core, amenable to host-side tests.

  Input: GPIO-level edge timestamps (inverted 2N3904 collector):
    0-bit ~310 us HIGH, 1-bit ~110 us HIGH, 410 us cell-to-cell.
  Wire data: six LSB-first bytes, each transmitted twice (12 bytes = 96 cells).
  Reference: https://github.com/MAGLaboratory/inverter_decoder

  No commands are transmitted. No GPIO outputs are driven.
*/
#include <stdint.h>
#include <string.h>

namespace SueloZetawale {

struct Packet {
  uint8_t bytes[6] = {};
  uint32_t receivedUs = 0;
};

struct DecoderStats {
  uint32_t rawEdges = 0;
  uint32_t cleanEdges = 0;
  uint32_t glitchesRejected = 0;
  uint32_t earlyRisesIgnored = 0;
  uint32_t invalidTiming = 0;
  uint32_t validCells = 0;
  uint32_t bitZero = 0;
  uint32_t bitOne = 0;
  uint32_t invalidWidths = 0;
  uint32_t gapEvents = 0;
  uint32_t goodFrames = 0;
  uint32_t badFrames = 0;
  uint32_t pairMismatchFrames = 0;
  uint32_t improbableFrames = 0;
  uint32_t acceptedPackets = 0;
  uint32_t lastCellUs = 0;
  uint32_t lastHighUs = 0;
};

class DecoderCore {
 public:
  static constexpr uint32_t GLITCH_US = 35;  // Genuine shortest observed pulse ~107us
  static constexpr uint32_t MIN_CELL_US = 350;
  static constexpr uint32_t MAX_CELL_US = 490;
  static constexpr uint32_t SHORT_MIN = 65;
  static constexpr uint32_t SHORT_MAX = 175;
  static constexpr uint32_t PULSE_LONG_MIN_US = 245;
  static constexpr uint32_t PULSE_LONG_MAX_US = 365;
  static constexpr uint8_t FRAME_BITS = 96;

  DecoderStats counters;

  void reset(uint8_t initialLevel = 0) {
    counters = DecoderStats{};
    stableLevel_ = initialLevel ? 1 : 0;
    haveStable_ = true;
    pending_ = false;
    haveRise_ = false;
    haveHighWidth_ = false;
    frameBitsCount_ = 0;
    segmentCells_ = 0;
    segmentHasPacket_ = false;
    segmentHadPairMismatch_ = false;
    segmentHadImprobable_ = false;
    haveBoundary_ = false;
    available_ = false;
    lastPacket_ = Packet{};
  }

  // Called with time-ordered raw GPIO edges. Suppress a transition if it
  // reverses within GLITCH_US; delay clean edge publication by that interval.
  void onRawEdge(uint32_t atUs, uint8_t level) {
    ++counters.rawEdges;
    level = level ? 1 : 0;
    if (!haveStable_) {
      stableLevel_ = level;
      haveStable_ = true;
      return;
    }
    if (pending_) {
      if ((uint32_t)(atUs - pendingAtUs_) >= GLITCH_US) {
        commitPending();
      } else if (level == stableLevel_) {
        pending_ = false;
        ++counters.glitchesRejected;
        return;
      }
    }
    if (level == stableLevel_) {
      return;
    }
    if (!pending_) {
      pending_ = true;
      pendingAtUs_ = atUs;
      pendingLevel_ = level;
    }
  }

  // Only call after ALL timestamped queued edges have been processed.
  void flush(uint32_t nowUs) {
    if (pending_ && (uint32_t)(nowUs - pendingAtUs_) >= GLITCH_US) {
      commitPending();
    }
  }

  bool latest(Packet &out) const {
    if (!available_) return false;
    out = lastPacket_;
    return true;
  }

 private:
  uint8_t stableLevel_ = 0;
  bool haveStable_ = false;
  bool pending_ = false;
  uint32_t pendingAtUs_ = 0;
  uint8_t pendingLevel_ = 0;

  bool haveRise_ = false;
  uint32_t priorRiseUs_ = 0;
  bool haveHighWidth_ = false;
  uint32_t highWidthUs_ = 0;

  uint8_t frameBits_[FRAME_BITS] = {};
  uint8_t frameWrite_ = 0;
  uint8_t frameBitsCount_ = 0;
  uint16_t segmentCells_ = 0;
  bool segmentHasPacket_ = false;
  bool segmentHadPairMismatch_ = false;
  bool segmentHadImprobable_ = false;
  bool haveBoundary_ = false;

  Packet lastPacket_;
  bool available_ = false;

  void commitPending() {
    stableLevel_ = pendingLevel_;
    pending_ = false;
    onCleanEdge(pendingAtUs_, stableLevel_);
  }

  void clearWindow() {
    frameWrite_ = 0;
    frameBitsCount_ = 0;
  }

  void finishSegment() {
    if (haveBoundary_ && segmentCells_ != 0) {
      if (segmentHasPacket_) {
        ++counters.goodFrames;
      } else {
        ++counters.badFrames;
        if (segmentHadPairMismatch_) ++counters.pairMismatchFrames;
        if (segmentHadImprobable_) ++counters.improbableFrames;
      }
    }
    haveBoundary_ = true;
    segmentCells_ = 0;
    segmentHasPacket_ = false;
    segmentHadPairMismatch_ = false;
    segmentHadImprobable_ = false;
    clearWindow();
  }

  void onCleanEdge(uint32_t atUs, uint8_t level) {
    ++counters.cleanEdges;
    if (level == 0) {
      if (haveRise_) {
        uint32_t w = (uint32_t)(atUs - priorRiseUs_);
        // A short/long candidate is more useful than an implausible width.
        // Once captured, retain it until the following cell starts.
        if (!haveHighWidth_ && w >= 50 && w <= 380) {
          highWidthUs_ = w;
          haveHighWidth_ = true;
        }
      }
      return;
    }

    // GPIO rising edge = start of an inverted HIGH pulse.
    if (haveRise_) {
      uint32_t interval = (uint32_t)(atUs - priorRiseUs_);
      if (interval < MIN_CELL_US) {
        // Extra short-lived pulse; do not shift the 410us cell clock.
        ++counters.earlyRisesIgnored;
        return;
      }
      if (interval <= MAX_CELL_US) {
        counters.lastCellUs = interval;
        finishCell();
      } else {
        // A true frame gap is long (~hundreds of ms). A near-gap interval
        // indicates a missing or distorted bit edge, counted separately.
        if (interval < 2500UL) ++counters.invalidTiming;
        finishCell();
        ++counters.gapEvents;
        finishSegment();
      }
    }
    haveRise_ = true;
    priorRiseUs_ = atUs;
    haveHighWidth_ = false;
  }

  void finishCell() {
    if (!haveHighWidth_) {
      ++counters.invalidWidths;
      clearWindow();
      return;
    }
    counters.lastHighUs = highWidthUs_;
    uint8_t bit;
    if (highWidthUs_ >= SHORT_MIN && highWidthUs_ <= SHORT_MAX) {
      bit = 1;
      ++counters.bitOne;
    } else if (highWidthUs_ >= PULSE_LONG_MIN_US && highWidthUs_ <= PULSE_LONG_MAX_US) {
      bit = 0;
      ++counters.bitZero;
    } else {
      ++counters.invalidWidths;
      clearWindow();
      return;
    }
    ++counters.validCells;
    ++segmentCells_;
    addBit(bit);
  }

  static bool plausible(const uint8_t packet[6]) {
    // Reject obviously corrupted readings; don't overconstrain legitimate
    // shutdown/error conditions. Source documents known status and fan nibbles.
    uint8_t status = packet[0] & 0x0F;
    uint8_t fan = packet[2] & 0x0F;
    if (!(status == 0x1 || status == 0x2 || status == 0x4 || status == 0x8)) return false;
    if (!(fan == 0xB || fan == 0xF || fan == 0x5)) return false;
    uint16_t dcRaw = (uint16_t(packet[1]) << 4) | (packet[2] >> 4);
    float dc = dcRaw / 48.0f;
    if (dc < 25.0f || dc > 85.0f) return false;
    if (packet[3] > 160) return false;  // 0V may occur on shutdown
    uint16_t powerRaw = (uint16_t(packet[4]) << 8) | packet[5];
    if (powerRaw > 40000) return false; // ~6250W, above plausible transients
    return true;
  }

  void addBit(uint8_t bit) {
    frameBits_[frameWrite_] = bit;
    frameWrite_ = (frameWrite_ + 1) % FRAME_BITS;
    if (frameBitsCount_ < FRAME_BITS) ++frameBitsCount_;
    if (frameBitsCount_ != FRAME_BITS || segmentHasPacket_) return;

    uint8_t packet[6] = {};
    for (uint8_t pair = 0; pair < 6; ++pair) {
      uint8_t a = 0, b = 0;
      for (uint8_t i = 0; i < 8; ++i) {
        uint8_t pos = pair * 16 + i;
        a |= frameBits_[(frameWrite_ + pos) % FRAME_BITS] << i;
        b |= frameBits_[(frameWrite_ + pos + 8) % FRAME_BITS] << i;
      }
      if (a != b) {
        segmentHadPairMismatch_ = true;
        return;
      }
      packet[pair] = a;
    }
    if (!plausible(packet)) {
      segmentHadImprobable_ = true;
      return;
    }
    memcpy(lastPacket_.bytes, packet, 6);
    lastPacket_.receivedUs = priorRiseUs_;
    available_ = true;
    segmentHasPacket_ = true;
    ++counters.acceptedPackets;
  }
};

} // namespace SueloZetawale
