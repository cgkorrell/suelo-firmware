#include <cassert>
#include <cstdio>
#include "controllers/TemperatureOffsets.h"
#include "drivers/HX711SampleGuard.h"
using namespace suelo;
int main(){
  TemperatureOffsets t;assert(t.valid());assert(t.apply(t.EVAP,2)==2);assert(t.set(t.EVAP,.5));assert(t.apply(t.EVAP,-1)==-.5);assert(isnan(t.apply(t.EVAP,NAN)));assert(!t.set(t.HOT,5.01));assert(!t.set(t.HOT,NAN));assert(!t.set(t.COUNT,0));assert(t.channel("COMP_OUTLET")==t.HOT);assert(t.channel("bad")==-1);
  using G=HX711SampleGuard;G g;
  assert(g.accept(420000,true)==G::ACCEPT);
  assert(g.accept(420001,true)==G::ACCEPT);
  assert(g.accept(-1,true)==G::SENTINEL);
  assert(g.accept(0,false)==G::NO_BUSY_EDGE);
  assert(g.accept(8388607,true)==G::SENTINEL);
  assert(g.accept(-8388608,true)==G::SENTINEL);
  g.reset();for(unsigned i=0;i<G::stuckCount-1;++i)assert(g.accept(420000,true)==G::ACCEPT);
  assert(g.accept(420000,true)==G::STUCK);
  assert(g.accept(420001,true)==G::ACCEPT);
  std::puts("PASS: temperature offsets, bounds, invalid readings, HX ready/sentinel/stuck guards");
}
