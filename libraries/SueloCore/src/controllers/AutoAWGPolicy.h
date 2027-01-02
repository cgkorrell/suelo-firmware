#pragma once
#include <stdint.h>
#include <math.h>
namespace suelo {
// Bench commissioning defaults, not manufacturer-rated limits.
struct AutoAWGConfig {
  float legacyStartRH=50, legacyStopRH=45, frostC=0, thawC=5, hotC=75;
  uint32_t frostMs=120000, thawMs=60000, maxDefrostMs=1800000, minOffMs=200000;
  uint8_t legacyExternalDuty[3]={40,70,100};
  // Keep the legacy NVS structure layout. Preserve the previous -20 C lower bound.
  static constexpr float minFrostC=-20, maxFrostC=5, minThawC=0, maxThawC=20, minGapC=0.5f;
  const char* error()const{
    if(!isfinite(frostC)||frostC<minFrostC||frostC>maxFrostC)return "frost_c: -20..5 C";
    if(!isfinite(thawC)||thawC<minThawC||thawC>maxThawC)return "thaw_c: 0..20 C";
    if(thawC-frostC<minGapC)return "thaw_c must exceed frost_c by at least 0.5 C";
    if(!isfinite(hotC)||hotC<40||hotC>85)return "hot_c: 40..85 C";
    if(frostMs<10000||frostMs>600000)return "frost_s: 10..600 s";
    if(thawMs<10000||thawMs>600000)return "thaw_s: 10..600 s";
    if(minOffMs<190000||minOffMs>900000)return "min_off_s: 190..900 s";
    if(maxDefrostMs>7200000||maxDefrostMs<=minOffMs||maxDefrostMs<=thawMs)return "max_defrost_s: > min_off_s and thaw_s, <=7200 s";
    return nullptr;
  }
  bool valid()const{return error()==nullptr;}
};
// Normal shutdown airflow, used only after confirmed native inhibition.
// Timer starts with acknowledged LOW; loss of LOW invalidates the interval.
// A failed fan goal must not keep the equipment running indefinitely.
struct StopPostRun {
  enum Action : uint8_t { WAIT, SET_LOW_FAN, STANDBY, SKIPPED };
  uint32_t durationMs=60000, at=0;
  bool requested=false, confirmed=false;
  void reset(){requested=confirmed=false;at=0;}
  uint32_t elapsed(uint32_t now)const{return confirmed?now-at:0;}
  Action tick(uint32_t now,bool safe,bool busy,int fan,bool allowFan){
    if(!safe){confirmed=false;return WAIT;}
    if(busy){confirmed=false;return WAIT;}
    if(fan!=0){if(confirmed||requested||!allowFan){confirmed=false;return SKIPPED;}requested=true;return SET_LOW_FAN;}
    if(!confirmed){confirmed=true;at=now;}
    return now-at>=durationMs?STANDBY:WAIT;
  }
};
// Both elapsed time and distinct observed decoded frames are required.
// Repeated reads of a cached snapshot (or skipped sequence numbers) never add
// votes. A normal status or a different discrepancy resets qualification.
// Immediate protection actions do not use this gate.
struct NativeVerify {
  static constexpr uint32_t verifyMs=3000;
  static constexpr uint8_t minFrames=5;
  uint8_t kind=0,frames=0;
  uint32_t firstAt=0,lastFrame=0;
  bool confirmed=false;
  void reset(){kind=frames=0;confirmed=false;}
  bool waiting(uint32_t now,uint8_t issue,uint32_t frame){
    if(!issue){reset();return false;}
    if(kind!=issue){kind=issue;frames=1;firstAt=now;lastFrame=frame;confirmed=false;return true;}
    if(frame!=lastFrame){
      lastFrame=frame;
      if(frames<minFrames)++frames;
      if(frames>=minFrames&&now-firstAt>=verifyMs)confirmed=true;
    }
    return !confirmed;
  }
};
class AutoAWGPolicy {
public:
  enum State : uint8_t { MANUAL=0, WAIT=4, STARTING=5, RUN=6, DEFROST=7, FAULT=8, STOPPING=9, RECOVER=10 };
  enum Fault : uint8_t { NONE, SENSOR, HOT, LINK, COMMAND, POWER, DEFROST_TIMEOUT, START_TIMEOUT, INHIBIT_TIMEOUT, FAN, MODE };
  enum Action : uint8_t { NOTHING, INHIBIT, RELEASE, CONTINUOUS, SET_FAN, MUTE, REARM_NATIVE, POWER_ON };
  struct Input {bool rxFresh=false;uint32_t frameSeq=0;bool valid=false,power=false,relay=false,inhibited=false,permission=false,lockout=false,armed=false,busy=false,sensors=false,hotValid=false; int fan=-1;uint8_t mode=0,sensorBadMask=0;float evap=0,hot=0;};
  struct Output {Action action=NOTHING;int fan=2;};
  AutoAWGConfig cfg{};
  State state=MANUAL; Fault fault=NONE;
  uint32_t entered=0,offSince=0;
  int desiredFan=2; bool muted=false;
  NativeVerify nativeVerify;
  uint8_t recoveryAttempts=0;
  Fault recoveryReason=NONE;
  bool recoverDefrost=false,acceptRunning=false;
  bool restartPrecaution=false; // local off-time fallback after uncertain interruption
  static constexpr uint8_t maxRecoveryAttempts=3;
  static constexpr uint32_t stableRunMs=900000;
  // Commissioning controls are deliberately volatile; existing NVS layout unchanged.
  bool periodicDrain=false;
  uint32_t drainIntervalMs=600000,runDrainMs=10000,thawDrainMs=60000;
  int fanOverride=-1;
  // Volatile, opt-in; NaN disables only the periodic-drain temperature gate.
  float periodicDrainMinC=NAN;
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
  bool productionRequested()const{return owned()&&state!=FAULT&&state!=STOPPING;}
  uint32_t conditionMs(uint32_t now)const{return conditionActive?now-conditionAt:0;}
  bool offVerified()const{return offConfirmed;}
  uint32_t offMs(uint32_t now)const{return offConfirmed?now-offSince:0;}
  static const char* name(State s){switch(s){case WAIT:return "AUTO_WAIT";case STARTING:return "AUTO_STARTING";case RUN:return "AUTO_RUN";case DEFROST:return "AUTO_DEFROST";case FAULT:return "AUTO_FAULT";case STOPPING:return "AUTO_STOPPING";case RECOVER:return "AUTO_RECOVER";default:return "MANUAL";}}
  static const char* reason(Fault f){switch(f){case SENSOR:return "SENSOR";case HOT:return "HOT";case LINK:return "LINK";case COMMAND:return "COMMAND";case POWER:return "POWER";case DEFROST_TIMEOUT:return "DEFROST_TIMEOUT";case START_TIMEOUT:return "START_TIMEOUT";case INHIBIT_TIMEOUT:return "INHIBIT_TIMEOUT";case FAN:return "FAN";case MODE:return "MODE";default:return "NONE";}}
  bool begin(uint32_t now,const Input& i){if(!cfg.valid()||owned()||!i.valid||!i.power||i.relay||!i.inhibited||!i.armed||i.busy||!i.sensors||i.hot>=cfg.hotC||i.fan<0)return false;fault=NONE;muted=false;sensorMissing=false;fanOverride=-1;recoveryAttempts=0;recoveryReason=NONE;recoverDefrost=false;acceptRunning=false;restartPrecaution=false;offSince=now;desiredFan=0;transition(WAIT,now);return true;}
  // Ordinary START trusts known native restart protection.
  void deferStart(uint32_t now,bool alreadyRunning=false){fault=NONE;muted=false;sensorMissing=false;fanOverride=-1;recoveryAttempts=0;recoveryReason=NONE;recoverDefrost=false;restartPrecaution=false;acceptRunning=alreadyRunning;desiredFan=alreadyRunning?2:0;transition(RECOVER,now);}
  // Accept a healthy native compressor already running on an explicit START,
  // or following our own qualified power-on. Never issue RELEASE to adopt it.
  bool healthyRunning(const Input& i)const{
    return i.valid&&i.power&&i.relay&&!i.inhibited&&i.permission&&!i.lockout&&i.armed&&i.sensors&&i.hot<cfg.hotC&&cfg.valid()&&i.fan>=0&&
      (i.mode==1||i.mode==2||i.mode==4||i.mode==8||i.mode==16);
  }
  bool keepingNativeRun(const Input& i)const{return state==RECOVER&&acceptRunning&&!recoverDefrost&&healthyRunning(i);}
  bool nativeRestartReady(uint32_t now,const Input& i){
    if(!i.valid||i.relay||!i.permission||i.lockout)return false;
    if(restartPrecaution){
      if(!offConfirmed||now-offSince<cfg.minOffMs)return false;
      restartPrecaution=false; // qualified once, not a second timer after power ON
    }
    return true;
  }
  bool hotAlarm(const Input& i)const{return (i.sensors||i.hotValid)&&i.hot>=cfg.hotC;}
  bool verifyNative(uint32_t now,const Input& i){
    uint8_t issue=0;
    if(productionRequested()&&state!=RECOVER&&!hotAlarm(i)){
      if(!i.valid&&i.rxFresh)issue=1; // decoded but unknown native power
      else if(i.valid&&!i.power)issue=2;
      else if(i.valid&&i.power&&i.armed&&i.sensors){
        // Do not defer a needed compressor inhibit (including defrost/WAIT).
        bool mustInhibit=(i.relay&&i.inhibited)||((state==WAIT||state==DEFROST)&&(i.relay||!i.inhibited));
        if(!mustInhibit){
          if((state==RUN||state==STARTING)&&i.mode!=16)issue=3;
          else if(i.fan<0)issue=4;
        }
      }
    }
    return nativeVerify.waiting(now,issue,i.frameSeq);
  }
  bool verifyingNative()const{return nativeVerify.kind&&!nativeVerify.confirmed;}
  void stop(uint32_t now){if(owned()&&state!=FAULT&&state!=STOPPING)transition(STOPPING,now);}
  // Explicit operator reboot may recover a fault without sending native commands.
  bool faultRebootSafe(const Input& i)const{return state==FAULT&&i.valid&&!i.busy&&!i.relay&&(!i.power||i.inhibited);}
  bool leaveFault(const Input& i,uint32_t now=0){if(state!=FAULT||muted||!i.valid||i.busy||i.relay||(i.power&&!i.inhibited))return false;transition(MANUAL,now);fault=NONE;return true;}
  bool mayRearmFaultFan(uint32_t now,const Input& i,uint32_t statusAgeMs)const{
    return state==FAULT&&!muted&&i.valid&&i.power&&i.inhibited&&!i.relay&&!i.armed&&!i.busy&&!i.lockout&&i.fan>=0&&i.fan<2&&now-entered>=4000&&statusAgeMs<1000;
  }
  void trip(Fault f,uint32_t now){if(state!=FAULT){fault=f;desiredFan=2;transition(FAULT,now);}}
  Output tick(uint32_t now,const Input& i){
    if(!owned())return {};
    // A confirmed temperature limit always takes precedence over communication grace.
    if(hotAlarm(i))trip(HOT,now);
    if(productionRequested()&&state!=RECOVER){
      if(state==RUN&&now-entered>=stableRunMs){recoveryAttempts=0;recoveryReason=NONE;}
      if(verifyNative(now,i))return {};
      if(!i.valid||!i.power){
        Fault why=i.valid?POWER:LINK;
        if(recoveryAttempts>=maxRecoveryAttempts)trip(why,now);
        else{++recoveryAttempts;recoveryReason=why;recoverDefrost=state==DEFROST;acceptRunning=false;restartPrecaution=true;desiredFan=0;transition(RECOVER,now);}
      }
    }
    // Actual native OFF/lockout/permission-withheld proves the native timer
    // is active. Do not duplicate its delay; otherwise retain fallback.
    if(i.valid&&!i.relay&&i.lockout&&!i.permission)restartPrecaution=false;
    if(state==RECOVER){
      // Existing link-loss fallback remains active until valid native status returns.
      // A long failure is still a real fault; never blindly retry a power toggle.
      if(now-entered>=cfg.minOffMs+300000){trip(!i.valid?LINK:POWER,now);}
      else if(!i.valid){offConfirmed=false;acceptRunning=false;restartPrecaution=true;if(!muted){muted=true;return {MUTE,2};}return {};}
      else if(muted||!i.armed){return i.busy?Output{}:Output{REARM_NATIVE,0};}
      else if(i.power){
        if(keepingNativeRun(i)){
          desiredFan=2;
          if(i.busy)return {};
          if(i.mode!=16)return {CONTINUOUS,2};
          acceptRunning=false;transition(RUN,now);
          return i.fan==2?Output{}:Output{SET_FAN,2};
        }
        // Native stopped, unsafe, or not an authorized qualified start.
        // Reuse normal inhibition, WAIT or interrupted DEFROST.
        acceptRunning=false;
        if(i.relay||!i.inhibited){offConfirmed=false;return i.busy?Output{}:Output{INHIBIT,2};}
        if(!i.busy&&i.sensors&&cfg.valid()&&i.fan>=0){
          // Restart an interrupted defrost's qualification rather than bypass
          // thaw/drain. Otherwise use the normal fresh inhibited WAIT.
          desiredFan=recoverDefrost?2:0;
          transition(recoverDefrost?DEFROST:WAIT,now);recoverDefrost=false;
        }
        return {};
      }else{
        if(i.relay){offConfirmed=false;return {};}
        if(!offConfirmed){offConfirmed=true;offSince=now;}
        if(!i.busy&&i.sensors&&cfg.valid()&&nativeRestartReady(now,i)){acceptRunning=!recoverDefrost;return {POWER_ON,0};}
        return {};
      }
    }
    if(!i.valid){trip(LINK,now);muted=true;return {MUTE,2};}
    if(state==STOPPING&&!i.power&&!i.relay){if(!i.busy)transition(MANUAL,now);return {};}
    if(!i.armed&&state!=FAULT)trip(COMMAND,now);
    if(!i.power&&state!=FAULT)trip(POWER,now);
    // A single failed sensor conversion can coincide with relay switching.
    // Grace is bounded, clears all qualification timers, and never authorizes RELEASE.
    if(i.sensors)sensorMissing=false;
    else if(state!=FAULT&&state!=STOPPING){
      if(!sensorMissing){sensorMissing=true;sensorMissingAt=now;}
      if(now-sensorMissingAt>=3000)trip(SENSOR,now);
      else {
        resetCondition();highTracking=false;
        drainage=NO_DRAIN;drainConfirmed=false;desiredFan=state==WAIT?0:2;
        if((state==WAIT||state==DEFROST)&&(i.relay||!i.inhibited)){
          offConfirmed=false;offSince=now;
          return i.busy?Output{}:Output{INHIBIT,2};
        }
        if(state==RUN&&(!i.relay||i.inhibited)){
          transition(WAIT,now);return i.busy?Output{}:Output{INHIBIT,2};
        }
        return i.busy||(i.lockout&&state!=WAIT)||i.fan<0||i.fan==desiredFan?Output{}:Output{SET_FAN,desiredFan};
      }
    }
    if(state==FAULT){desiredFan=2;if(muted)return {MUTE,2};if(i.busy)return {};if(!i.power)return {};if(!i.armed){if(i.inhibited&&!i.relay)return {};muted=true;return {MUTE,2};}if(!i.inhibited||i.relay){if(now-entered>=15000){muted=true;return {MUTE,2};}return {INHIBIT,2};}return i.lockout||i.fan<0||i.fan==2?Output{}:Output{SET_FAN,2};}
    if(state==STOPPING){
      desiredFan=0;
      if(!i.relay&&i.inhibited&&!i.busy){
        if(i.fan==0){transition(MANUAL,now);return {};}
        if(i.fan<0||now-entered>=45000){trip(FAN,now);return {};}
        return {SET_FAN,0};
      }
      if((i.relay||!i.inhibited)&&now-entered>=15000){trip(INHIBIT_TIMEOUT,now);return {NOTHING,2};}
      return i.busy?Output{}:Output{INHIBIT,0};
    }
    if(state==DEFROST){
      // Preserve inhibition throughout thaw and drain. No release in this state.
      // A long passive thaw is environmental, not a latched equipment fault.
      // maxDefrostMs is retained as an advisory diagnostic threshold.
      if(drainage==THAW_DRAIN){
        if(i.relay||!i.inhibited){trip(INHIBIT_TIMEOUT,now);return {};}
        desiredFan=0;
        if(drainDone(now,i,thawDrainMs)){transition(WAIT,now);offConfirmed=true;desiredFan=2;return {};}
        return drainAction(i);
      }
      desiredFan=2;
      if(i.relay||!i.inhibited){resetCondition();if(now-entered>=15000){trip(INHIBIT_TIMEOUT,now);return {};}return i.busy?Output{}:Output{INHIBIT,2};}
      if(!offConfirmed){offConfirmed=true;offSince=now;}
      if(condition(now,i.evap>cfg.thawC&&i.fan==2&&!i.busy,cfg.thawMs)&&nativeRestartReady(now,i)){startDrain(THAW_DRAIN,now);desiredFan=0;return drainAction(i);}
      return i.busy||i.lockout||i.fan==2?Output{}:Output{SET_FAN,2};
    }
    desiredFan=fanOverride>=0?fanOverride:2;
    if(state==RUN||state==STARTING){
      if(i.mode!=16){trip(MODE,now);return {};}
      if(i.relay){if(i.inhibited){trip(COMMAND,now);return {};}if(state==STARTING)transition(RUN,now);if(condition(now,i.evap<cfg.frostC,cfg.frostMs)){transition(DEFROST,now);desiredFan=2;return i.busy?Output{}:Output{INHIBIT,2};}}
      else {resetCondition();if(state==RUN){transition(WAIT,now);offConfirmed=false;desiredFan=0;return i.busy?Output{}:Output{INHIBIT,0};}if(now-entered>=60000){trip(START_TIMEOUT,now);return {};}}
    }
    if(state==WAIT){
      if(i.relay||!i.inhibited){desiredFan=0;offConfirmed=false;if(now-entered>=15000){trip(INHIBIT_TIMEOUT,now);return {};}return i.busy?Output{}:Output{INHIBIT,0};}
      if(!offConfirmed){offConfirmed=true;offSince=now;}
      bool ready=nativeRestartReady(now,i);
      if(!ready)desiredFan=0;
      if(i.busy)return {};
      if(i.fan<0){trip(FAN,now);return {};}
      // LOW is a fan-only goal while inhibited, including factory lockout.
      // Mode changes and compressor release still wait for native permission.
      if(!ready)return i.fan==0?Output{}:Output{SET_FAN,0};
      if(i.mode!=16)return {CONTINUOUS,desiredFan};
      if(i.fan!=desiredFan)return {SET_FAN,desiredFan};
      transition(STARTING,now);return {RELEASE,desiredFan};
    }
    if(state==RUN){
      if(drainage==RUN_DRAIN){
        desiredFan=0;
        if(drainDone(now,i,runDrainMs)){drainage=NO_DRAIN;drainConfirmed=false;highTracking=false;desiredFan=fanOverride>=0?fanOverride:2;}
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
  bool offConfirmed=false,conditionActive=false;
  uint32_t conditionAt=0,conditionSample=0;
  void resetCondition(){conditionActive=false;}
  void transition(State s,uint32_t now){nativeVerify.reset();state=s;entered=now;drainage=NO_DRAIN;drainConfirmed=false;highTracking=false;if(s==MANUAL||s==FAULT){fanOverride=-1;}resetCondition();offConfirmed=false;conditionSample=now-10000;}
  // Qualifying samples every 10 s; reset immediately on a contrary reading or gap.
  bool condition(uint32_t now,bool qualifies,uint32_t duration){if(!qualifies){resetCondition();return false;}if(now-conditionSample<10000)return false;if(now-conditionSample>15000)resetCondition();conditionSample=now;if(!conditionActive){conditionActive=true;conditionAt=now;}return now-conditionAt>=duration;}
};
}
