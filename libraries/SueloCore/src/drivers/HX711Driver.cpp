#include "HX711Driver.h"
#include <Preferences.h>
#include <cstring>
namespace {
struct Calibration { uint32_t magic; int32_t dat,clk; uint32_t zeroed; double zero,scale; };
constexpr uint32_t MAGIC=0x48583101;
bool valid(const Calibration& c,int dat,int clk){return c.magic==MAGIC&&c.dat==dat&&c.clk==clk&&c.zeroed<=1&&isfinite(c.zero)&&fabs(c.zero)<=8388608.0&&isfinite(c.scale)&&(c.zeroed||c.scale==0);}
}
namespace suelo {
void HX711Driver::begin(int dat,int clk,const char* device){
  dataPin=dat;clockPin=clk;last=resetAt=millis();
  if(dat<0||clk<0)return;
  pinMode(clockPin,OUTPUT);digitalWrite(clockPin,LOW);pinMode(dataPin,INPUT);
  if(!device||strlen(device)>11)return;
  snprintf(ns,sizeof ns,"hx_%s",device);Preferences p;Calibration c{};
  if(p.begin(ns,true)){
    if(p.getBytesLength("cal")==sizeof c&&p.getBytes("cal",&c,sizeof c)==sizeof c&&valid(c,dat,clk)){
      zero=c.zero;scale=c.scale;zeroed=c.zeroed;saved=true;
    }p.end();
  }
}
bool HX711Driver::persist(double z,double s,bool v){
  Calibration c{};c.magic=MAGIC;c.dat=dataPin;c.clk=clockPin;c.zeroed=v;c.zero=z;c.scale=s;
  if(!ns[0]||!valid(c,dataPin,clockPin))return false;
  Preferences p;if(!p.begin(ns,false))return false;
  bool ok=p.putBytes("cal",&c,sizeof c)==sizeof c;p.end();return ok;
}
bool HX711Driver::tare(){if(job)return false;job=1;n=0;sum=0;started=millis();return true;}
bool HX711Driver::calibrate(float mass){if(job||!zeroed||!isfinite(mass)||mass<=0)return false;job=2;n=0;sum=0;known=mass;started=millis();return true;}
bool HX711Driver::clear(){if(job||!persist(0,0,false))return false;zero=scale=0;zeroed=false;saved=true;grams.invalidate();return true;}
void HX711Driver::printStatus() const {
  Serial.printf("HX calibrated=%d zeroed=%d saved=%d zero=%.6f scale_counts_per_g=%.9f job=%u\n",calibrated(),zeroed,saved,zero,scale,unsigned(job));
  Serial.printf("HX_HEALTH valid=%d fault=%d settling=%d rejected=%lu fast=%lu stuck=%lu no_busy_edge=%lu timeouts=%lu recovery_attempts=%lu recovered=%lu\n",health.valid,faulted,settling,(unsigned long)rejected,(unsigned long)fastReads,(unsigned long)stuckReads,(unsigned long)noEdge,(unsigned long)timeouts,(unsigned long)recoveries,(unsigned long)recovered);
}
// Bounded 25-pulse transaction, channel A gain 128. No library wait_ready loop.
// Mask interrupts during the short clock sequence to prevent accidental power-down.
bool HX711Driver::readReady(int32_t& value,bool& busyAfter){
  portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
  portENTER_CRITICAL(&mux);
  if(digitalRead(dataPin)!=LOW){portEXIT_CRITICAL(&mux);return false;}
  uint32_t bits=0;
  for(unsigned i=0;i<24;++i){digitalWrite(clockPin,HIGH);delayMicroseconds(1);bits=(bits<<1)|unsigned(digitalRead(dataPin)==HIGH);digitalWrite(clockPin,LOW);delayMicroseconds(1);}
  digitalWrite(clockPin,HIGH);delayMicroseconds(1);digitalWrite(clockPin,LOW);delayMicroseconds(1);
  busyAfter=digitalRead(dataPin)==HIGH;
  portEXIT_CRITICAL(&mux);
  value=int32_t(bits&0x800000u?bits|0xff000000u:bits);return true;
}
void HX711Driver::recover(uint32_t now){
  // HX711 power-down/reset pulse; fixed and bounded, no blocking conversion wait.
  digitalWrite(clockPin,HIGH);delayMicroseconds(80);digitalWrite(clockPin,LOW);
  guard.reset();haveRead=false;earlyReported=false;settling=true;resetAt=last=now;++recoveries;
}
void HX711Driver::reject(uint32_t now,const char* reason){
  ++rejected;health.mark(false);grams.invalidate();goodRun=0;
  if(job){job=0;Serial.println("HX job cancelled: invalid conversion; previous calibration retained");}
  if(!faulted)Serial.printf("HX_FAULT reason=%s; weight unavailable\n",reason);
  faulted=true;
  if(now-resetAt>=2000)recover(now);
}
void HX711Driver::update(bool allowSave){
  uint32_t now=millis();
  if(job&&now-started>30000){job=0;Serial.println("HX job timeout; previous calibration retained");}
  if(job&&!allowSave){job=0;Serial.println("HX job cancelled: standby required; previous calibration retained");}
  if(dataPin<0||clockPin<0)return;
  if(settling){if(now-resetAt<400)return;settling=false;}
  if(digitalRead(dataPin)!=LOW){if(now-last>=2000){++timeouts;last=now;reject(now,"ready timeout");}return;}
  uint32_t us=micros();
  // Avoid hammering a floating/stuck-ready input. Still record an early ready
  // assertion as invalid; 10 ms is below the 80 SPS nominal 12.5 ms period.
  if(haveRead&&uint32_t(us-lastReadUs)<HX711SampleGuard::minPeriodUs){if(!earlyReported){earlyReported=true;++fastReads;reject(now,"ready too soon");}return;}
  int32_t sample;bool busyAfter=false;
  if(!readReady(sample,busyAfter))return;
  haveRead=true;earlyReported=false;lastReadUs=us;last=now;
  auto result=guard.accept(sample,us,busyAfter);
  if(result!=HX711SampleGuard::ACCEPT){
    if(result==HX711SampleGuard::NO_BUSY_EDGE)++noEdge;
    if(result==HX711SampleGuard::TOO_FAST)++fastReads;
    if(result==HX711SampleGuard::STUCK)++stuckReads;
    reject(now,result==HX711SampleGuard::NO_BUSY_EDGE?"no busy edge":result==HX711SampleGuard::STUCK?"stuck code":result==HX711SampleGuard::TOO_FAST?"sample rate":"sentinel/rail");return;
  }
  if(faulted){if(++goodRun<3)return;faulted=false;goodRun=0;++recovered;Serial.println("HX_RECOVERED; calibration retained");}
  raw=sample;health.mark(true);
  if(job){sum+=raw;if(++n==8){double avg=sum/8.;double z=job==1?avg:zero;double s=job==1?scale:(avg-zero)/known;
    if(job==2&&(fabs(avg-zero)<=1||!isfinite(s)||s==0))Serial.println("HX calibration rejected: insufficient signal; previous calibration retained");
    else if(persist(z,s,true)){zero=z;scale=s;zeroed=true;saved=true;Serial.println("HX calibration/tare SAVED to NVS");}
    else Serial.println("HX NVS write failed; previous calibration retained");
    job=0;}}
  if(calibrated())grams.set(float((raw-zero)/scale));else{grams.value=NAN;grams.health.valid=false;}
}
}
