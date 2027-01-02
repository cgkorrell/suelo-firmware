#include "../../apps/PMON/PmonSoc.h"
#include <cassert>
#include <cstdio>
int main(){
  ep48100::Analog a{},b{};
  a.valid=b.valid=true;a.cellCount=b.cellCount=16;
  a.fullCentiAh=9640;a.remainingCentiAh=9997;
  b.fullCentiAh=10000;b.remainingCentiAh=5000;
  auto s=pmon::estimate(a,true,b,false);
  assert(s.peers==1&&s.soc==100.0f&&s.capped);
  assert(a.remainingCentiAh==9997);
  a.remainingCentiAh=4820;s=pmon::estimate(a,true,b,false);
  assert(s.peers==1&&s.soc==50.0f&&!s.capped);
  s=pmon::estimate(a,true,b,true);
  assert(s.peers==2&&s.soc==50.0f);
  b.remainingCentiAh=10000;s=pmon::estimate(a,true,b,true);
  assert(s.peers==2&&fabsf(s.soc-100.0f*14820/19640)<0.001f);
  s=pmon::estimate(a,false,b,true);assert(s.peers==1&&s.soc==100.0f);
  s=pmon::estimate(a,false,b,false);assert(s.peers==0&&isnan(s.soc));
  a.remainingCentiAh=12000;s=pmon::estimate(a,true,b,false);
  assert(s.peers==0&&isnan(s.soc));
  a.remainingCentiAh=0;s=pmon::estimate(a,true,b,false);
  assert(s.peers==1&&s.soc==0.0f);
  a.cellCount=15;s=pmon::estimate(a,true,b,false);assert(!s.peers);
  puts("PASS PMON SOC: single, dual weighted, capped, stale and invalid");
}
