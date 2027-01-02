#pragma once
/* ExpertPower EP48100 read-only, nonblocking ESP32 RS485 monitor.
   PACE v25: analog CID2=0x42; status CID2=0x44.
   Single-thread owner only; call update() frequently. Read-only addresses 1..15; 0 excluded. */
#include <Arduino.h>
#include "EP48100Pace.h"
namespace ep48100 {
enum class OperatingMode : uint8_t { Unknown, Charging, Discharging, Idle, Transition };
enum class LinkState : uint8_t { Offline, Degraded, Online };
inline const char* modeText(OperatingMode m) {
  switch(m) {
    case OperatingMode::Charging: return "CHG";
    case OperatingMode::Discharging: return "DSG (current inferred)";
    case OperatingMode::Idle: return "IDLE (current inferred)";
    case OperatingMode::Transition: return "TRANSITION (awaiting synchronized status)";
    default: return "UNKNOWN";
  }
}
inline const char* linkText(LinkState s) {
  switch(s) { case LinkState::Online: return "ONLINE";
              case LinkState::Degraded: return "DEGRADED";
              default: return "OFFLINE"; }
}
struct Telemetry {
  Analog analog;
  Status status;
  uint32_t analogAtMs=0, statusAtMs=0;
  bool everAnalog=false, everStatus=false;
  uint32_t okAnalog=0, okStatus=0, errors=0;
  uint32_t consecutiveErrors=0, lastSuccessfulReadMs=0;
  Error lastError=Error::OK;
  bool lastTimedOut=false;
  bool analogFresh(uint32_t now, uint32_t maxAgeMs=15000) const {
    return everAnalog && (uint32_t)(now-analogAtMs)<=maxAgeMs;
  }
  bool statusFresh(uint32_t now, uint32_t maxAgeMs=45000) const {
    return everStatus && (uint32_t)(now-statusAtMs)<=maxAgeMs;
  }
  LinkState linkState(uint32_t now) const {
    bool a=analogFresh(now), s=statusFresh(now);
    if (!a && !s) return LinkState::Offline;
    if (!a || !s || consecutiveErrors) return LinkState::Degraded;
    return LinkState::Online;
  }
  OperatingMode mode(uint32_t now) const {
    if (!analogFresh(now) || !statusFresh(now)) return OperatingMode::Unknown;
    const float current=analog.currentA();
    if (status.chargingActivity) {
      if (current < -0.05f) return OperatingMode::Transition;
      return current > 0.05f ? OperatingMode::Charging : OperatingMode::Unknown;
    }
    if (current > 0.05f) return OperatingMode::Transition;
    return current < -0.05f ? OperatingMode::Discharging : OperatingMode::Idle;
  }
};
class Monitor {
 public:
  explicit Monitor(HardwareSerial& port, uint8_t address=1, bool single=false):port_(port),primary_(address),single_(single){}
  void begin(uint32_t baud=9600,int rx=16,int tx=17) {
    port_.begin(baud,SERIAL_8N1,rx,tx);
    const uint32_t now=millis();
    for (uint8_t a=1;a<=15;++a) { schedule_[a].nextAnalog=now; schedule_[a].nextStatus=now+1000; }
    started_=true;
    requestScan();
  }
  void update() {
    if (!started_) return;
    const uint32_t now=millis();
    if (busy_) {
      Telemetry& data_=dataByAddress_[address_];
      // Limit per-call processing to avoid starvation from a noisy UART.
      size_t budget=MAX_ASCII_FRAME;
      while (budget-- && port_.available()) {
        const char c=(char)port_.read();
        if (!inFrame_) {
          if (c!='~') continue;
          inFrame_=true; n_=0;
        }
        if (n_>=MAX_ASCII_FRAME) { fail(Error::LENGTH,false);return; }
        rx_[n_++]=c;
        if (c=='\r') {
          Frame f;
          Error e=parseFrame(rx_,n_,address_,f);
          if (e!=Error::OK) {fail(e,false);return;}
          if (currentCid2_==0x42) {
            Analog a;
            e=decodeAnalog(f,a);
            if(e!=Error::OK) {fail(e,false);return;}
            const bool oldCharging=data_.everAnalog && data_.analog.currentA()>0.05f;
            const bool oldDischarging=data_.everAnalog && data_.analog.currentA() < -0.05f;
            const bool newCharging=a.currentA()>0.05f;
            const bool newDischarging=a.currentA() < -0.05f;
            data_.analog=a; data_.analogAtMs=millis(); data_.everAnalog=true;
            ++data_.okAnalog; newAnalog_=true;
            // Trigger a status refresh on a real sign transition. Do not
            // trigger repeatedly on tiny near-zero current fluctuations.
            if ((oldCharging && newDischarging)||(oldDischarging && newCharging)) {
              requestStatusSoon(millis());
            }
          } else if (currentCid2_==0x44) {
            Status s;
            e=decodeStatus(f,s);
            if(e!=Error::OK) {fail(e,false);return;}
            data_.status=s; data_.statusAtMs=millis(); data_.everStatus=true;
            ++data_.okStatus; newStatus_=true;
          } else {fail(Error::PAYLOAD,false);return;}
          data_.consecutiveErrors=0;
          data_.lastSuccessfulReadMs=millis();
          data_.lastError=Error::OK;data_.lastTimedOut=false;
          finishScan(true);
          busy_=false;inFrame_=false;n_=0;
          return;
        }
      }
      if ((uint32_t)(millis()-transactionMs_)>=timeoutMs_) fail(Error::LENGTH,true);
      return;
    }
    // Dedicated point-to-point channel: finish discovery even when the selected address is offline.
    if(single_ && scanActive_) { address_=scanNext_; scanTransaction_=true; send(0x42); return; }
    // One UART, one outstanding transaction. Alternate regular peers fairly;
    // address discovery uses idle slots, so it cannot block the primary poll.
    for (uint8_t i=0;i<(single_?1:2);++i) {
      const uint8_t a=single_?primary_:((roundRobin_+i)&1)?peer_:primary_;
      auto& p=schedule_[a];
      uint8_t cid=0;
      if (p.urgent && (int32_t)(now-p.urgentDue)>=0) {
        p.urgent=false; p.nextStatus=now+statusPeriodMs_; cid=0x44;
      } else if ((int32_t)(now-p.nextAnalog)>=0) {
        p.nextAnalog=now+analogPeriodMs_; cid=0x42;
      } else if ((int32_t)(now-p.nextStatus)>=0) {
        p.nextStatus=now+statusPeriodMs_; cid=0x44;
      }
      if(cid) { roundRobin_=((roundRobin_+i+1)&1); address_=a; send(cid); return; }
    }
    if(scanActive_) { address_=scanNext_; scanTransaction_=true; send(0x42); }
  }
  const Telemetry& telemetry() const {return dataByAddress_[primary_];}
  const Telemetry& telemetry(uint8_t a) const {return dataByAddress_[a<=15?a:primary_];}
  uint8_t peer() const {return peer_;}
  uint8_t selectedAddress() const {return primary_;}
  bool selectAddress(uint8_t a) {
    if(!single_||a<1||a>15||busy_||scanActive_)return false;
    if(a!=primary_){primary_=a;dataByAddress_[a]=Telemetry{};schedule_[a]=Schedule{};schedule_[a].nextAnalog=millis();schedule_[a].nextStatus=millis()+1000;}
    return true;
  }
  bool setPeer(uint8_t a) {
    if(a<1 || a>15 || a==primary_)return false;
    if(a!=peer_) {
      peer_=a; dataByAddress_[a]=Telemetry{};
      schedule_[a]=Schedule{}; schedule_[a].nextAnalog=millis();
      schedule_[a].nextStatus=millis()+1000;
    }
    return true;
  }
  bool requestScan() {
    if(scanActive_)return false;
    scanActive_=true; scanNext_=1; scanFound_=0; scanChecked_=0;
    return true;
  }
  bool scanning() const {return scanActive_;}
  uint16_t scanFound() const {return scanFound_;}
  uint16_t scanChecked() const {return scanChecked_;}
  bool takeNewAnalog(){bool v=newAnalog_;newAnalog_=false;return v;}
  bool takeNewStatus(){bool v=newStatus_;newStatus_=false;return v;}
  void setPeriods(uint32_t analogMs,uint32_t statusMs) {
    if(analogMs>=1000) analogPeriodMs_=analogMs;
    if(statusMs>=1000) statusPeriodMs_=statusMs;
  }
  void setTimeout(uint32_t ms){if(ms>=100)timeoutMs_=ms;}
 private:
  struct Schedule {
    uint32_t nextAnalog=0,nextStatus=0,urgentDue=0,lastUrgent=0;
    bool urgent=false,everUrgent=false;
  };
  void requestStatusSoon(uint32_t now) {
    auto& p=schedule_[address_];
    if(p.everUrgent && (uint32_t)(now-p.lastUrgent)<2000)return;
    p.lastUrgent=now;p.everUrgent=true;p.urgent=true;p.urgentDue=now;
  }
  void finishScan(bool valid) {
    if(!scanTransaction_)return;
    const uint16_t bit=uint16_t(1u<<address_);
    scanChecked_|=bit;
    if(valid)scanFound_|=bit;
    scanTransaction_=false;
    if(++scanNext_>15)scanActive_=false;
  }
  void send(uint8_t cid2) {
    char cmd[21];
    if(makeRequest(cmd,address_,cid2)!=20){fail(Error::PAYLOAD,false);return;}
    while(port_.available())port_.read();
    port_.write((const uint8_t*)cmd,20);
    currentCid2_=cid2;transactionMs_=millis();
    inFrame_=false;n_=0;busy_=true;
  }
  void fail(Error e,bool timeout) {
    Telemetry& data_=dataByAddress_[address_];
    ++data_.errors;++data_.consecutiveErrors;
    data_.lastError=e;data_.lastTimedOut=timeout;
    finishScan(false);
    busy_=false;inFrame_=false;n_=0;
  }
  HardwareSerial& port_;
  uint8_t primary_=1,peer_=2,address_=1,roundRobin_=0;
  bool single_=false;
  Telemetry dataByAddress_[16];
  Schedule schedule_[16];
  uint8_t scanNext_=1;
  uint16_t scanFound_=0,scanChecked_=0;
  bool scanActive_=false,scanTransaction_=false;
  uint32_t transactionMs_=0,timeoutMs_=1750;
  uint32_t analogPeriodMs_=5000,statusPeriodMs_=15000;
  char rx_[MAX_ASCII_FRAME]={};
  size_t n_=0;
  uint8_t currentCid2_=0;
  bool started_=false,busy_=false,inFrame_=false;
  bool newAnalog_=false,newStatus_=false;
};
} // namespace ep48100
