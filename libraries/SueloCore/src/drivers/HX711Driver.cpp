#include "HX711Driver.h"
namespace suelo {
void HX711Driver::begin(int dat,int clk){hx.begin(dat,clk);last=millis();}
bool HX711Driver::tare(){if(job)return false;job=1;n=0;sum=0;started=millis();return true;}
bool HX711Driver::calibrate(float mass){if(job||!zeroed||!isfinite(mass)||mass<=0)return false;job=2;n=0;sum=0;known=mass;started=millis();return true;}
void HX711Driver::update(){uint32_t now=millis();if(job&&now-started>30000)job=0;if(!hx.is_ready()){if(now-last>=2000){health.mark(false);if(calibrated())grams.invalidate();else{grams.value=NAN;grams.health.valid=false;}last=now;}return;}raw=hx.read();last=now;health.mark(true);if(job){sum+=raw;if(++n==8){double avg=sum/8.;if(job==1){zero=avg;zeroed=true;}else if(fabs(avg-zero)>1)scale=(avg-zero)/known;else scale=0;job=0;}}if(calibrated())grams.set(float((raw-zero)/scale));else{grams.value=NAN;grams.health.valid=false;}}
}
