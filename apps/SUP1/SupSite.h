#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <esp_log.h>
#include <time.h>
#include <drivers/SHT31Driver.h>
#include <drivers/DS18B20Driver.h>
#include <drivers/FanDriver.h>
#include <drivers/SDCardDriver.h>
#include <services/HttpsTransport.h>
#include "SupHealth.h"
#include "SupSchedule.h"
namespace supsite {
constexpr int EARTH_PIN=4,FAN_PIN=21,SHT_SDA=16,SHT_SCL=17,SD_CS=22,SD_CLK=18,SD_MOSI=23,SD_MISO=19;
class Site {
 suelo::SensorRegistry registry;
 suelo::SHT31Driver plenum;
 suelo::DS18B20Driver earth;
 suelo::FanDriver fan;
 suelo::SDCardDriver sd;
 int mode=-1; // -1 disabled, 0/1/2 fixed request count, 3 automatic
 uint8_t plan=0,pending=0;unsigned desired=0;
 bool startSent=false,limitsSet=false,sim=false,sdEnabled=true,fanOK=false;
 uint32_t lastStart=0,lastLog=0;
 // Commissioning fallback for the single plenum SHT: two legal addresses and
 // the two orientations of its dedicated pins. Lock only after a CRC-valid sample.
 uint8_t shtCandidate=0;bool shtWire=false,shtLocked=false,shtReported=false;
 uint32_t shtAttempt=0;
 float minT=0,minRH=0,soc1=0,soc2=0,solar1=0,solar2=0,soc=NAN,solar=NAN,load=NAN;
 static float value(const suelo::Reading& r){return r.fresh(10000)?r.value:NAN;}
 static bool eligible(suphealth::Production p){return p==suphealth::Production::READY||p==suphealth::Production::ON||p==suphealth::Production::STANDBY;}
 static const char* state(const suphealth::Monitor& h,int ch){return !h.fresh(ch,millis())?"UNKNOWN":suphealth::productionName(h.t[ch].production);}
 bool duty(unsigned d){fanOK=fan.manualDuty(d);if(!fanOK){pinMode(FAN_PIN,OUTPUT);digitalWrite(FAN_PIN,LOW);}return fanOK;}
 void beginPlenum(){
  if(shtWire)Wire.end();
  const int sda=shtCandidate<2?SHT_SDA:SHT_SCL,scl=shtCandidate<2?SHT_SCL:SHT_SDA;
  const uint8_t addr=0x44+(shtCandidate&1);
  shtWire=Wire.begin(sda,scl,100000);Wire.setTimeOut(50);
  if(shtWire)plenum.begin(Wire,addr);
  shtAttempt=millis();
 }
 void servicePlenum(){
  if(shtWire)plenum.update();
  const bool valid=plenum.temperature.fresh(10000)&&plenum.humidity.fresh(10000);
  if(valid){
   if(!shtLocked){shtLocked=true;Serial.printf("SHT31 detected SDA=%d SCL=%d address=0x%02X\n",shtCandidate<2?SHT_SDA:SHT_SCL,shtCandidate<2?SHT_SCL:SHT_SDA,0x44+(shtCandidate&1));}
   else if(!shtReported)Serial.println("SHT31 recovered");
   shtReported=true;return;
  }
  if(shtLocked){if(shtReported){Serial.println("SHT31 unavailable; retrying configured sensor");shtReported=false;}return;}
  if(uint32_t(millis()-shtAttempt)<2500)return;
  shtCandidate=(shtCandidate+1)%4;
  if(shtCandidate==0&&!shtReported){Serial.println("SHT31 unavailable: neither address responded with valid readings on either pin orientation; retrying");shtReported=true;}
  beginPlenum();
 }
public:
 void begin(){
  fan.begin(FAN_PIN);duty(0);
  // ESP-IDF emits repeated per-transaction errors even with Arduino debug disabled.
  // Preserve explicit sensor health and recovery messages instead.
  esp_log_level_set("i2c.master",ESP_LOG_NONE);beginPlenum();
  registry.load("SUP1");earth.begin(EARTH_PIN,suelo::Bus::JFAN,registry);
  sd.begin(SD_CS,SD_CLK,SD_MOSI,SD_MISO);lastLog=millis()-55000;
 }
 void sensors(){servicePlenum();earth.update();}
 void fields(char* out,size_t cap,const suphealth::Monitor& h)const{
  snprintf(out,cap,"plenum_c=%.2f plenum_rh=%.2f earth_in_c=%.2f earth60_c=%.2f earth120_c=%.2f pressure_pa=NA fan_duty=%u fan_ok=%d sd_enabled=%d sd_ok=%d sd_ok_count=%lu sd_errors=%lu power_source=%s soc=%.1f solar_w=%.1f load_w=%.1f schedule=%d limits=%d desired=%u selected=%u pending=%u awg1=%s awg2=%s",
    value(plenum.temperature),value(plenum.humidity),value(earth.readings[3]),value(earth.readings[4]),value(earth.readings[5]),fanOK?fan.duty():0,fanOK,sdEnabled,sd.health.valid,(unsigned long)sd.health.ok,(unsigned long)sd.health.fail,sim?"SIM":"NONE",soc,solar,load,mode,limitsSet,desired,unsigned(plan),unsigned(pending),state(h,0),state(h,1));
 }
 void report(const suphealth::Monitor& h)const{char b[480];fields(b,sizeof b,h);Serial.println(b);}
 bool command(const String& s,bool remote,const suphealth::Monitor& h){
  if(s=="fan status"||s=="sensors status"||s=="schedule status"||s=="sd status"){report(h);return true;}
  if(s=="sensors inventory"){if(!remote)earth.printInventory(Serial);return true;}
  if(s.startsWith("fan duty ")){unsigned n;char extra;if(sscanf(s.c_str(),"fan duty %u %c",&n,&extra)==1&&(n==0||(n>=50&&n<=100)))Serial.println(duty(n)?"FAN OK":"FAN FAILED");else Serial.println("FAN_REJECT use 0 or 50..100");return true;}
  if(s=="sd on"||s=="sd off"){sdEnabled=s.endsWith("on");Serial.println(sdEnabled?"SD logging ON":"SD logging OFF");return true;}
  if(s=="schedule off"){mode=-1;desired=0;plan=pending=0;Serial.println("SCHEDULE disabled; AWGs left unchanged");return true;}
  if(s=="schedule 0"||s=="schedule 1"||s=="schedule 2"||s=="schedule auto"){
   if(s.endsWith("auto")&&!limitsSet){Serial.println("SCHEDULE_REJECT configure limits first");return true;}
   mode=s.endsWith("auto")?3:s.endsWith("0")?0:s.endsWith("1")?1:2;pending=3;Serial.println("SCHEDULE accepted; see status");return true;
  }
  if(s.startsWith("schedule limits ")){
   float t,r,a,b,c,d;char extra;
   if(sscanf(s.c_str(),"schedule limits %f %f %f %f %f %f %c",&t,&r,&a,&b,&c,&d,&extra)==6&&isfinite(t)&&isfinite(r)&&isfinite(a)&&isfinite(b)&&isfinite(c)&&isfinite(d)&&t>=-40&&t<=60&&r>=0&&r<=100&&a>=0&&b>=a&&b<=100&&c>=0&&d>=c&&d<=100000){minT=t;minRH=r;soc1=a;soc2=b;solar1=c;solar2=d;limitsSet=true;Serial.println("SCHEDULE limits set for this boot");}
   else Serial.println("SCHEDULE_REJECT limits MIN_C MIN_RH SOC1 SOC2 SOLAR1_W SOLAR2_W");
   return true;
  }
  if(s.startsWith("schedule sim ")){
   if(remote){Serial.println("SIM local USB only");return true;}
   if(s=="schedule sim off"){sim=false;soc=solar=load=NAN;return true;}
   float a,b,c;char extra;if(sscanf(s.c_str(),"schedule sim %f %f %f %c",&a,&b,&c,&extra)==3&&isfinite(a)&&isfinite(b)&&isfinite(c)&&a>=0&&a<=100&&b>=0&&c>=0&&b<=100000&&c<=100000){sim=true;soc=a;solar=b;load=c;Serial.println("SIM power inputs active for this boot");}
   else Serial.println("SIM_REJECT use schedule sim SOC SOLAR_W LOAD_W");return true;
  }
  return false;
 }
 void schedule(suphealth::Monitor& h){
  if(mode<0)return;
  uint32_t now=millis();
  desired=mode==3?demand(limitsSet&&sim&&plenum.temperature.fresh(10000)&&plenum.humidity.fresh(10000),plenum.temperature.value,plenum.humidity.value,soc,solar,minT,minRH,soc1,soc2,solar1,solar2):unsigned(mode);
  uint8_t available=0;for(int i=0;i<2;i++)if(h.fresh(i,now)&&eligible(h.t[i].production))available|=1u<<i;
  uint8_t next=select(desired,available,plan,h.t[0].operatingSeconds,h.t[1].operatingSeconds);
  pending|=plan^next;plan=next;
  // Stops first; starts separated by ten seconds. A sent request is not repeatedly asserted.
  for(int i=0;i<2;i++){uint8_t bit=1u<<i;if((pending&bit)&&!(plan&bit)&&h.request(i,false,now)){pending&=~bit;Serial.printf("SITE_REQUEST %s stop sent\n",suphealth::name(i));}}
  for(int i=0;i<2;i++){uint8_t bit=1u<<i;if((pending&bit)&&(plan&bit)&&startDue(startSent,now,lastStart)&&h.request(i,true,now)){pending&=~bit;startSent=true;lastStart=millis();Serial.printf("SITE_REQUEST %s start sent\n",suphealth::name(i));break;}}
 }
 void log(const suphealth::Monitor& h){
  uint32_t now=millis();if(!sdEnabled||uint32_t(now-lastLog)<60000||!suelo::HttpsTransport::tryAcquireStorage())return;
  lastLog=now;char row[600],b[480];fields(b,sizeof b,h);
  time_t epoch=time(nullptr);snprintf(row,sizeof row,"%lld uptime_s=%lu %s\n",(long long)(epoch>=1767225600?epoch:0),(unsigned long)(now/1000),b);
  if(!sd.append("/SUP1.log",row))Serial.println("SUP1 SD log failed; retry next interval");
  sd.end();suelo::HttpsTransport::release();
 }
};
}
