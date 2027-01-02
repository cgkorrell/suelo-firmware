#include "../../libraries/SueloCore/src/controllers/PumpPolicy.h"
#include "../../libraries/SueloCore/src/controllers/AwgWaterAccounting.h"
#include <cassert>
using namespace suelo;
int main(){
  PumpPolicy p;
  assert(p.limits.valid());
  assert(p.step(1,true,20000,true,false)==PumpPolicy::OFF);
  p.sent(1);p.complete(PumpPolicy::OFF,2,true,false,0);
  assert(p.state==PumpPolicy::IDLE);
  assert(p.test(3));assert(p.step(3,true,0,false,false)==PumpPolicy::ON);
  p.sent(3);p.complete(PumpPolicy::ON,4,true,true,10);
  assert(p.step(15003,true,0,false,false)==PumpPolicy::QUERY);
  p.sent(15003);p.complete(PumpPolicy::QUERY,15004,true,false,0);
  assert(p.tested);
  p.enabled=true;
  assert(p.step(15005,true,19999,true,false)==PumpPolicy::NONE);
  assert(p.step(15006,true,20000,false,false)==PumpPolicy::NONE);
  assert(p.step(15007,true,20000,true,false)==PumpPolicy::ON);
  assert(p.hold);p.sent(15007);p.complete(PumpPolicy::ON,15008,true,true,100);
  assert(p.step(18007,true,4999,true,false)==PumpPolicy::OFF);
  p.sent(18007);p.complete(PumpPolicy::OFF,18008,true,false,0);
  assert(p.step(23008,true,4900,false,false)==PumpPolicy::NONE);
  assert(!p.hold&&p.state==PumpPolicy::IDLE);
  assert(p.step(23009,true,20000,true,false)==PumpPolicy::ON);
  p.sent(23009);p.complete(PumpPolicy::ON,23010,true,true,100);
  assert(p.step(123009,true,7300,true,false)==PumpPolicy::OFF);
  p.sent(123009);p.complete(PumpPolicy::OFF,123010,false,false,-1);
  assert(p.step(125009,true,7300,true,false)==PumpPolicy::OFF);
  p.sent(125009);p.complete(PumpPolicy::OFF,125010,true,false,0);
  p.step(130010,true,7300,false,false);assert(!p.hold);
  // The existing cumulative accounting observes a single settled net delta.
  AwgWaterAccounting w;uint32_t prod=0,transfer=0;
  w.observe(20000,10000,prod,transfer);
  w.observe(5000,20000,prod,transfer);
  assert(w.observe(5000,30000,prod,transfer)&&transfer==15000&&prod==0);
  assert(w.transferredMl==15000);
  assert(!w.observe(5000,40000,prod,transfer)&&w.transferredMl==15000);
}
