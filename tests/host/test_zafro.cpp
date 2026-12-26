#include <cassert>
#include <cstdio>
#include <array>
#include "drivers/ZAFRODriver.h"
using namespace suelo;
using Bytes=std::array<uint8_t,18>;
void edge(int level,unsigned advance){mockTime+=advance;mockRx=level;mockISR(mockArg);}
void inject(ZAFRODriver& d,Bytes b,bool good=true){
  uint8_t sum=0x5a;for(unsigned i=0;i<17;i++)sum+=b[i];b[17]=good?sum:uint8_t(sum^1);
  edge(LOW,13000);edge(HIGH,4446);edge(LOW,2223);
  for(auto byte:b)for(int bit=7;bit>=0;--bit){edge(HIGH,247);edge(LOW,(byte&(1u<<bit))?741:247);}
  edge(HIGH,247);edge(LOW,300);edge(HIGH,494);mockTime+=13000;d.update();
}
// Decode the actual emitted waveform, including frame checksum.
std::array<uint8_t,3> lastTx(){
  assert(txEdges.size()>=54);size_t off=txEdges.size()-54;
  assert(txEdges[off].level==LOW&&txEdges[off+1].time-txEdges[off].time==4446);
  assert(txEdges[off+2].time-txEdges[off+1].time==2223);
  std::array<uint8_t,3> b{};
  for(unsigned k=0;k<24;k++){size_t j=off+2+2*k;assert(txEdges[j+1].time-txEdges[j].time==247);auto high=txEdges[j+2].time-txEdges[j+1].time;assert(high==247||high==741);b[k/8]=(b[k/8]<<1)|(high==741);}
  assert(b[0]==0x30&&b[2]==uint8_t(0x8a+b[1]));return b;
}
void pair(ZAFRODriver& d){assert(d.pairPending());uint64_t start=txEdges[txEdges.size()-54].time;assert(mockTime<start+39500);mockTime=start+39500;d.update();assert(txEdges[txEdges.size()-54].time==start+39500);assert(lastTx()[1]==0);assert(!d.pairPending());}
int main(){
  ZAFRODriver d;d.begin(32,35);
  assert(!d.arm());assert(!d.setPower(true));
  mockTime+=300000;d.update();assert(lastTx()[1]==0);
  Bytes b{};b[0]=0x90;b[4]=0x24;b[5]=0x40;b[7]=0x10;b[8]=0x21;b[11]=50;b[12]=65;
  inject(d,b,false);assert(!d.isOnline());
  inject(d,b);assert(d.isOnline());assert(!d.getStatus().powerOn);assert(d.arm());
  assert(d.setPower(true));d.update();assert(lastTx()[1]==0x69);pair(d);
  b[5]=0x82;b[6]=4;b[10]=0x40;inject(d,b);assert(d.getStatus().relayReported);assert(!d.isBusy());
  assert(d.inhibitCompressor());d.update();assert(lastTx()[1]==0x6c);pair(d);
  b[6]=0;b[10]=0x80;inject(d,b);assert(d.getStatus().inhibited&&!d.getStatus().relayReported);assert(!d.isBusy());
  assert(d.releaseCompressor());d.update();assert(lastTx()[1]==0x6d);pair(d);
  b[6]=2;b[10]=0x40;inject(d,b);assert(d.getStatus().permission&&d.getStatus().lockout&&!d.getStatus().relayReported);assert(!d.isBusy());
  assert(d.setFanSpeed(1));d.update();assert(lastTx()[1]==0x67);pair(d);b[4]=0x22;b[8]=0x22;inject(d,b);assert(d.getStatus().fanSpeed==1&&!d.isBusy());
  assert(d.setMode(2));d.update();assert(lastTx()[1]==0x68);pair(d);b[7]=2;inject(d,b);assert(d.getStatus().mode==2&&!d.isBusy());
  assert(d.requestStandby());d.update();assert(lastTx()[1]==0x69);pair(d);b[5]=0x40;inject(d,b);assert(!d.getStatus().powerOn&&!d.isBusy());
  // All five native command types share the same bounded per-step retry path.
  // A fresh unchanged response is necessary before reissuing a cyclic command.
  auto retry=[&](uint8_t cmd){assert(lastTx()[1]==cmd);pair(d);mockTime+=3500000;inject(d,b);assert(d.isArmed()&&d.isBusy()&&lastTx()[1]==cmd);pair(d);};
  assert(d.setPower(true));d.update();retry(0x69);b[5]=0x82;b[6]=4;b[10]=0x40;inject(d,b);assert(!d.isBusy());
  assert(d.inhibitCompressor());d.update();retry(0x6c);b[6]=0;b[10]=0xe0;inject(d,b);assert(!d.isBusy());
  assert(d.releaseCompressor());d.update();retry(0x6d);b[6]=4;b[10]=0x60;inject(d,b);assert(!d.isBusy());
  assert(d.setFanSpeed(2));d.update();retry(0x67);b[4]=0x21;b[8]=0x24;inject(d,b);assert(!d.isBusy());
  assert(d.setMode(4));d.update();retry(0x68);b[7]=4;inject(d,b);assert(!d.isBusy());
  assert(d.counters().retries==5&&d.counters().recovered==5);
  // Three retries, then terminal failure, despite fresh unchanged status.
  assert(d.setFanSpeed(0));d.update();for(int j=0;j<3;++j){assert(lastTx()[1]==0x67);pair(d);mockTime+=3500000;inject(d,b);assert(d.isArmed()&&d.isBusy());}
  pair(d);mockTime+=3500000;inject(d,b);assert(!d.isArmed()&&!d.isBusy());assert(d.counters().retries==8&&d.counters().exhausted==1);
  // A protection request preempts a fan goal, not the paired heartbeat.
  assert(d.arm());assert(d.setFanSpeed(0));d.update();assert(!d.prioritizeInhibit());pair(d);assert(d.prioritizeInhibit());d.update();assert(lastTx()[1]==0x6c);pair(d);b[6]=0;b[10]=0xe0;inject(d,b);assert(!d.isBusy());
  // No blind retry after a missing ACK without post-command status.
  assert(d.setPower(false));d.update();assert(lastTx()[1]==0x69);pair(d);size_t n=txEdges.size();mockTime+=3501000;d.update();assert(!d.isArmed());assert(txEdges.size()==n);assert(!d.isBusy());
  // Stale detection and recovery; no automatic re-arm.
  mockTime+=3000000;d.update();assert(!d.isOnline());inject(d,b);assert(d.isOnline()&&!d.isArmed());
  // Explicit communication-loss fallback sends no further heartbeat and cannot re-arm.
  d.muteForFault();assert(d.txMuted());size_t mutedCount=txEdges.size();mockTime+=8000000;d.update();assert(txEdges.size()==mutedCount);inject(d,b);assert(d.isOnline()&&!d.arm());assert(txEdges.size()==mutedCount);
  // Explicit AUTO recovery is different from ordinary arm. It requires fresh
  // known status and prioritizes inhibit before sending any periodic heartbeat.
  b[5]=0x82;b[6]=4;b[10]=0x40;inject(d,b);
  assert(d.txMuted()&&!d.arm());assert(d.rearmForRecovery()&&!d.txMuted()&&d.isArmed());
  d.update();assert(lastTx()[1]==0x6c);pair(d);b[6]=0;b[10]=0xe0;inject(d,b);assert(!d.isBusy()&&d.getStatus().inhibited&&!d.getStatus().relayReported);
  std::puts("PASS: waveform, all command retries, three-retry exhaustion, priority inhibit, no blind toggles, stale/recovery");
}
