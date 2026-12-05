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
  hx.begin(dat,clk);last=millis();dataPin=dat;clockPin=clk;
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
void HX711Driver::printStatus() const {Serial.printf("HX calibrated=%d zeroed=%d saved=%d zero=%.6f scale_counts_per_g=%.9f job=%u\n",calibrated(),zeroed,saved,zero,scale,unsigned(job));}
void HX711Driver::update(bool allowSave){
  uint32_t now=millis();
  if(job&&now-started>30000){job=0;Serial.println("HX job timeout; previous calibration retained");}
  if(job&&!allowSave){job=0;Serial.println("HX job cancelled: standby required; previous calibration retained");}
  if(!hx.is_ready()){if(now-last>=2000){health.mark(false);if(calibrated())grams.invalidate();else{grams.value=NAN;grams.health.valid=false;}last=now;}return;}
  raw=hx.read();last=now;health.mark(true);
  if(job){sum+=raw;if(++n==8){double avg=sum/8.;double z=job==1?avg:zero;double s=job==1?scale:(avg-zero)/known;
    if(job==2&&(fabs(avg-zero)<=1||!isfinite(s)||s==0))Serial.println("HX calibration rejected: insufficient signal; previous calibration retained");
    else if(persist(z,s,true)){zero=z;scale=s;zeroed=true;saved=true;Serial.println("HX calibration/tare SAVED to NVS");}
    else Serial.println("HX NVS write failed; previous calibration retained");
    job=0;}}
  if(calibrated())grams.set(float((raw-zero)/scale));else{grams.value=NAN;grams.health.valid=false;}
}
}
