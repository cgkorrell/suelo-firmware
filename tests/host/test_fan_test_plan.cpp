#include "controllers/FanTestPlan.h"
#include <cassert>
#include <cstdio>
using P=suelo::FanTestPlan;
int main(){unsigned counts[3]={};uint32_t seed=1;int actual=0;
  for(unsigned slot=0;slot<P::count;++slot){assert(P::due(slot*60000,slot));if(slot)assert(!P::due(slot*60000-1,slot));auto stage=P::stage(slot);++counts[stage];int target=P::target(slot,actual,seed);assert(target>=0&&target<=2&&target!=actual);if(stage==0)assert(target==(actual+1)%3);if(stage==1)assert(target==(actual==2?0:2));actual=target;}
  assert(counts[0]==20&&counts[1]==20&&counts[2]==20);assert(!P::due(3600000,60));assert(!P::due(3600000,59));assert(P::target(60,1,seed)==-1);assert(P::target(0,-1,seed)==-1);std::puts("PASS fan test schedule: 60 targets, three 20-minute stages, always different speed");}
