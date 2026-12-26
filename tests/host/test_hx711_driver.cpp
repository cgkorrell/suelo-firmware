#include <cassert>
#include <cstdio>
#include "drivers/HX711Driver.h"
#include <Preferences.h>
using namespace suelo;
static void conversion(HX711Driver& h,int32_t raw,uint32_t delayUs=1000000,bool high=true,bool allow=true){clockUs+=delayUs;adcWord=uint32_t(raw)&0xffffff;ready=true;afterHigh=high;h.update(allow);}
int main(){
  HX711Driver h;h.begin(36,18,"AWG1");clockUs=400000;
  assert(h.tare());for(int i=0;i<8;++i)conversion(h,157959+i);assert(!h.busy());
  assert(h.calibrate(100));for(int i=0;i<8;++i)conversion(h,166152+i);assert(h.calibrated()&&h.grams.health.valid);auto saved=calBytes;
  conversion(h,420395);assert(h.raw==420395&&h.grams.health.valid);
  auto good=h.health.ok;auto bad=h.health.fail;auto resetCount=resets;
  conversion(h,420999,1000);assert(h.raw==420395&&h.health.ok==good&&h.health.fail==bad&&resets==resetCount);
  for(int i=0;i<100;++i)h.update(true);
  assert(h.raw==420395&&h.health.ok==good&&h.health.fail==bad);
  conversion(h,420396);assert(h.raw==420396&&h.health.ok==good+1);
  conversion(h,-1);assert(!h.health.valid&&!h.grams.health.valid&&isnan(h.grams.value));assert(calBytes==saved);
  clockUs+=400000;for(int i=0;i<3;++i){conversion(h,420396+i);}assert(h.health.valid&&h.grams.health.valid);
  conversion(h,420400,1000000,false);assert(!h.health.valid);unsigned fails=h.health.fail;
  for(int i=0;i<100;++i){h.update(true);}assert(h.health.fail<=fails+1); // tight loop cannot inflate valid conversions or failure counter
  clockUs+=2200000;conversion(h,-1);assert(resets>0&&!h.health.valid);assert(calBytes==saved);
  clockUs+=400000;for(int i=0;i<3;++i)conversion(h,420500+i);assert(h.health.valid&&h.calibrated());
  clockUs+=2100000;ready=false;h.update(true);assert(!h.health.valid&&!h.grams.health.valid);assert(calBytes==saved);
  // Calibration survives a new driver instance.
  HX711Driver reboot;reboot.begin(36,18,"AWG1");assert(reboot.calibrated());
  std::puts("PASS: 1 Hz HX read, early ready ignored, tare/calibration, invalid word, ready stuck, retry, recovery, timeout, persistence");
}
