#pragma once
#include <stdint.h>
#include <math.h>
namespace suelo {
// Bench commissioning defaults, not manufacturer-rated limits.
struct AutoAWGConfig {
  float startRH=50, stopRH=45, frostC=0, thawC=5, hotC=75;
  uint32_t frostMs=120000, thawMs=60000, maxDefrostMs=1800000, minOffMs=200000;
  uint8_t externalDuty[3]={40,70,100};
  // Keep the legacy NVS structure layout. Preserve the previous -20 C lower bound.
  static constexpr float minFrostC=-20, maxFrostC=5, minThawC=0, maxThawC=20, minGapC=0.5f;
  const char* error()const{
    if(!isfinite(startRH)||startRH>95||startRH<10)return "rh_start: 10..95 percent";
    if(!isfinite(stopRH)||stopRH<10||stopRH>95)return "rh_stop: 10..95 percent";
    if(startRH<=stopRH)return "rh_start must exceed rh_stop";
    if(!isfinite(frostC)||frostC<minFrostC||frostC>maxFrostC)return "frost_c: -20..5 C";
    if(!isfinite(thawC)||thawC<minThawC||thawC>maxThawC)return "thaw_c: 0..20 C";
    if(thawC-frostC<minGapC)return "thaw_c must exceed frost_c by at least 0.5 C";
    if(!isfinite(hotC)||hotC<40||hotC>85)return "hot_c: 40..85 C";
    if(frostMs<10000||frostMs>600000)return "frost_s: 10..600 s";
    if(thawMs<10000||thawMs>600000)return "thaw_s: 10..600 s";
    if(minOffMs<190000||minOffMs>900000)return "min_off_s: 190..900 s";
    if(maxDefrostMs>7200000||maxDefrostMs<=minOffMs||maxDefrostMs<=thawMs)return "max_defrost_s: > min_off_s and thaw_s, <=7200 s";
    if(externalDuty[0]>externalDuty[1]||externalDuty[1]>externalDuty[2]||externalDuty[2]>100)return "earth duty: 0..100, low <= med <= high";
    return nullptr;
  }
  bool valid()const{return error()==nullptr;}
};
class AutoAWGPolicy {
public:
  enum State : uint8_t { MANUAL=0, WAIT=4, STARTING=5, RUN=6, DEFROST=7, FAULT=8, STOPPING=9 };
  enum Fault : uint8_t { NONE, SENSOR, HOT, LINK, COMMAND, POWER, DEFROST_TIMEOUT, START_TIMEOUT, INHIBIT_TIMEOUT, FAN, MODE };
  enum Action : uint8_t { NOTHING, INHIBIT, RELEASE, CONTINUOUS, SET_FAN, MUTE };
  struct Input {bool valid=false,power=false,relay=false,inhibited=false,permission=false,lockout=false,armed=false,busy=false,sensors=false,hotValid=false; int fan=-1;uint8_t mode=0,sensorBadMask=0;float air=0,rh=0,evap=0,hot=0;};
  struct Output {Action action=NOTHING;int fan=2;};
  AutoAWGConfig cfg{};
  State state=MANUAL; Fault fault=NONE;
  uint32_t entered=0,offSince=0;
  int desiredFan=2; bool muted=false;
  // Commissioning controls are deliberately volatile; existing NVS layout unchanged.
  bool periodicDrain=false;
  uint32_t drainIntervalMs=600000,runDrainMs=10000,thawDrainMs=60000;
  int fanOverride=-1;
  // Volatile, opt-in; NaN disables only the periodic-drain temperature gate.
  float periodicDrainMinC=NAN;
  int earthOverride=-1;
  bool setEarthOverride(int duty){if((state!=WAIT&&state!=RUN&&state!=DEFROST)||duty< -1||duty>100)return false;earthOverride=duty;return true;}
  unsigned earthDuty()const{return state!=FAULT&&earthOverride>=0?unsigned(earthOverride):cfg.externalDuty[desiredFan];}
  bool periodicDrainEligible(float evap)const{return !isfinite(periodicDrainMinC)||evap>=periodicDrainMinC;}
  enum Drain : uint8_t { NO_DRAIN, RUN_DRAIN, THAW_DRAIN };
  Drain drainage=NO_DRAIN;
  bool drainConfirmed=false;
  uint32_t drainAt=0;
  uint32_t drainElapsed(uint32_t now)const{return drainConfirmed?now-drainAt:0;}
  bool setOverride(int f){if((state!=RUN&&state!=WAIT)||f< -1||f>2||drainage!=NO_DRAIN)return false;fanOverride=f;return true;}
  bool requestDrain(uint32_t now,const Input& i){if(state!=RUN||drainage!=NO_DRAIN||!i.valid||!i.armed||!i.power||!i.relay||i.inhibited||i.lockout||i.busy||!i.sensors||i.hot>=cfg.hotC||i.fan!=2)return false;startDrain(RUN_DRAIN,now);return true;}
  bool requestDefrost(uint32_t now,const Input& i){if(state!=RUN||!i.valid||!i.armed||!i.power||!i.relay||i.inhibited||i.busy||!i.sensors||i.hot>=cfg.hotC)return false;transition(DEFROST,now);desiredFan=2;return true;}
  bool owned()const{return state!=MANUAL;}
  bool humidityDemand()const{return demand;}
  uint32_t conditionMs(uint32_t now)const{return conditionActive?now-conditionAt:0;}
  bool offVerified()const{return offConfirmed;}
  uint32_t offMs(uint32_t now)const{return offConfirmed?now-offSince:0;}
  static const char* name(State s){switch(s){case WAIT:return "AUTO_WAIT";case STARTING:return "AUTO_STARTING";case RUN:return "AUTO_RUN";case DEFROST:return "AUTO_DEFROST";case FAULT:return "AUTO_FAULT";case STOPPING:return "AUTO_STOPPING";default:return "MANUAL";}}
  static const char* reason(Fault f){switch(f){case SENSOR:return "SENSOR";case HOT:return "HOT";case LINK:return "LINK";case COMMAND:return "COMMAND";case POWER:return "POWER";case DEFROST_TIMEOUT:return "DEFROST_TIMEOUT";case START_TIMEOUT:return "START_TIMEOUT";case INHIBIT_TIMEOUT:return "INHIBIT_TIMEOUT";case FAN:return "FAN";case MODE:return "MODE";default:return "NONE";}}
  bool begin(uint32_t now,const Input& i){if(!cfg.valid()||owned()||!i.valid||!i.power||i.relay||!i.inhibited||!i.armed||i.busy||!i.sensors||i.hot>=cfg.hotC||i.fan<0)return false;fault=NONE;muted=false;demand=false;sensorMissing=false;fanOverride=-1;earthOverride=-1;normalFan=i.fan;sampleIndex=0;offSince=now;desiredFan=i.fan;sampleCount=0;sampleAt=now-5000;decisionAt=now;fanAt=now;transition(WAIT,now);return true;}
  void stop(uint32_t now){if(owned()&&state!=FAULT&&state!=STOPPING)transition(STOPPING,now);}
  bool leaveFault(const Input& i,uint32_t now=0){if(state!=FAULT||muted||!i.valid||i.busy||i.relay||(i.power&&!i.inhibited))return false;transition(MANUAL,now);fault=NONE;demand=false;return true;}
  bool mayRearmFaultFan(uint32_t now,const Input& i,uint32_t statusAgeMs)const{
    return state==FAULT&&!muted&&i.valid&&i.power&&i.inhibited&&!i.relay&&!i.armed&&!i.busy&&!i.lockout&&i.fan>=0&&i.fan<2&&now-entered>=4000&&statusAgeMs<1000;
  }
  void trip(Fault f,uint32_t now){if(state!=FAULT){fault=f;desiredFan=2;transition(FAULT,now);}}
  Output tick(uint32_t now,const Input& i){
    if(!owned())return {};
    if(!i.valid){trip(LINK,now);muted=true;return {MUTE,2};}
    if(!i.armed&&state!=FAULT)trip(COMMAND,now);
    if(!i.power&&state!=FAULT)trip(POWER,now);
    if((i.sensors||i.hotValid)&&i.hot>=cfg.hotC)trip(HOT,now);
    // A single failed sensor conversion can coincide with relay switching.
    // Grace is bounded, clears all qualification timers, and never authorizes RELEASE.
    if(i.sensors)sensorMissing=false;
    else if(state!=FAULT&&state!=STOPPING){
      if(!sensorMissing){sensorMissing=true;sensorMissingAt=now;}
      if(now-sensorMissingAt>=3000)trip(SENSOR,now);
      else {
        resetCondition();sampleCount=0;highTracking=false;
        drainage=NO_DRAIN;drainConfirmed=false;desiredFan=2;
        if((state==WAIT||state==DEFROST)&&(i.relay||!i.inhibited)){
          offConfirmed=false;offSince=now;
          return i.busy?Output{}:Output{INHIBIT,2};
        }
        if(state==RUN&&(!i.relay||i.inhibited)){
          transition(WAIT,now);return i.busy?Output{}:Output{INHIBIT,2};
        }
        return i.busy||i.lockout||i.fan<0||i.fan==2?Output{}:Output{SET_FAN,2};
      }
    }
    if(state==FAULT){desiredFan=2;if(muted)return {MUTE,2};if(i.busy)return {};if(!i.power)return {};if(!i.armed){if(i.inhibited&&!i.relay)return {};muted=true;return {MUTE,2};}if(!i.inhibited||i.relay){if(now-entered>=15000){muted=true;return {MUTE,2};}return {INHIBIT,2};}return i.lockout||i.fan<0||i.fan==2?Output{}:Output{SET_FAN,2};}
    if(state==STOPPING){if(!i.relay&&i.inhibited&&!i.busy){transition(MANUAL,now);return {};}if(now-entered>=15000){trip(INHIBIT_TIMEOUT,now);return {NOTHING,2};}return i.busy?Output{}:Output{INHIBIT,2};}
    if(i.rh>=cfg.startRH)demand=true;else if(i.rh<=cfg.stopRH)demand=false;
    if(i.relay)offSince=now;
    // 3 fresh readings, 5 seconds apart; no stale samples retained after long gaps.
    if(now-sampleAt>=5000){if(now-sampleAt>10000)sampleCount=0;sampleAt=now;airSamples[sampleIndex]=i.air;sampleIndex=(sampleIndex+1)%3;if(sampleCount<3)++sampleCount;}
    if(state==DEFROST){
      // Preserve inhibition throughout thaw and drain. No release in this state.
      if(drainage==THAW_DRAIN){
        if(i.relay||!i.inhibited){trip(INHIBIT_TIMEOUT,now);return {};}
        if(now-entered>=cfg.maxDefrostMs){trip(DEFROST_TIMEOUT,now);return {};}
        desiredFan=0;
        if(drainDone(now,i,thawDrainMs)){transition(WAIT,now);offConfirmed=true;desiredFan=normalFan;return {};}
        return drainAction(i);
      }
      desiredFan=2;
      if(i.relay||!i.inhibited){resetCondition();if(now-entered>=15000){trip(INHIBIT_TIMEOUT,now);return {};}return i.busy?Output{}:Output{INHIBIT,2};}
      if(now-entered>=cfg.maxDefrostMs){trip(DEFROST_TIMEOUT,now);return {};}
      if(!offConfirmed){offConfirmed=true;offSince=now;}
      if(condition(now,i.evap>cfg.thawC&&i.fan==2&&!i.busy,cfg.thawMs)&&now-offSince>=cfg.minOffMs&&!i.lockout){startDrain(THAW_DRAIN,now);desiredFan=0;return drainAction(i);}
      return i.busy||i.lockout||i.fan==2?Output{}:Output{SET_FAN,2};
    }
    if(drainage!=RUN_DRAIN&&now-decisionAt>=15000&&sampleCount==3){decisionAt=now;float a=(airSamples[0]+airSamples[1]+airSamples[2])/3.f;int next=normalFan;if(next==0&&a<17.5f)next=1;else if(next==1&&a<16.5f)next=2;else if(next==1&&a>17.8f)next=0;else if(next==2&&a>16.8f)next=1;if(next!=normalFan&&now-fanAt>=15000){normalFan=next;fanAt=now;}}
    desiredFan=fanOverride>=0?fanOverride:normalFan;
    if(state==RUN||state==STARTING){
      if(!demand){transition(WAIT,now);offConfirmed=false;return i.busy?Output{}:Output{INHIBIT,desiredFan};}
      if(i.mode!=16){trip(MODE,now);return {};}
      if(i.relay){if(i.inhibited){trip(COMMAND,now);return {};}if(state==STARTING)transition(RUN,now);if(condition(now,i.evap<cfg.frostC,cfg.frostMs)){transition(DEFROST,now);desiredFan=2;return i.busy?Output{}:Output{INHIBIT,2};}}
      else {resetCondition();if(state==RUN){transition(WAIT,now);offConfirmed=false;return i.busy?Output{}:Output{INHIBIT,desiredFan};}if(now-entered>=60000){trip(START_TIMEOUT,now);return {};}}
    }
    if(state==WAIT){
      if(i.relay||!i.inhibited){offConfirmed=false;if(now-entered>=15000){trip(INHIBIT_TIMEOUT,now);return {};}return i.busy?Output{}:Output{INHIBIT,desiredFan};}
      if(!offConfirmed){offConfirmed=true;offSince=now;}
      if(i.busy||i.lockout)return {}; // Do not configure native UI during compressor lockout.
      if(i.mode!=16)return {CONTINUOUS,desiredFan};
      if(i.fan<0){trip(FAN,now);return {};}
      if(i.fan!=desiredFan)return {SET_FAN,desiredFan};
      // No release until off dwell and factory lockout clear.
      if(demand&&i.permission&&!i.lockout&&now-offSince>=cfg.minOffMs){transition(STARTING,now);return {RELEASE,desiredFan};}
      return {};
    }
    if(state==RUN){
      if(drainage==RUN_DRAIN){
        desiredFan=0;
        if(drainDone(now,i,runDrainMs)){drainage=NO_DRAIN;drainConfirmed=false;highTracking=false;desiredFan=fanOverride>=0?fanOverride:normalFan;}
        else return drainAction(i);
      }else if(periodicDrain&&periodicDrainEligible(i.evap)&&desiredFan==2&&i.fan==2&&!i.busy&&!i.lockout&&i.relay&&!i.inhibited){
        if(!highTracking){highTracking=true;highAt=now;}
        if(now-highAt>=drainIntervalMs&&requestDrain(now,i)){desiredFan=0;return drainAction(i);}
      }else highTracking=false;
    }
    if(i.fan<0){trip(FAN,now);return {};}
    if(!i.busy&&i.fan!=desiredFan)return {SET_FAN,desiredFan};
    return {};
  }
private:
  int normalFan=2;
  bool highTracking=false,sensorMissing=false;
  uint32_t sensorMissingAt=0;
  uint32_t highAt=0,drainRequestedAt=0;
  void startDrain(Drain d,uint32_t now){drainage=d;drainConfirmed=false;drainRequestedAt=now;highTracking=false;}
  bool drainDone(uint32_t now,const Input& i,uint32_t duration){
    if(i.fan!=0||i.busy){if(drainConfirmed||now-drainRequestedAt>=45000)trip(FAN,now);return false;}
    if(!drainConfirmed){drainConfirmed=true;drainAt=now;}
    return now-drainAt>=duration;
  }
  Output drainAction(const Input& i){return state==FAULT||i.busy||i.lockout||i.fan==0?Output{}:Output{SET_FAN,0};}
  bool demand=false,offConfirmed=false,conditionActive=false;
  uint32_t conditionAt=0,conditionSample=0,sampleAt=0,decisionAt=0,fanAt=0;
  unsigned sampleCount=0,sampleIndex=0;float airSamples[3]{};
  void resetCondition(){conditionActive=false;}
  void transition(State s,uint32_t now){state=s;entered=now;drainage=NO_DRAIN;drainConfirmed=false;highTracking=false;if(s==MANUAL||s==FAULT){fanOverride=-1;earthOverride=-1;}resetCondition();offConfirmed=false;conditionSample=now-10000;}
  // Qualifying samples every 10 s; reset immediately on a contrary reading or gap.
  bool condition(uint32_t now,bool qualifies,uint32_t duration){if(!qualifies){resetCondition();return false;}if(now-conditionSample<10000)return false;if(now-conditionSample>15000)resetCondition();conditionSample=now;if(!conditionActive){conditionActive=true;conditionAt=now;}return now-conditionAt>=duration;}
};
}
