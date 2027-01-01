#pragma once
/*
 * EP48100Pace.h — minimal, read-only PACE v25 frame codec.
 * Copyright (c) 2026. You may use, modify, and redistribute this code.
 * Independently implemented from the PACE framing conventions and observed
 * ExpertPower EP48100 response; no dependency on ESPHome.
 *
 * Deliberately no write/configuration commands.
 * No Arduino dependency, suitable for inclusion in a larger firmware project.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace ep48100 {
constexpr size_t MAX_ASCII_FRAME = 512;
constexpr size_t MAX_PAYLOAD = 240;
constexpr uint8_t MAX_CELLS = 24;
constexpr uint8_t MAX_TEMPS = 8;

enum class Error : uint8_t {
  OK, LENGTH, FRAMING, NON_HEX, VERSION, ADDRESS, CHEMISTRY,
  RETURN_CODE, LENGTH_FIELD, CHECKSUM, PAYLOAD, COUNT
};

inline const char* errorText(Error e) {
  switch (e) {
    case Error::OK: return "OK";
    case Error::LENGTH: return "frame length invalid";
    case Error::FRAMING: return "bad start/end marker";
    case Error::NON_HEX: return "non-hex character";
    case Error::VERSION: return "unexpected protocol version";
    case Error::ADDRESS: return "unexpected battery address";
    case Error::CHEMISTRY: return "unexpected chemistry code";
    case Error::RETURN_CODE: return "BMS reported error";
    case Error::LENGTH_FIELD: return "encoded length mismatch";
    case Error::CHECKSUM: return "checksum mismatch";
    case Error::PAYLOAD: return "unexpected payload layout";
    case Error::COUNT: return "cell/temp count too large";
  }
  return "unknown";
}

struct Frame {
  uint8_t address = 0;
  uint8_t returnCode = 0;
  uint8_t payload[MAX_PAYLOAD] = {};
  size_t payloadLength = 0;
};

struct Analog {
  bool valid = false;
  uint8_t address = 0;
  uint8_t cellCount = 0;
  uint8_t temperatureCount = 0;
  uint16_t cellMillivolts[MAX_CELLS] = {};
  float temperatureC[MAX_TEMPS] = {};
  int16_t currentCentiamps = 0; // -18 -> -0.18 A
  uint16_t packMillivolts = 0;   // 53323 -> 53.323 V
  uint16_t remainingCentiAh = 0;
  uint16_t fullCentiAh = 0;
  uint16_t designCentiAh = 0;
  uint16_t cycles = 0;
  uint8_t trailingByte = 0;      // observed 0x5C; meaning unverified
  bool hasTrailingByte = false;
  uint16_t minCellMv = 0;
  uint16_t maxCellMv = 0;
  float voltageV() const { return packMillivolts / 1000.0f; }
  float currentA() const { return currentCentiamps / 100.0f; }
  float powerW() const { return voltageV() * currentA(); }
  float remainingAh() const { return remainingCentiAh / 100.0f; }
  float fullAh() const { return fullCentiAh / 100.0f; }
  float designAh() const { return designCentiAh / 100.0f; }
  float socPct() const { return fullCentiAh ? (100.0f * remainingCentiAh / fullCentiAh) : 0; }
  float sohPct() const { return designCentiAh ? (100.0f * fullCentiAh / designCentiAh) : 0; }
  uint16_t imbalanceMv() const { return maxCellMv - minCellMv; }
};

// ExpertPower EP48100 LCD ordering, confirmed by on-device menu.
// Temperature index 0..3: cells T1..T4, 4: PCB_T, 5: ENV_T.
inline const char* temperatureLabel(uint8_t index) {
  static const char* const names[] = {"T1", "T2", "T3", "T4", "PCB_T", "ENV_T"};
  return index < 6 ? names[index] : "UNKNOWN";
}

// Payload offset 31, bit 5 empirically correlated with LCD DSG->CHG->DSG
// and negative->positive->negative current (November 2026 test).
// This flag is NOT a complete or validated alarm-bit decoding.
constexpr size_t STATUS_ACTIVITY_OFFSET = 31;
constexpr uint8_t STATUS_CHARGING_MASK = 0x20;
struct Status {
  bool valid = false;
  bool chargingActivity = false;  // observed only; other bits unknown
  uint8_t raw[MAX_PAYLOAD] = {};
  size_t rawLength = 0;
  uint8_t activityByte = 0;
  bool alarmFlagsVerified = false; // MUST remain false until validated
};

inline Error decodeStatus(const Frame& f, Status& out) {
  out = Status{};
  // 39-byte status payload observed on EP48100 firmware "6333-3.00".
  // Byte 2 is the cell-status count (16); check bounds before indexing.
  if (f.payloadLength != 39 || f.payload[2] != 16 ||
      f.payload[1] != f.address) return Error::PAYLOAD;
  out.rawLength = f.payloadLength;
  memcpy(out.raw, f.payload, f.payloadLength);
  out.activityByte = f.payload[STATUS_ACTIVITY_OFFSET];
  out.chargingActivity = (out.activityByte & STATUS_CHARGING_MASK) != 0;
  out.valid = true;
  return Error::OK;
}

inline int nibble(char c) {
  if (c >= '0' && c <= '9') return c-'0';
  if (c >= 'A' && c <= 'F') return c-'A'+10;
  if (c >= 'a' && c <= 'f') return c-'a'+10;
  return -1;
}
inline bool hexByte(const char* p, uint8_t& v) {
  int h=nibble(p[0]), l=nibble(p[1]);
  if (h<0 || l<0) return false;
  v=uint8_t((h<<4)|l); return true;
}
inline bool hexWord(const char* p, uint16_t& v) {
  uint8_t h,l;
  if (!hexByte(p,h) || !hexByte(p+2,l)) return false;
  v=(uint16_t(h)<<8)|l; return true;
}
inline uint16_t asciiChecksum(const char* data, size_t length) {
  uint32_t sum=0;
  for (size_t i=0; i<length; ++i) sum+=uint8_t(data[i]);
  return uint16_t(0U-sum);
}
inline char digit(uint8_t n) { return "0123456789ABCDEF"[n&15]; }
inline void putByte(char* out, uint8_t b) { out[0]=digit(b>>4); out[1]=digit(b); }
inline void putWord(char* out, uint16_t w) { putByte(out,uint8_t(w>>8)); putByte(out+2,uint8_t(w)); }

// CID2 0x42: analog, 0x44: status. Both are read-only queries.
// out must have at least 21 bytes. Produces a 20-byte packet + null terminator.
inline size_t makeRequest(char out[21], uint8_t address, uint8_t cid2) {
  if (address > 15 || (cid2 != 0x42 && cid2 != 0x44)) return 0;
  // Standard PACE length of two ASCII hex characters (one data byte): E002
  memcpy(out, "~25004600E00200FFFF\r", 20);
  putByte(out+3,address);
  putByte(out+7,cid2);
  putByte(out+13,address);
  const uint16_t checksum=asciiChecksum(out+1, 14); // indices 1..14
  putWord(out+15,checksum);
  out[19]='\r';
  out[20]='\0';
  return 20;
}

// PACE response: ~ VER ADR CID1 RTN LENGTH DATA CHECKSUM CR
inline Error parseFrame(const char* text, size_t size, uint8_t expectedAddress, Frame& frame) {
  frame=Frame{};
  if (size < 18 || size > MAX_ASCII_FRAME) return Error::LENGTH;
  if (text[0]!='~' || text[size-1]!='\r') return Error::FRAMING;
  if (((size-18)&1)!=0) return Error::LENGTH;
  for (size_t i=1;i<size-1;i++) if (nibble(text[i])<0) return Error::NON_HEX;
  uint8_t version,address,chem,ret;
  uint16_t lengthField,reportedChecksum;
  if (!hexByte(text+1,version) || !hexByte(text+3,address) ||
      !hexByte(text+5,chem) || !hexByte(text+7,ret) ||
      !hexWord(text+9,lengthField) || !hexWord(text+size-5,reportedChecksum)) return Error::NON_HEX;
  if (version!=0x25) return Error::VERSION;
  if (address!=expectedAddress) return Error::ADDRESS;
  if (chem!=0x46) return Error::CHEMISTRY;
  frame.address=address;
  frame.returnCode=ret;
  // low 12 bits are number of ASCII hex characters in DATA
  const size_t asciiLength=lengthField&0x0FFF;
  if (asciiLength!=(size-18) || (asciiLength&1)) return Error::LENGTH_FIELD;
  const uint8_t sumNibbles = uint8_t(((asciiLength>>8)&15)+((asciiLength>>4)&15)+(asciiLength&15));
  const uint8_t lengthCheck=uint8_t((0-sumNibbles)&15);
  if ((lengthField>>12)!=lengthCheck) return Error::LENGTH_FIELD;
  if (asciiChecksum(text+1,size-6)!=reportedChecksum) return Error::CHECKSUM;
  if (ret!=0) return Error::RETURN_CODE;
  frame.payloadLength=asciiLength/2;
  if (frame.payloadLength>MAX_PAYLOAD) return Error::LENGTH;
  for (size_t j=0;j<frame.payloadLength;j++) {
    if (!hexByte(text+13+j*2,frame.payload[j])) return Error::NON_HEX;
  }
  return Error::OK;
}

inline bool take8(const Frame& f, size_t& i, uint8_t& v) {
  if (i+1>f.payloadLength) return false;
  v=f.payload[i++]; return true;
}
inline bool take16(const Frame& f, size_t& i, uint16_t& v) {
  if (i+2>f.payloadLength) return false;
  v=(uint16_t(f.payload[i])<<8)|f.payload[i+1]; i+=2; return true;
}
inline Error decodeAnalog(const Frame& f, Analog& out) {
  out=Analog{};
  size_t i=0;
  uint8_t infoFlag,packId,cellCount,tempCount,definedCount;
  if (!take8(f,i,infoFlag) || !take8(f,i,packId) || !take8(f,i,cellCount)) return Error::PAYLOAD;
  if (cellCount==0 || cellCount>MAX_CELLS) return Error::COUNT;
  out.cellCount=cellCount;
  out.minCellMv=65535;
  for (uint8_t j=0;j<cellCount;j++) {
    if (!take16(f,i,out.cellMillivolts[j])) return Error::PAYLOAD;
    if (out.cellMillivolts[j]<out.minCellMv) out.minCellMv=out.cellMillivolts[j];
    if (out.cellMillivolts[j]>out.maxCellMv) out.maxCellMv=out.cellMillivolts[j];
  }
  if (!take8(f,i,tempCount)) return Error::PAYLOAD;
  if (tempCount>MAX_TEMPS) return Error::COUNT;
  out.temperatureCount=tempCount;
  for (uint8_t j=0;j<tempCount;j++) {
    uint16_t dK;
    if (!take16(f,i,dK)) return Error::PAYLOAD;
    out.temperatureC[j]=(float(dK)-2731.0f)/10.0f;
  }
  uint16_t rawCurrent;
  if (!take16(f,i,rawCurrent) || !take16(f,i,out.packMillivolts) ||
      !take16(f,i,out.remainingCentiAh) || !take8(f,i,definedCount) ||
      !take16(f,i,out.fullCentiAh) || !take16(f,i,out.cycles) ||
      !take16(f,i,out.designCentiAh)) return Error::PAYLOAD;
  out.currentCentiamps=int16_t(rawCurrent);
  if (i+1==f.payloadLength) {
    out.hasTrailingByte=take8(f,i,out.trailingByte);
  }
  if (i!=f.payloadLength) return Error::PAYLOAD;
  if (infoFlag != 0 || packId != f.address || (definedCount!=3 && definedCount!=4)) return Error::PAYLOAD;
  out.address=f.address;
  out.valid=true;
  return Error::OK;
}
} // namespace ep48100
