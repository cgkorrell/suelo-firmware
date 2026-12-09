#include "controllers/AutoAWGPolicy.h"
#include <cassert>
#include <cstdio>
using P=suelo::AutoAWGPolicy;
P::Input safe(){P::Input i;i.valid=i.power=i.inhibited=i.armed=i.sensors=true;i.fan=2;i.mode=16;i.air=12;i.rh=65;i.evap=8;i.hot=40;return i;}
// Simulated confirmed actuator responses; real asynchronous ACK handling is in driver.
P::Output step(P& p,P::Input& i,uint32_t t){auto a=p.tick(t,i);switch(a.action){case P::INHIBIT:i.inhibited=true;i.relay=false;i.permission=false;break;case P::RELEASE:i.inhibited=false;i.permission=true;i.relay=true;break;case P::CONTINUOUS:i.mode=16;break;case P::SET_FAN:i.fan=a.fan;break;case P::MUTE:break;default:break;}return a;}
void start(P& p,P::Input& i,uint32_t t=0){assert(p.begin(t,i));assert(step(p,i,t).action!=P::RELEASE);assert(p.state==P::WAIT);assert(step(p,i,t+199999).action!=P::RELEASE);assert(step(p,i,t+200000).action==P::RELEASE);assert(p.state==P::STARTING);step(p,i,t+201000);assert(p.state==P::RUN);}
int main(){
  {P p;auto i=safe();assert(p.cfg.valid());i.inhibited=false;assert(!p.begin(0,i));i.inhibited=true;i.relay=true;assert(!p.begin(0,i));i.relay=false;i.sensors=false;assert(!p.begin(0,i));}
  {P p;auto i=safe();i.rh=49;assert(p.begin(0,i));step(p,i,0);step(p,i,200000);assert(p.state==P::WAIT);i.rh=50;i.lockout=true;assert(step(p,i,201000).action!=P::RELEASE);i.lockout=false;assert(step(p,i,202000).action==P::RELEASE);step(p,i,203000);i.rh=47;step(p,i,204000);assert(p.state==P::RUN);i.rh=45;assert(step(p,i,205000).action==P::INHIBIT);step(p,i,206000);assert(p.state==P::WAIT);i.rh=65;assert(step(p,i,405999).action!=P::RELEASE);assert(step(p,i,406000).action==P::RELEASE);}
  {P p;auto i=safe();start(p,i);i.evap=-5;for(uint32_t t=202000;t<=332000;t+=1000)step(p,i,t);assert(p.state==P::RUN);i.evap=-5.1;for(uint32_t t=333000;t<450000;t+=1000)step(p,i,t);assert(p.state==P::RUN);i.evap=-4.9;step(p,i,450000);i.evap=-6;for(uint32_t t=451000;t<=580000&&p.state==P::RUN;t+=1000)step(p,i,t);assert(p.state==P::DEFROST&&i.inhibited&&!i.relay&&p.desiredFan==2);auto t=p.entered+1000;i.evap=6;step(p,i,t);for(uint32_t d=1000;d<200000;d+=1000)step(p,i,t+d);assert(p.state==P::DEFROST);step(p,i,t+200000);assert(p.state==P::WAIT);assert(step(p,i,t+201000).action==P::RELEASE);}
  {P p;auto i=safe();start(p,i);i.evap=-6;step(p,i,202000);step(p,i,332000);assert(p.state==P::RUN); // long gap must not satisfy continuity
  for(uint32_t t=333000;t<470000&&p.state==P::RUN;t+=1000){step(p,i,t);}assert(p.state==P::DEFROST);auto t=p.entered;for(uint32_t d=1000;d<=p.cfg.maxDefrostMs;d+=1000)step(p,i,t+d);assert(p.state==P::FAULT&&p.fault==P::DEFROST_TIMEOUT&&!i.relay&&p.desiredFan==2);assert(p.leaveFault(i));}
  {P p;auto i=safe();start(p,i);i.hot=75;assert(step(p,i,202000).action==P::INHIBIT);assert(p.state==P::FAULT&&p.fault==P::HOT);assert(!i.relay&&i.inhibited);i.hot=40;step(p,i,203000);assert(p.state==P::FAULT);assert(p.leaveFault(i));}
  {P p;auto i=safe();start(p,i);i.fan=0;i.hot=75;assert(step(p,i,202000).action==P::INHIBIT);assert(step(p,i,203000).action==P::SET_FAN);assert(i.fan==2&&i.inhibited&&!i.relay);}
  {P p;auto i=safe();start(p,i);i.sensors=false;assert(step(p,i,202000).action==P::INHIBIT);assert(p.state==P::FAULT&&p.fault==P::SENSOR);}
  {P p;auto i=safe();start(p,i);i.valid=false;assert(step(p,i,202000).action==P::MUTE);assert(p.muted&&p.fault==P::LINK);i.valid=true;assert(!p.leaveFault(i));}
  {P p;auto i=safe();start(p,i);i.hot=75;i.armed=false;assert(p.tick(202000,i).action==P::MUTE);assert(p.state==P::FAULT&&p.muted);}
  {P p;auto i=safe();start(p,i);p.stop(202000);assert(step(p,i,202000).action==P::INHIBIT);step(p,i,203000);assert(p.state==P::MANUAL&&i.inhibited&&!i.relay);}
  {P p;auto i=safe();i.fan=0;assert(p.begin(0,i));for(unsigned t=0;t<=15000;t+=1000)step(p,i,t);assert(i.fan==1);for(unsigned t=16000;t<=30000;t+=1000)step(p,i,t);assert(i.fan==2);i.air=19;for(unsigned t=31000;t<=45000;t+=1000)step(p,i,t);assert(i.fan==1);for(unsigned t=46000;t<=60000;t+=1000)step(p,i,t);assert(i.fan==0);}
  {P p;auto i=safe();i.mode=2;assert(p.begin(0,i));assert(step(p,i,0).action==P::CONTINUOUS);assert(i.mode==16);}
  {P p;auto i=safe();start(p,i,UINT32_MAX-100000);assert(p.state==P::RUN);}
  std::puts("PASS: auto enable gating, humidity hysteresis, lockout/dwell, strict frost/time, continuity, thaw/dwell, defrost timeout, thermal/sensor/link faults, stop, fan hysteresis, mode, uptime wrap");
}
