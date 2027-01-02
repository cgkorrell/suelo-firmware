#define LOW 0 // Match Arduino GPIO macro; catch enum-name collisions in host tests.
#define HIGH 1
#include "controllers/AutoAWGPolicy.h"
#include <cassert>
#include <cstdio>
using P=suelo::AutoAWGPolicy;
P::Input safe(){P::Input i;i.rxFresh=true;i.valid=i.power=i.inhibited=i.armed=i.sensors=i.permission=true;i.fan=2;i.mode=16;i.evap=8;i.hot=40;return i;}
// Simulated confirmed actuator responses; real asynchronous ACK handling is in driver.
P::Output step(P& p,P::Input& i,uint32_t t){auto a=p.tick(t,i);switch(a.action){case P::INHIBIT:i.inhibited=true;i.relay=false;i.permission=true;break;case P::RELEASE:i.inhibited=false;i.permission=true;i.relay=true;break;case P::CONTINUOUS:i.mode=16;break;case P::SET_FAN:i.fan=a.fan;break;case P::MUTE:i.armed=false;break;case P::REARM_NATIVE:i.armed=true;p.muted=false;if(i.power){i.inhibited=true;i.relay=false;}break;case P::POWER_ON:i.power=true;break;default:break;}return a;}
void start(P& p,P::Input& i,uint32_t t=0){assert(p.begin(t,i));i.lockout=true;i.permission=false;assert(step(p,i,t).action==P::SET_FAN&&i.fan==0);assert(p.state==P::WAIT);assert(step(p,i,t+199999).action!=P::RELEASE&&i.fan==0);i.lockout=false;i.permission=true;assert(step(p,i,t+200000).action==P::SET_FAN&&i.fan==2);assert(step(p,i,t+200001).action==P::RELEASE);assert(p.state==P::STARTING);step(p,i,t+201000);assert(p.state==P::RUN);}
int main(){
  {P p;auto i=safe();assert(p.cfg.valid());i.inhibited=false;assert(!p.begin(0,i));i.inhibited=true;i.relay=true;assert(!p.begin(0,i));i.relay=false;i.sensors=false;assert(!p.begin(0,i));}
  {P p;auto i=safe();assert(p.begin(0,i));i.lockout=true;step(p,i,0);assert(step(p,i,200000).action!=P::RELEASE);i.lockout=false;assert(step(p,i,201000).action==P::SET_FAN);assert(step(p,i,201001).action==P::RELEASE);step(p,i,202000);assert(p.state==P::RUN);p.stop(203000);assert(step(p,i,203000).action==P::INHIBIT);assert(step(p,i,204000).action==P::SET_FAN&&i.fan==0);step(p,i,204001);assert(p.state==P::MANUAL);}
  {P p;auto i=safe();start(p,i);i.evap=0;for(uint32_t t=202000;t<=332000;t+=1000)step(p,i,t);assert(p.state==P::RUN);i.evap=-0.1;for(uint32_t t=333000;t<450000;t+=1000)step(p,i,t);assert(p.state==P::RUN);i.evap=0.1;step(p,i,450000);i.evap=-6;for(uint32_t t=451000;t<=580000&&p.state==P::RUN;t+=1000)step(p,i,t);assert(p.state==P::DEFROST&&i.inhibited&&!i.relay&&p.desiredFan==2);auto t=p.entered+1000;i.evap=6;step(p,i,t);for(uint32_t d=1000;d<60000;d+=1000)step(p,i,t+d);assert(p.state==P::DEFROST);step(p,i,t+60000);assert(p.state==P::DEFROST&&p.drainage==P::THAW_DRAIN&&i.fan==0);step(p,i,t+61000);assert(p.drainConfirmed);assert(step(p,i,t+120999).action!=P::RELEASE);step(p,i,t+121000);assert(p.state==P::WAIT);assert(step(p,i,t+122000).action==P::SET_FAN);assert(step(p,i,t+123000).action==P::RELEASE);}
  {P p;auto i=safe();start(p,i);i.evap=-6;step(p,i,202000);step(p,i,332000);assert(p.state==P::RUN); // long gap must not satisfy continuity
  for(uint32_t t=333000;t<470000&&p.state==P::RUN;t+=1000){step(p,i,t);}assert(p.state==P::DEFROST);auto t=p.entered;
  // Long cold-air defrost stays inhibited, including past the advisory timer.
  for(uint32_t d=1000;d<=2*p.cfg.maxDefrostMs;d+=1000){assert(step(p,i,t+d).action!=P::RELEASE);assert(p.state==P::DEFROST&&p.fault==P::NONE&&!i.relay&&i.inhibited&&i.fan==2);}
  // A later thaw still needs the full qualification and drain before release.
  t+=2*p.cfg.maxDefrostMs+1000;i.evap=p.cfg.thawC+1;
  for(uint32_t d=0;d<p.cfg.thawMs;d+=1000){assert(step(p,i,t+d).action!=P::RELEASE&&p.drainage==P::NO_DRAIN);}
  assert(step(p,i,t+p.cfg.thawMs).action==P::SET_FAN&&p.drainage==P::THAW_DRAIN);
  t+=p.cfg.thawMs+1000;step(p,i,t);assert(p.drainConfirmed);
  assert(step(p,i,t+p.thawDrainMs-1).action!=P::RELEASE&&p.state==P::DEFROST);
  assert(step(p,i,t+p.thawDrainMs).action!=P::RELEASE&&p.state==P::WAIT);
  assert(step(p,i,t+p.thawDrainMs+1000).action==P::SET_FAN);
  assert(step(p,i,t+p.thawDrainMs+1001).action==P::RELEASE);}
  {P p;auto i=safe();start(p,i);assert(p.requestDefrost(202000,i));step(p,i,202000);i.evap=0;auto t=p.entered+p.cfg.maxDefrostMs+1000;step(p,i,t);assert(p.state==P::DEFROST);p.stop(t+1000);step(p,i,t+1000);step(p,i,t+1001);assert(p.state==P::MANUAL&&!i.relay&&i.inhibited);}
  {P p;auto i=safe();start(p,i);assert(p.requestDefrost(202000,i));step(p,i,202000);i.evap=0;auto t=p.entered+p.cfg.maxDefrostMs+1000;step(p,i,t);assert(p.state==P::DEFROST);i.hot=75;assert(step(p,i,t+1000).action!=P::RELEASE&&p.state==P::FAULT&&p.fault==P::HOT&&!i.relay);}
  {P p;auto i=safe();start(p,i);i.hot=75;assert(step(p,i,202000).action==P::INHIBIT);assert(p.state==P::FAULT&&p.fault==P::HOT);assert(!i.relay&&i.inhibited);i.hot=40;step(p,i,203000);assert(p.state==P::FAULT);assert(p.leaveFault(i));}
  {P p;auto i=safe();start(p,i);i.fan=0;i.hot=75;assert(step(p,i,202000).action==P::INHIBIT);assert(step(p,i,203000).action==P::SET_FAN);assert(i.fan==2&&i.inhibited&&!i.relay);}
  {P p;auto i=safe();start(p,i);i.sensors=false;assert(step(p,i,202000).action==P::NOTHING);assert(p.state==P::RUN);assert(step(p,i,204999).action==P::NOTHING);assert(step(p,i,205000).action==P::INHIBIT);assert(p.state==P::FAULT&&p.fault==P::SENSOR);}
  {P p;auto i=safe();start(p,i);i.valid=i.rxFresh=false;assert(step(p,i,202000).action==P::MUTE);assert(p.muted&&p.state==P::RECOVER&&p.recoveryReason==P::LINK);i.valid=i.rxFresh=true;assert(step(p,i,203000).action==P::REARM_NATIVE);assert(i.inhibited&&!i.relay&&!p.muted);step(p,i,203001);assert(p.state==P::WAIT);step(p,i,203002);assert(step(p,i,403001).action!=P::RELEASE);assert(step(p,i,403002).action==P::SET_FAN);assert(step(p,i,403003).action==P::RELEASE);}
  {P p;auto i=safe();start(p,i);i.hot=75;i.armed=false;assert(p.tick(202000,i).action==P::MUTE);assert(p.state==P::FAULT&&p.muted);}
  {P p;auto i=safe();start(p,i);p.stop(202000);assert(step(p,i,202000).action==P::INHIBIT);assert(step(p,i,203000).action==P::SET_FAN&&i.fan==0);step(p,i,203001);assert(p.state==P::MANUAL&&i.inhibited&&!i.relay);}
  {P p;auto i=safe();i.fan=0;assert(p.begin(0,i));i.lockout=true;assert(step(p,i,0).action==P::NOTHING);assert(i.fan==0);}
  {P p;auto i=safe();i.mode=2;assert(p.begin(0,i));assert(step(p,i,0).action==P::CONTINUOUS);assert(i.mode==16);assert(step(p,i,1).action==P::RELEASE);}
  {P p;auto i=safe();start(p,i,UINT32_MAX-100000);assert(p.state==P::RUN);}
  {P p;auto i=safe();i.mode=1;i.fan=0;i.lockout=true;i.permission=false;assert(p.begin(0,i));for(uint32_t t=0;t<200000;t+=1000)assert(step(p,i,t).action==P::NOTHING);assert(p.state==P::WAIT);i.lockout=false;assert(step(p,i,200000).action==P::NOTHING);i.permission=true;assert(step(p,i,201000).action==P::CONTINUOUS);assert(step(p,i,202000).action==P::SET_FAN);assert(step(p,i,203000).action==P::RELEASE);}
  {P p;auto i=safe();assert(p.begin(0,i));p.trip(P::MODE,100);i.fan=0;i.lockout=true;assert(p.tick(200,i).action==P::NOTHING);i.lockout=false;assert(p.tick(300,i).action==P::SET_FAN);i.fan=2;assert(p.leaveFault(i,400));assert(p.entered==400&&!p.productionRequested());}
  {P p;auto i=safe();assert(p.begin(0,i));p.trip(P::MODE,100);i.fan=0;i.armed=false;assert(!p.mayRearmFaultFan(4099,i,0));assert(!p.mayRearmFaultFan(4100,i,1000));assert(p.mayRearmFaultFan(4100,i,999));i.lockout=true;assert(!p.mayRearmFaultFan(4100,i,0));i.lockout=false;i.relay=true;assert(!p.mayRearmFaultFan(4100,i,0));i.relay=false;i.inhibited=false;assert(!p.mayRearmFaultFan(4100,i,0));i.inhibited=true;i.valid=false;assert(!p.mayRearmFaultFan(4100,i,0));i.valid=true;i.busy=true;assert(!p.mayRearmFaultFan(4100,i,0));i.busy=false;i.armed=true;assert(p.tick(4100,i).action==P::SET_FAN);i.fan=2;assert(p.tick(5000,i).action==P::NOTHING);assert(p.state==P::FAULT);}
  // Fan override and production drain never issue a compressor action in normal RUN.
  {P p;auto i=safe();start(p,i);assert(p.setOverride(0));assert(step(p,i,202000).action==P::SET_FAN&&i.fan==0&&i.relay);assert(p.setOverride(2));step(p,i,203000);assert(i.fan==2&&i.relay);assert(p.requestDrain(204000,i));assert(!p.setOverride(1));assert(step(p,i,204000).action==P::SET_FAN&&i.fan==0&&i.relay);i.busy=true;step(p,i,205000);assert(!p.drainConfirmed);i.busy=false;step(p,i,206000);assert(p.drainConfirmed);step(p,i,215999);assert(i.fan==0&&i.relay);assert(step(p,i,216000).action==P::SET_FAN&&i.fan==2&&i.relay&&p.drainage==P::NO_DRAIN);assert(p.setOverride(-1));}
  {P p;auto i=safe();start(p,i);p.periodicDrain=true;step(p,i,202000);step(p,i,801999);assert(p.drainage==P::NO_DRAIN);assert(step(p,i,802000).action==P::SET_FAN&&p.drainage==P::RUN_DRAIN&&i.relay);step(p,i,803000);step(p,i,813000);assert(p.drainage==P::NO_DRAIN&&i.fan==2&&i.relay);}
  {P p;auto i=safe();start(p,i);assert(p.requestDrain(202000,i));step(p,i,202000);i.hot=75;assert(step(p,i,203000).action==P::INHIBIT&&p.state==P::FAULT&&p.drainage==P::NO_DRAIN&&p.desiredFan==2);}
  {P p;auto i=safe();start(p,i);assert(p.requestDrain(202000,i));step(p,i,202000);p.stop(203000);assert(step(p,i,203000).action==P::INHIBIT&&p.state==P::STOPPING&&p.drainage==P::NO_DRAIN);}
  {P p;auto i=safe();start(p,i);assert(p.requestDrain(202000,i));step(p,i,202000);i.relay=false;assert(step(p,i,203000).action==P::INHIBIT&&p.state==P::WAIT&&p.drainage==P::NO_DRAIN);}
  {P p;auto i=safe();start(p,i);assert(p.requestDrain(202000,i));step(p,i,202000);step(p,i,203000);i.fan=1;step(p,i,204000);assert(p.state==P::FAULT&&p.desiredFan==2);assert(step(p,i,205000).action==P::INHIBIT);}
  {P p;auto i=safe();start(p,i);assert(p.requestDefrost(202000,i));assert(step(p,i,202000).action==P::INHIBIT);assert(p.state==P::DEFROST&&!i.relay);}
  {P p;auto i=safe();start(p,i);p.stop(202000);i.sensors=false;assert(step(p,i,202000).action==P::INHIBIT);assert(step(p,i,203000).action==P::SET_FAN);step(p,i,203001);assert(p.state==P::MANUAL);}
  {P p;auto i=safe();start(p,i);p.stop(202000);i.sensors=false;i.hotValid=true;i.hot=75;assert(step(p,i,202000).action==P::INHIBIT&&p.state==P::FAULT&&p.fault==P::HOT);}
  {P p;auto i=safe();start(p,i);i.evap=-6;step(p,i,202000);for(unsigned t=203000;t<=321000;t+=1000)step(p,i,t);assert(p.requestDrain(321000,i));step(p,i,321000);assert(step(p,i,322000).action==P::INHIBIT&&p.state==P::DEFROST&&p.drainage==P::NO_DRAIN);}
  {P p;auto i=safe();start(p,i);i.sensors=false;step(p,i,202000);i.sensors=true;step(p,i,203000);assert(p.state==P::RUN&&i.relay);}
  {P p;auto i=safe();assert(p.begin(0,i));i.lockout=true;step(p,i,0);i.lockout=false;i.sensors=false;assert(step(p,i,200000).action!=P::RELEASE&&p.state==P::WAIT);i.sensors=true;assert(step(p,i,201000).action==P::SET_FAN);assert(step(p,i,201001).action==P::RELEASE);}
  {P p;auto i=safe();start(p,i);assert(p.requestDefrost(202000,i));step(p,i,202000);i.sensors=false;step(p,i,203000);assert(p.state==P::DEFROST&&!i.relay);i.sensors=true;step(p,i,204000);assert(p.state==P::DEFROST);}
  {P p;auto i=safe();start(p,i);assert(p.requestDrain(202000,i));step(p,i,202000);i.sensors=false;assert(step(p,i,203000).action==P::SET_FAN&&i.fan==2&&i.relay&&p.drainage==P::NO_DRAIN);}
  // Post-thaw drain cannot release early or continue if native inhibition disappears.
  {P p;auto i=safe();start(p,i);assert(p.requestDefrost(202000,i));step(p,i,202000);i.evap=6;uint32_t t=203000;for(;t<=403000&&p.drainage==P::NO_DRAIN;t+=1000)step(p,i,t);assert(p.drainage==P::THAW_DRAIN&&!i.relay&&i.inhibited);i.inhibited=false;assert(p.tick(t,i).action!=P::RELEASE&&p.state==P::FAULT);assert(step(p,i,t+1000).action==P::INHIBIT);}
  {P p;auto i=safe();start(p,i);assert(p.requestDrain(202000,i));i.busy=true;step(p,i,202000);step(p,i,246999);assert(p.state==P::RUN);step(p,i,247000);assert(p.state==P::FAULT&&p.fault==P::FAN);i.busy=false;assert(step(p,i,248000).action==P::INHIBIT);}
  {P p;auto i=safe();start(p,i,UINT32_MAX-210000);uint32_t t=UINT32_MAX-5000;assert(p.requestDrain(t,i));step(p,i,t);step(p,i,t+1000);assert(p.drainConfirmed);step(p,i,t+10999);assert(i.fan==0);step(p,i,t+11000);assert(i.fan==2&&i.relay);}
  // Expanded temperature limits and explicit minimum separation.
  {P p;p.cfg.frostC=-20;p.cfg.thawC=0;assert(p.cfg.valid());p.cfg.frostC=0;p.cfg.thawC=.5;assert(p.cfg.valid());p.cfg.thawC=.49;assert(!p.cfg.valid());p.cfg.thawC=NAN;assert(!p.cfg.valid());p.cfg.frostC=5;p.cfg.thawC=5.5;assert(p.cfg.valid());p.cfg.frostC=5.1;assert(!p.cfg.valid());p.cfg.frostC=-5;p.cfg.thawC=.5;assert(p.cfg.valid());p.cfg.minOffMs=189999;assert(!p.cfg.valid());}

  {P p;auto i=safe();start(p,i);p.periodicDrain=true;p.periodicDrainMinC=2;i.evap=1;step(p,i,202000);step(p,i,900000);assert(p.drainage==P::NO_DRAIN&&i.fan==2);i.evap=2;step(p,i,901000);assert(step(p,i,1500999).action!=P::SET_FAN);assert(step(p,i,1501000).action==P::SET_FAN);}
  {P p;auto i=safe();start(p,i);p.periodicDrainMinC=2;i.evap=1;assert(p.requestDrain(202000,i));assert(step(p,i,202000).action==P::SET_FAN);}
  {P p;auto i=safe();p.cfg.frostC=0;p.cfg.thawC=.5;p.cfg.thawMs=120000;start(p,i);assert(p.requestDefrost(202000,i));step(p,i,202000);i.evap=.5;for(uint32_t t=203000;t<=402000;t+=1000)step(p,i,t);assert(p.drainage==P::NO_DRAIN);i.evap=.625;for(uint32_t t=403000;t<=533000&&p.drainage==P::NO_DRAIN;t+=1000)step(p,i,t);assert(p.drainage==P::THAW_DRAIN&&!i.relay);}
  // Shutdown timer begins only with confirmed inhibition and LOW, including lockout.
  {using S=suelo::StopPostRun;S s;assert(s.tick(0,false,false,2,true)==S::WAIT);assert(s.tick(100,true,false,2,true)==S::SET_LOW_FAN);assert(s.tick(500,true,true,2,true)==S::WAIT);assert(s.tick(1000,true,false,0,true)==S::WAIT);assert(s.confirmed&&s.elapsed(1000)==0);assert(s.tick(60999,true,false,0,true)==S::WAIT);assert(s.tick(61000,true,false,0,true)==S::STANDBY);}
  {using S=suelo::StopPostRun;S s;assert(s.tick(0,true,false,2,true)==S::SET_LOW_FAN);assert(s.tick(1000,true,false,2,true)==S::SKIPPED);}
  {using S=suelo::StopPostRun;S s;assert(s.tick(0,true,false,0,true)==S::WAIT);assert(s.tick(20000,false,false,0,true)==S::WAIT);assert(s.tick(30000,true,false,0,true)==S::WAIT);assert(s.tick(89999,true,false,0,true)==S::WAIT);assert(s.tick(90000,true,false,0,true)==S::STANDBY);}
  {using S=suelo::StopPostRun;S s;uint32_t now=UINT32_MAX-2000;assert(s.tick(now,true,false,0,true)==S::WAIT);assert(s.tick(now+60000,true,false,0,true)==S::STANDBY);}
  {P p;auto i=safe();i.lockout=true;i.permission=false;assert(p.begin(0,i));assert(step(p,i,0).action==P::SET_FAN&&i.fan==0);assert(step(p,i,200000).action==P::NOTHING);i.lockout=false;i.permission=true;assert(step(p,i,201000).action==P::SET_FAN&&i.fan==2);assert(step(p,i,201001).action==P::RELEASE);}
  // Independent duration and frame-count gates, including duplicate calls from
  // controller and policy, skipped frame IDs, normal/different-state resets.
  {suelo::NativeVerify v;assert(v.waiting(0,2,10));assert(v.waiting(3000,2,10)&&v.frames==1);assert(v.waiting(3100,2,20)&&v.frames==2);assert(v.waiting(3101,2,20)&&v.frames==2);assert(v.waiting(3200,2,21));assert(v.waiting(3300,2,22));assert(!v.waiting(3400,2,23)&&v.frames==5);}
  {suelo::NativeVerify v;for(uint32_t t=0;t<=1000;t+=250)assert(v.waiting(t,2,t/250));assert(v.frames==5);assert(v.waiting(3000,2,4));assert(!v.waiting(3001,2,5));assert(!v.waiting(3100,0,6)&&v.frames==0);assert(v.waiting(3200,2,7)&&v.frames==1);assert(v.waiting(3300,3,8)&&v.frames==1);}
  {suelo::NativeVerify v;uint32_t t=UINT32_MAX-1500;for(uint32_t n=0;n<5;++n)assert(v.waiting(t+n*500,2,UINT32_MAX-2+n));assert(!v.waiting(t+3000,2,3));}
  // A cached unexpected status can never confirm by itself. A good frame cancels it.
  {P p;auto i=safe();start(p,i);i.power=false;i.relay=false;i.frameSeq=10;assert(step(p,i,202000).action==P::NOTHING&&p.state==P::RUN);assert(step(p,i,205500).action==P::NOTHING&&p.state==P::RUN);i.power=i.relay=true;++i.frameSeq;step(p,i,205501);assert(p.state==P::RUN&&!p.verifyingNative());}
  // A real native OFF survives the verification gate, then observes the full
  // standby off-time before native power ON (even if inhibit was not retained).
  {P p;auto i=safe();start(p,i);i.power=i.relay=i.inhibited=false;i.frameSeq=11;assert(step(p,i,202000).action==P::NOTHING);
   for(uint32_t t=202250;t<=203000;t+=250){++i.frameSeq;assert(step(p,i,t).action==P::NOTHING&&p.state==P::RUN);}
   ++i.frameSeq;assert(step(p,i,204999).action==P::NOTHING&&p.state==P::RUN);
   ++i.frameSeq;step(p,i,205000);assert(p.state==P::RECOVER&&p.recoveryAttempts==1);
   assert(step(p,i,404999).action==P::NOTHING);i.permission=false;assert(step(p,i,405000).action==P::NOTHING);i.permission=true;assert(step(p,i,405001).action==P::POWER_ON);i.relay=true;i.fan=0;assert(step(p,i,405002).action==P::SET_FAN&&p.state==P::RUN&&i.relay&&i.fan==2);assert(step(p,i,405003).action==P::NOTHING&&i.relay);}
  // Unknown power on one decoded frame, or one strange native mode/fan, is not a latch.
  {P p;auto i=safe();start(p,i);i.valid=false;i.frameSeq=21;assert(step(p,i,202000).action==P::NOTHING&&p.state==P::RUN);i.valid=true;++i.frameSeq;step(p,i,202300);i.mode=1;++i.frameSeq;step(p,i,202500);assert(p.state==P::RUN);i.mode=16;++i.frameSeq;step(p,i,202800);i.fan=-1;++i.frameSeq;step(p,i,203000);assert(p.state==P::RUN);i.fan=2;++i.frameSeq;step(p,i,203300);assert(p.state==P::RUN);}
  {P p;auto i=safe();start(p,i);i.power=i.relay=false;i.frameSeq=1;step(p,i,202000);i.hot=75;i.hotValid=true;step(p,i,202100);assert(p.state==P::FAULT&&p.fault==P::HOT);}
  // STOP cancels a recovery, including before native power-on.
  {P p;auto i=safe();i.power=i.inhibited=false;i.permission=false;p.deferStart(0);step(p,i,0);p.stop(1000);assert(step(p,i,1000).action==P::NOTHING&&p.state==P::MANUAL);assert(step(p,i,300000).action==P::NOTHING);}
  {P p;auto i=safe();i.power=i.inhibited=false;p.deferStart(0);assert(step(p,i,0).action==P::POWER_ON);i.relay=true;assert(step(p,i,1).action==P::NOTHING&&p.state==P::RUN);}
  // Invalid status resets continuous confirmed standby qualification.
  {P p;auto i=safe();i.power=i.inhibited=false;i.permission=false;p.deferStart(0);step(p,i,0);i.valid=i.rxFresh=false;assert(step(p,i,190000).action==P::MUTE);i.valid=i.rxFresh=i.permission=true;assert(step(p,i,191000).action==P::REARM_NATIVE);step(p,i,191001);assert(step(p,i,200000).action==P::NOTHING);assert(step(p,i,391001).action==P::POWER_ON);}
  {P p;auto i=safe();start(p,i);i.valid=i.rxFresh=false;step(p,i,202000);assert(step(p,i,702000).action==P::MUTE&&p.state==P::FAULT&&p.fault==P::LINK);}
  {P p;auto i=safe();start(p,i);p.recoveryAttempts=P::maxRecoveryAttempts;i.valid=i.rxFresh=false;assert(step(p,i,202000).action==P::MUTE&&p.state==P::FAULT);}
  {P p;auto i=safe();start(p,i);p.recoveryAttempts=P::maxRecoveryAttempts;step(p,i,p.entered+P::stableRunMs);assert(p.recoveryAttempts==0);}
  // Defrost interrupted by a link loss must return to thaw/drain, not release.
  {P p;auto i=safe();start(p,i);assert(p.requestDefrost(202000,i));step(p,i,202000);i.evap=-5;i.valid=i.rxFresh=false;assert(step(p,i,203000).action==P::MUTE&&p.state==P::RECOVER);i.valid=i.rxFresh=true;step(p,i,204000);step(p,i,204001);assert(p.state==P::DEFROST);for(uint32_t t=205000;t<=405000;t+=1000)assert(step(p,i,t).action!=P::RELEASE);assert(p.state==P::DEFROST&&i.inhibited&&!i.relay);}
  // Stop while native power-on is in flight: wait for its result, then inhibit or
  // accept confirmed standby, rather than latching a spurious POWER fault.
  {P p;auto i=safe();i.power=i.inhibited=false;i.permission=false;p.deferStart(0);step(p,i,0);p.stop(1000);i.busy=true;assert(step(p,i,1000).action==P::NOTHING&&p.state==P::STOPPING);i.busy=false;assert(step(p,i,1200).action==P::NOTHING&&p.state==P::MANUAL);}
  {P p;auto i=safe();i.power=i.inhibited=false;i.permission=false;p.deferStart(0);step(p,i,0);p.stop(1000);i.busy=true;step(p,i,1000);i.busy=false;i.power=i.relay=true;assert(step(p,i,1200).action==P::INHIBIT);assert(step(p,i,1300).action==P::SET_FAN);step(p,i,1400);assert(p.state==P::MANUAL&&i.inhibited&&!i.relay);}
  // Explicit START adopts healthy native RUN and configures fan/mode without
  // inhibit/release. Native mode changes are allowed to stop the compressor;
  // if that happens the existing off-time logic applies.
  {P p;auto i=safe();i.inhibited=false;i.relay=true;i.fan=0;p.deferStart(0,true);assert(step(p,i,0).action==P::SET_FAN&&p.state==P::RUN&&i.relay);assert(step(p,i,1).action==P::NOTHING);}
  {P p;auto i=safe();i.inhibited=false;i.relay=true;i.mode=1;p.deferStart(0,true);assert(step(p,i,0).action==P::CONTINUOUS&&i.relay);assert(step(p,i,1).action==P::NOTHING&&p.state==P::RUN);}
  {P p;auto i=safe();i.inhibited=false;i.relay=true;i.mode=1;p.deferStart(0,true);assert(step(p,i,0).action==P::CONTINUOUS);i.relay=false;assert(step(p,i,1).action==P::INHIBIT);i.lockout=true;i.permission=false;step(p,i,2);assert(p.state==P::WAIT);step(p,i,3);assert(step(p,i,200002).action!=P::RELEASE);}
  // No adoption if native starts unexpectedly before the qualified off dwell,
  // or if required sensors/protection are not healthy.
  {P p;auto i=safe();i.power=i.inhibited=false;i.permission=false;p.deferStart(0);step(p,i,0);i.power=i.relay=i.permission=true;assert(step(p,i,1000).action==P::INHIBIT&&p.state==P::RECOVER);}
  {P p;auto i=safe();i.inhibited=false;i.relay=true;p.deferStart(0,true);i.hot=75;assert(step(p,i,0).action==P::INHIBIT&&p.state==P::FAULT&&p.fault==P::HOT);}
  {P p;auto i=safe();i.inhibited=false;i.relay=true;p.deferStart(0,true);i.sensors=false;assert(step(p,i,0).action==P::INHIBIT);}
  // Native permission is sufficient in ordinary startup, with no extra 200 s.
  {P p;auto i=safe();i.fan=0;assert(p.begin(0,i));assert(step(p,i,0).action==P::SET_FAN);assert(step(p,i,1).action==P::RELEASE);}
  {P p;auto i=safe();i.power=i.inhibited=false;i.lockout=true;i.permission=false;p.deferStart(0);assert(step(p,i,0).action==P::NOTHING);i.lockout=false;i.permission=true;assert(step(p,i,1000).action==P::POWER_ON);}
  // Actual native lockout after unexpected standby removes duplicate timer.
  {P p;auto i=safe();start(p,i);i.power=i.relay=i.inhibited=i.permission=false;i.lockout=true;for(uint32_t t=202000;t<=205000;t+=500){++i.frameSeq;step(p,i,t);}assert(p.state==P::RECOVER&&!p.restartPrecaution);i.lockout=false;assert(step(p,i,206000).action==P::NOTHING);i.permission=true;assert(step(p,i,206001).action==P::POWER_ON);i.relay=true;assert(step(p,i,206002).action==P::NOTHING&&p.state==P::RUN);}
  {P p;auto i=safe();start(p,i);i.valid=i.rxFresh=false;step(p,i,202000);i.valid=i.rxFresh=true;step(p,i,203000);i.lockout=true;i.permission=false;step(p,i,203001);assert(p.state==P::WAIT&&!p.restartPrecaution);step(p,i,203002);i.lockout=false;i.permission=true;assert(step(p,i,204000).action==P::SET_FAN);assert(step(p,i,204001).action==P::RELEASE);}
  // Thaw/drain still requires native permission and lockout clearance.
  {P p;auto i=safe();start(p,i);assert(p.requestDefrost(202000,i));step(p,i,202000);i.evap=8;i.lockout=true;i.permission=false;for(uint32_t t=203000;t<=273000;t+=1000)step(p,i,t);assert(p.state==P::DEFROST&&p.drainage==P::NO_DRAIN);i.lockout=false;assert(step(p,i,274000).action==P::NOTHING);i.permission=true;assert(step(p,i,283000).action==P::SET_FAN&&p.drainage==P::THAW_DRAIN);}
  // A latched/muted fault does not veto an explicit reboot when shutdown is confirmed.
  {P p;auto i=safe();assert(!p.faultRebootSafe(i));p.trip(P::DEFROST_TIMEOUT,0);p.muted=true;i.armed=false;assert(p.faultRebootSafe(i));i.power=false;i.inhibited=false;assert(p.faultRebootSafe(i));i.relay=true;assert(!p.faultRebootSafe(i));i.relay=false;i.busy=true;assert(!p.faultRebootSafe(i));i.busy=false;i.valid=false;assert(!p.faultRebootSafe(i));i.valid=true;i.power=true;assert(!p.faultRebootSafe(i));i.inhibited=true;assert(p.faultRebootSafe(i));}
  std::puts("PASS: auto enable gating, humidity hysteresis, lockout/dwell, strict frost/time, continuity, thaw/dwell, extended defrost, thermal/sensor/link faults, stop, fan hysteresis, mode, uptime wrap, confirmed drain dwell, periodic/forced drainage, override, preemption, transient sensor loss");
}
