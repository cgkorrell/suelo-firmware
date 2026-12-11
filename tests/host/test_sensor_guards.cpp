#include <cassert>
#include <cstdio>
#include "controllers/TemperatureOffsets.h"
#include "drivers/HX711SampleGuard.h"
using namespace suelo;
int main(){
  TemperatureOffsets t;assert(t.valid());assert(t.apply(t.EVAP,2)==2);assert(t.set(t.EVAP,.5));assert(t.apply(t.EVAP,-1)==-.5);assert(isnan(t.apply(t.EVAP,NAN)));assert(!t.set(t.HOT,5.01));assert(!t.set(t.HOT,NAN));assert(!t.set(t.COUNT,0));assert(t.channel("COMP_OUTLET")==t.HOT);assert(t.channel("bad")==-1);
  using G=HX711SampleGuard;G g;
  assert(g.accept(420000,100000,true)==G::ACCEPT);
  assert(g.accept(420001,200000,true)==G::ACCEPT);
  assert(g.accept(420002,201000,true)==G::TOO_FAST);
  assert(g.accept(-1,301000,true)==G::SENTINEL);
  assert(g.accept(0,401000,false)==G::NO_BUSY_EDGE);
  assert(g.accept(8388607,501000,true)==G::SENTINEL);
  assert(g.accept(-8388608,601000,true)==G::SENTINEL);
  g.reset();for(unsigned i=0;i<G::stuckCount-1;++i)assert(g.accept(420000,i*100000,true)==G::ACCEPT);
  assert(g.accept(420000,(G::stuckCount-1)*100000,true)==G::STUCK);
  assert(g.accept(420001,G::stuckCount*100000,true)==G::ACCEPT);
  g.reset();assert(g.accept(100,UINT32_MAX-5000,true)==G::ACCEPT);assert(g.accept(101,7500,true)==G::ACCEPT);
  std::puts("PASS: temperature offsets, bounds, invalid readings, HX cadence/ready/sentinel/stuck/wrap guards");
}
