#pragma once
#include <stdint.h>
namespace suelo {
struct PumpLimits {
  uint32_t startMl=20000,stopMl=5000,maxS=100;
  bool valid()const{return startMl<=25000&&stopMl>=1000&&stopMl<=24000&&startMl>=stopMl+1000&&maxS>=5&&maxS<=120;}
};
// Network operations are asynchronous; only this policy owns pump decisions.
struct PumpPolicy {
  enum State { CHECK_OFF, IDLE, STARTING, RUNNING, STOPPING, SETTLING, FAULT };
  enum Action { NONE, QUERY, ON, OFF };
  PumpLimits limits{};
  State state=CHECK_OFF;
  bool enabled=false,known=false,relay=false,pending=false,timerKnown=false;
  bool hold=false,testing=false,tested=false,fault=false;
  uint32_t started=0,last=0,settled=0;
  const char* reason="BOOT";
  static const char* name(State s){
    switch(s){case CHECK_OFF:return "CHECK_OFF";case IDLE:return "IDLE";case STARTING:return "STARTING";case RUNNING:return "RUNNING";case STOPPING:return "STOPPING";case SETTLING:return "SETTLING";default:return "FAULT";}
  }
  bool idleOff()const{return known&&!relay&&!pending&&!hold&&(state==IDLE||state==FAULT);}
  void stop(const char* why,bool fail=false){reason=why;fault|=fail;testing=false;state=STOPPING;}
  bool test(uint32_t now){
    if(enabled||!idleOff()||state!=IDLE||!timerKnown)return false;
    tested=false;testing=true;started=now;state=STARTING;reason="TIMER_TEST";return true;
  }
  Action step(uint32_t now,bool valid,float ml,bool baseline,bool pause){
    if(state==STARTING||state==RUNNING){
      if(pause)stop("PAUSED");
      else if(!testing){
        if(!enabled)stop("DISABLED");
        else if(!valid)stop("WEIGHT_INVALID",true);
        else if(ml<=limits.stopMl)stop("LOW_LEVEL");
        else if(uint32_t(now-started)>=limits.maxS*1000UL)stop("TIMEOUT");
      }
    }
    if(pending)return NONE;
    if(state==CHECK_OFF||state==STOPPING)
      return !last||uint32_t(now-last)>=2000?OFF:NONE;
    if(state==SETTLING){
      if(uint32_t(now-settled)<5000)return NONE;
      if(hold&&(!valid||ml>=limits.startMl)){fault=true;reason="NO_CONFIRMED_DRAIN";}
      hold=false;state=fault?FAULT:IDLE;return NONE;
    }
    if(state==FAULT)return NONE;
    if(state==STARTING&&testing)return ON;
    if(state==IDLE){
      if(pause||!enabled)return NONE;
      if(!known||relay){state=CHECK_OFF;return OFF;}
      if(tested&&timerKnown&&valid&&baseline&&ml>=limits.startMl){
        started=now;state=STARTING;hold=true;reason="HIGH_LEVEL";return ON;
      }
      if(uint32_t(now-last)>=15000)return QUERY;
    }
    if(state==RUNNING&&uint32_t(now-last)>=(testing?15000UL:3000UL))return QUERY;
    return NONE;
  }
  void sent(uint32_t now){pending=true;last=now;}
  void complete(Action a,uint32_t now,bool ok,bool on,int timer){
    pending=false;known=ok;relay=ok&&on;if(ok)timerKnown=timer>=0;
    if(a==OFF){
      if(!ok||on){reason="OFF_UNVERIFIED";return;}
      if(state==CHECK_OFF){state=IDLE;reason="OFF_CONFIRMED";return;}
      state=SETTLING;settled=now;return;
    }
    if(state==STOPPING)return; // operator/weight stop while TCP was in flight
    if(a==ON){
      if(!ok||!on||timer<=0||uint32_t(timer)>(testing?10:limits.maxS)){stop("ON_OR_TIMER_UNVERIFIED",true);return;}
      state=RUNNING;return;
    }
    if(a==QUERY&&state==RUNNING){
      if(testing){
        if(ok&&!on&&timer==0){testing=false;tested=true;state=IDLE;reason="TIMER_TEST_PASSED";}
        else stop("TIMER_TEST_FAILED",true);
      }else if(!ok)stop("LINK",true);
      else if(!on){state=SETTLING;settled=now;reason="PLUG_TIMER";}
      else if(timer<=0||uint32_t(timer)>limits.maxS)stop("TIMER_UNVERIFIED",true);
    }else if(a==QUERY&&state==IDLE){
      if(!ok){state=CHECK_OFF;reason="LINK";}
      else if(on)stop("UNEXPECTED_ON",true);
    }
  }
};
}
