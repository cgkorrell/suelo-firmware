// Standalone passive ZAFRO monitor, 0.1.1. NEVER drives either signal.
// Classic ESP32: GPIO34 observes AWG TX; GPIO35 observes AWG RX.
#include <Arduino.h>
#include <esp_timer.h>
#include <math.h>
#include <stdint.h>

struct Frame; // Arduino's generated prototypes reference Frame before its definition.

constexpr int txTap=34, rxTap=35;
constexpr uint32_t gapUs=12000;
constexpr unsigned capacity=8192, frameMax=512;
struct Event {uint32_t t; uint8_t ch,level;};
static volatile Event queue[capacity];
static volatile unsigned wr=0,rd=0;
static volatile uint32_t lost=0;
static volatile uint32_t edgeCount[2]={0,0};
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static void IRAM_ATTR __attribute__((noinline)) capture(uint8_t ch,int pin){
  const uint32_t t=(uint32_t)esp_timer_get_time();
  const uint8_t level=digitalRead(pin);
  portENTER_CRITICAL_ISR(&mux);
  ++edgeCount[ch];
  const unsigned next=(wr+1)%capacity;
  if(next==rd)++lost;
  else {queue[wr].t=t;queue[wr].ch=ch;queue[wr].level=level;wr=next;}
  portEXIT_CRITICAL_ISR(&mux);
}
static void IRAM_ATTR __attribute__((noinline)) txEdge(){capture(0,txTap);}
static void IRAM_ATTR __attribute__((noinline)) rxEdge(){capture(1,rxTap);}
// Empty timestamp is taken while checking the queue, not after a possibly
// lengthy serial print. This avoids spuriously ending an in-flight frame.
static bool take(Event &e,uint64_t &emptyAt,uint32_t &drops){
  portENTER_CRITICAL(&mux);
  drops=lost;
  const bool available=rd!=wr;
  if(available){e.t=queue[rd].t;e.ch=queue[rd].ch;e.level=queue[rd].level;rd=(rd+1)%capacity;}
  else emptyAt=(uint64_t)esp_timer_get_time();
  portEXIT_CRITICAL(&mux);
  return available;
}
struct Frame {
  Event edge[frameMax];unsigned n=0;bool overflow=false;
  uint64_t start=0,end=0,previousEnd=0,previousGood=0;
  uint64_t maxGoodGap=0;
  uint32_t good=0,bad=0;
};
static Frame frames[2];
static uint64_t heartbeatAt=0,maxHeartbeat=0;
static uint32_t heartbeats=0;
static uint8_t lastPower=0xff;
static bool nearPulse(float a,float b,float tolerance){return fabsf(a-b)<tolerance;}
static uint32_t width(const Frame &f,unsigned n){return f.edge[n+1].t-f.edge[n].t;}
// Use the operational driver's strict checks, but do not send or accept commands.
static const char *decode(const Frame &f,unsigned ch,uint8_t *b,float &unit){
  const unsigned bytes=ch?18:3,bits=bytes*8,base=bits*2+4;
  if(f.overflow)return "overflow";
  if(f.n!=base&&f.n!=base+2)return "edge_count";
  if(f.edge[0].level!=0||f.edge[1].level!=1||f.edge[2].level!=0)return "header_level";
  unit=width(f,0)/18.0f;
  if(unit<230||unit>280||!nearPulse(width(f,1)/unit,9,1.5f))return "header_width";
  for(unsigned k=0;k<bits;k++){
    const unsigned j=2+2*k;
    if(f.edge[j].level!=0||f.edge[j+1].level!=1||f.edge[j+2].level!=0)return "data_level";
    const float a=width(f,j)/unit,c=width(f,j+1)/unit;
    const bool z=nearPulse(c,1,.55f),o=nearPulse(c,3,.75f);
    if(!nearPulse(a,1,.55f)||(!z&&!o))return "data_width";
    b[k/8]=(b[k/8]<<1)|o;
  }
  const unsigned j=base-2;
  if(f.edge[j].level!=0||f.edge[j+1].level!=1||!nearPulse(width(f,j)/unit,1,.55f))return "trailer";
  if(f.n==base+2&&(f.edge[base].level!=0||f.edge[base+1].level!=1||!nearPulse(width(f,base)/unit,2,.8f)))return "trailer";
  uint8_t sum=0x5a;
  for(unsigned k=0;k<bytes-1;k++)sum+=b[k];
  if(b[0]!=(ch?0x90:0x30))return "prefix";
  if(sum!=b[bytes-1])return "checksum";
  return nullptr;
}
static void finish(unsigned ch){
  Frame &f=frames[ch];if(!f.n)return;
  uint8_t b[18]={};float unit=0;
  const char *why=decode(f,ch,b,unit);
  const uint64_t gap=f.previousEnd?f.start-f.previousEnd:0;
  const uint64_t goodGap=f.previousGood?f.start-f.previousGood:0;
  uint32_t longest=0;
  for(unsigned i=0;i+1<f.n;i++)if(width(f,i)>longest)longest=width(f,i);
  Serial.printf("%s start_us=%llu end_us=%llu prev_gap_us=%llu edges=%u max_pulse_us=%lu ",
    ch?"RX":"TX",(unsigned long long)f.start,(unsigned long long)f.end,(unsigned long long)gap,f.n,(unsigned long)longest);
  if(why){++f.bad;Serial.printf("BAD reason=%s",why);}
  else {
    ++f.good;
    if(goodGap>f.maxGoodGap)f.maxGoodGap=goodGap;
    f.previousGood=f.start;
    Serial.printf("OK unit_us=%.1f good_gap_us=%llu bytes=",unit,(unsigned long long)goodGap);
    for(unsigned i=0;i<(ch?18u:3u);i++)Serial.printf("%02X%s",b[i],i+1==(ch?18u:3u)?"":":");
    if(ch){
      Serial.printf(" power=%02X B07=%02X B11=%02X",b[5],b[6],b[10]);
      if(b[5]!=lastPower){Serial.printf(" POWER_CHANGE=%02X->%02X",lastPower,b[5]);lastPower=b[5];}
    }else if(b[1]==0){
      const uint64_t hbGap=heartbeatAt?f.start-heartbeatAt:0;
      if(hbGap>maxHeartbeat)maxHeartbeat=hbGap;
      heartbeatAt=f.start;++heartbeats;
      Serial.printf(" HEARTBEAT interval_us=%llu",(unsigned long long)hbGap);
    }
  }
  Serial.println();
  // Always preserve complete TX timing and all rejected RX timing.
  // A duration describes the level at the preceding edge, in microseconds.
  if(!ch||why){
    Serial.printf("PULSES %s start_us=%llu first_level=%u ",ch?"RX":"TX",(unsigned long long)f.start,f.edge[0].level);
    for(unsigned i=0;i+1<f.n;i++)Serial.printf("%s%c%lu",i?",":"",f.edge[i].level?'H':'L',(unsigned long)width(f,i));
    Serial.println();
  }
  f.previousEnd=f.end;f.n=0;f.overflow=false;
}
static void add(const Event &e){
  Frame &f=frames[e.ch];
  // Recover full 64-bit uptime from the recent 32-bit edge timestamp.
  const uint64_t now=(uint64_t)esp_timer_get_time();
  const uint64_t t=now-(uint32_t)((uint32_t)now-e.t);
  if(f.n&&t-f.end>gapUs)finish(e.ch);
  if(!f.n){if(e.level!=0)return;f.start=t;}
  f.end=t;
  if(f.n<frameMax)f.edge[f.n++]=e;else f.overflow=true;
}
void setup(){
  pinMode(txTap,INPUT);pinMode(rxTap,INPUT);
  Serial.begin(115200);
  Serial.println("ZAFRO PASSIVE MONITOR 0.1.1 TXtap=GPIO34 RXtap=GPIO35 baud=115200 no outputs");
  attachInterrupt(digitalPinToInterrupt(txTap),txEdge,CHANGE);
  attachInterrupt(digitalPinToInterrupt(rxTap),rxEdge,CHANGE);
}
void loop(){
  static uint32_t seenLost=0,lastReport=0;
  Event e;uint64_t emptyAt=0;uint32_t drops=0;
  bool have;
  do{
    have=take(e,emptyAt,drops);
    if(drops!=seenLost){
      Serial.printf("MONITOR_CAPTURE_LOSS total=%lu; discard partial frames\n",(unsigned long)drops);
      seenLost=drops;
      for(auto &f:frames){f.n=0;f.overflow=false;f.previousEnd=0;}
    }
    if(have)add(e);
  }while(have);
  for(unsigned i=0;i<2;i++)if(frames[i].n&&emptyAt>=frames[i].end&&emptyAt-frames[i].end>gapUs)finish(i);
  if(millis()-lastReport>=(millis()<60000?5000u:60000u)){
    lastReport=millis();
    uint32_t txEdges,rxEdges;
    portENTER_CRITICAL(&mux);
    txEdges=edgeCount[0];rxEdges=edgeCount[1];
    portEXIT_CRITICAL(&mux);
    Serial.printf("INPUTS TX_edges=%lu RX_edges=%lu TX_level=%d RX_level=%d\n",
      (unsigned long)txEdges,(unsigned long)rxEdges,digitalRead(txTap),digitalRead(rxTap));
    Serial.printf("SUMMARY uptime_ms=%lu TX_good=%lu TX_bad=%lu RX_good=%lu RX_bad=%lu monitor_lost=%lu heartbeats=%lu max_hb_gap_us=%llu max_rx_good_gap_us=%llu\n",
      (unsigned long)millis(),(unsigned long)frames[0].good,(unsigned long)frames[0].bad,(unsigned long)frames[1].good,(unsigned long)frames[1].bad,(unsigned long)seenLost,(unsigned long)heartbeats,(unsigned long long)maxHeartbeat,(unsigned long long)frames[1].maxGoodGap);
  }
  delay(1);
}
