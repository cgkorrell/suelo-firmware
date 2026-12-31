#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <esp_log.h>
#include <time.h>
#include <drivers/SHT31Driver.h>
#include <drivers/DS18B20Driver.h>
#include <drivers/FanDriver.h>
#include <Preferences.h>
#include <services/SdService.h>
#include <services/GoogleSheetsService.h>
#include <services/HttpsTransport.h>
#include "SupHealth.h"
#include <services/LanTelemetryProtocol.h>
#include "SupSchedule.h"
#include "SupPmon.h"
#include "SupShelly.h"
namespace supsite {
constexpr int EARTH_PIN=4,FAN_PIN=21,SHT_SDA=17,SHT_SCL=16,SD_CS=22,SD_CLK=18,SD_MOSI=23,SD_MISO=19;
class Site {
 suelo::SensorRegistry registry;
 suelo::SHT31Driver plenum;
 suelo::DS18B20Driver earth;
 suelo::FanDriver fan;
 suelo::SdService sd;
 suelo::GoogleSheetsService cloud;
 PmonFeed pmon;
 supshelly::Controller shelly;
 supshelly::Mode fanMode=supshelly::Mode::OFF;
 bool fanDemand=false,fanKnown=false,shellyLogging=false;
 static supshelly::Activity activity(const suphealth::Monitor& h,int i,uint32_t now){
  using P=suphealth::Production;using A=supshelly::Activity;
  if(!h.fresh(i,now))return A::UNKNOWN;
  auto p=h.t[i].production;
  if(p==P::STARTING||p==P::ON||p==P::STOPPING)return A::ACTIVE;
  return p==P::LEGACY||p==P::UNAVAILABLE?A::UNKNOWN:A::IDLE;
 }
 bool saveFanMode(supshelly::Mode next){Preferences p;if(!p.begin("sup1fan",false))return false;bool ok=p.putUChar("mode",uint8_t(next))==1;p.end();if(ok)fanMode=next;return ok;}
 void fanStatus(Print& out)const{out.printf("FAN mode=%s demand=%s PWM=%u logging=%d\n",supshelly::modeName(fanMode),fanKnown?(fanDemand?"ON":"OFF"):"UNKNOWN",fanOK?fan.duty():0,shellyLogging);shelly.status(out);}

 bool cloudReady=false,cloudWanted=false,cloudPaused=true;
 int mode=-1; // -1 disabled, 0/1/2 fixed request count, 3 automatic
 uint8_t plan=0,pending=0;unsigned desired=0;
 struct Await {bool active=false,start=false;uint8_t attempts=0;uint32_t first=0,response=0;};
 Await awaiting[2];
 uint32_t failures[2]={0,0};
 char lastFailure[24]="NONE",failedEvent[128]={};
 bool startSent=false,limitsSet=false,sim=false,sdEnabled=true,fanOK=false;
 uint32_t lastStart=0,lastLog=0;
 uint8_t awaitingMask()const{return uint8_t((awaiting[0].active?1:0)|(awaiting[1].active?2:0));}
 static bool acknowledged(bool start,suphealth::Production p){return start?(p==suphealth::Production::STARTING||p==suphealth::Production::ON):(p==suphealth::Production::STOPPING||p==suphealth::Production::READY||p==suphealth::Production::OFF);}
 void unconfirmed(int ch,const char* state){
  auto& w=awaiting[ch];++failures[ch];
  snprintf(lastFailure,sizeof lastFailure,"%s_%s",suphealth::name(ch),w.start?"START":"STOP");
  snprintf(failedEvent,sizeof failedEvent,"SITE_REQUEST_UNCONFIRMED target=%s action=%s attempts=%u state=%s",suphealth::name(ch),w.start?"start":"stop",unsigned(w.attempts),state);
  w=Await{};lastLog=millis()-60000; // Existing SUP1 SD log records the failure promptly.
 }
 bool shtValid=false,shtSeen=false;
 float minT=0,minRH=0,soc1=0,soc2=0,solar1=0,solar2=0,soc=NAN,solar=NAN,load=NAN;
 static float value(const suelo::Reading& r){return r.fresh(10000)?r.value:NAN;}
 static bool eligible(suphealth::Production p){return p==suphealth::Production::READY||p==suphealth::Production::ON||p==suphealth::Production::STANDBY||p==suphealth::Production::STARTING||p==suphealth::Production::STOPPING;}
 static const char* state(const suphealth::Monitor& h,int ch){return !h.fresh(ch,millis())?"UNKNOWN":suphealth::productionName(h.t[ch].production);}
 bool duty(unsigned d){fanOK=fan.manualDuty(d);if(!fanOK){pinMode(FAN_PIN,OUTPUT);digitalWrite(FAN_PIN,LOW);}return fanOK;}
 void servicePlenum(){
  plenum.update();
  bool valid=plenum.temperature.fresh(10000)&&plenum.humidity.fresh(10000);
  if(!shtSeen||valid!=shtValid){
   if(valid)Serial.printf("SHT31 %s SDA=%d SCL=%d address=0x44\n",shtSeen?"recovered":"detected",SHT_SDA,SHT_SCL);
   else Serial.println("SHT31 unavailable; retrying");
   shtSeen=true;shtValid=valid;
  }
 }
public:
 bool takeFailure(char* out,size_t cap){if(!failedEvent[0])return false;snprintf(out,cap,"%s",failedEvent);failedEvent[0]=0;return true;}
 void begin(const char* version,uint32_t build,bool (*online)(),bool (*clock)()){
  pmon.begin();fan.begin(FAN_PIN);duty(0);
  {Preferences p;if(p.begin("sup1fan",true)){uint8_t m=p.getUChar("mode",0);if(m<=2)fanMode=static_cast<supshelly::Mode>(m);shellyLogging=p.getBool("logging",false);p.end();}}
  if(!shelly.begin())Serial.println("SHELLY worker unavailable; site control unchanged");
  // ESP-IDF emits repeated per-transaction errors even with Arduino debug disabled.
  // Preserve explicit sensor health and recovery messages instead.
  esp_log_level_set("i2c.master",ESP_LOG_NONE);
  Wire.begin(SHT_SDA,SHT_SCL,100000);Wire.setTimeOut(50);plenum.begin(Wire,0x44);
  registry.load("SUP1");earth.begin(EARTH_PIN,suelo::Bus::JFAN,registry);
  const bool storage=sd.begin(SD_CS,SD_CLK,SD_MOSI,SD_MISO,true);
  cloudReady=cloud.begin("SUP1",sd,storage,version,build,online,clock);
  if(cloudReady){cloud.setStorageEnabled(sdEnabled);Preferences p;if(p.begin("sup1cloud",true)){cloudWanted=p.getBool("enabled",false);p.end();}}
  else Serial.println("SUP1 Sheets/journal worker unavailable; site control unchanged");
  lastLog=millis()-55000;
 }
 void pauseCloud(bool paused){if(!cloudReady||paused==cloudPaused)return;cloudPaused=paused;if(paused)cloud.disable();else if(cloudWanted)cloud.enable();}
 void serviceShelly(const suphealth::Monitor& h,bool control,Print& out){
  shelly.service(out);if(!control)return;uint32_t now=millis();
  auto a=activity(h,0,now),b=activity(h,1,now);using A=supshelly::Activity;
  // On AUTO boot with unknown AWGs, adopt actual relay state before making a decision.
  if(!fanKnown&&fanMode==supshelly::Mode::AUTO&&a!=A::ACTIVE&&b!=A::ACTIVE&&(a==A::UNKNOWN||b==A::UNKNOWN)){
   if(!shelly.reading(2).fresh(now))return;
   fanDemand=shelly.reading(2).output;
  }
  fanDemand=supshelly::demand(fanMode,a,b,fanDemand);fanKnown=true;shelly.fan(fanDemand,now);
 }
 bool plenumPending()const{return plenum.measurementPending();}
 void sensors(){servicePlenum();earth.update();pmon.service(millis());if(!sim){soc=pmon.soc;solar=pmon.solar;load=pmon.load;}}
 void fields(char* out,size_t cap,const suphealth::Monitor& h)const{
  snprintf(out,cap,"plenum_c=%.2f plenum_rh=%.2f earth_in_c=%.2f earth60_c=%.2f earth120_c=%.2f pressure_pa=NA fan_duty=%u fan_ok=%d sd_enabled=%d sd_ok=%d sd_ok_count=%lu sd_errors=%lu power_source=%s soc=%.1f solar_w=%.1f load_w=%.1f schedule=%d limits=%d desired=%u selected=%u pending=%u awaiting=%u cmd_fail_awg1=%lu cmd_fail_awg2=%lu last_cmd_fail=%s awg1=%s awg2=%s",
    value(plenum.temperature),value(plenum.humidity),value(earth.readings[3]),value(earth.readings[4]),value(earth.readings[5]),fanOK?fan.duty():0,fanOK,sdEnabled,sd.healthy(),(unsigned long)sd.successfulJobs(),(unsigned long)sd.failedJobs(),sim?"SIM":pmon.fresh(millis())?"PMON":"NONE",soc,solar,load,mode,limitsSet,desired,unsigned(plan),unsigned(pending),unsigned(awaitingMask()),(unsigned long)failures[0],(unsigned long)failures[1],lastFailure,state(h,0),state(h,1));
 }
 void telemetry(suelo::lanproto::Sample& s,const suphealth::Monitor& h)const{
  auto tenth=[](float v)->int32_t{return isfinite(v)?int32_t(lroundf(v*10)):suelo::lanproto::MISSING;};
  s.temp10=tenth(value(plenum.temperature));s.rh10=tenth(value(plenum.humidity));s.earthIn10=tenth(value(earth.readings[3]));s.earth60_10=tenth(value(earth.readings[4]));s.earth120_10=tenth(value(earth.readings[5]));s.fanDuty=fanOK?int32_t(fan.duty()):suelo::lanproto::MISSING;s.scheduleMode=mode;s.desiredAwgs=desired;
  if(h.fresh(0,millis())&&h.fresh(1,millis()))s.runningAwgs=int(h.t[0].production==suphealth::Production::ON)+int(h.t[1].production==suphealth::Production::ON);
 }
 static const char* reading(float v,char* text,size_t cap){
  if(!isfinite(v))return "N/A";
  snprintf(text,cap,"%.1f",double(v));return text;
 }
 void operational(Print& out,const suphealth::Monitor& h)const{
  const float t=value(plenum.temperature),rh=value(plenum.humidity);
  float dew=NAN;
  if(isfinite(t)&&isfinite(rh)&&rh>0&&rh<=100){
   const float gamma=logf(rh/100.0f)+17.62f*t/(243.12f+t);
   dew=243.12f*gamma/(17.62f-gamma);
  }
  char tBuf[20],rhBuf[20],dewBuf[20],inBuf[20],s60Buf[20],s120Buf[20],deltaBuf[20],socBuf[20],solarBuf[20],loadBuf[20];
  const float inlet=value(earth.readings[3]),outlet=value(earth.readings[5]);
  const char* scheduleMode=mode<0?"OFF":mode==3?"AUTO":"FIXED";
  const char* why=mode<0?"Disabled":mode==3&&!sim&&!pmon.fresh(millis())?"PMON unavailable":mode==3&&!limitsSet?"Limits unset":pending?"Waiting for AWG requests":awaitingMask()?"Awaiting AWG confirmation":"Requests sent";
  out.printf("PLENUM\nTemperature: %s C | RH: %s %% | Dew point: %s C\n",
       reading(t,tBuf,sizeof tBuf),reading(rh,rhBuf,sizeof rhBuf),reading(dew,dewBuf,sizeof dewBuf));
  out.printf("EARTH TUBES\nInlet: %s C | 60 ft: %s C | 120 ft: %s C | Delta (in - 120 ft): %s C\n",
       reading(inlet,inBuf,sizeof inBuf),reading(value(earth.readings[4]),s60Buf,sizeof s60Buf),reading(outlet,s120Buf,sizeof s120Buf),
       reading(isfinite(inlet)&&isfinite(outlet)?inlet-outlet:NAN,deltaBuf,sizeof deltaBuf));
  const auto& fr=shelly.reading(2);const uint32_t now=millis();
  out.printf("AIRFLOW\nEarth fan: %s | Mode: %s | Pressure: N/A\n",fr.fresh(now)?(fr.output?"ON":"OFF"):"UNAVAILABLE",supshelly::modeName(fanMode));
  if(fanOK)out.printf("Fan PWM duty: %u %%\n",fan.duty());
  out.printf("POWER\nSource: %s | SOC: %s %% | Solar: %s W | Load: %s W\n",
       sim?"SIMULATED":pmon.fresh(millis())?"PMON":"N/A (PMON unavailable)",reading(soc,socBuf,sizeof socBuf),
       reading(solar,solarBuf,sizeof solarBuf),reading(load,loadBuf,sizeof loadBuf));
  char p1[20],p2[20],p3[20],pt[20];
  out.printf("Equipment W: AWG1 %s | AWG2 %s | Fan %s | Total %s\n",reading(shelly.reading(0).fresh(now)?shelly.reading(0).watts:NAN,p1,sizeof p1),reading(shelly.reading(1).fresh(now)?shelly.reading(1).watts:NAN,p2,sizeof p2),reading(fr.fresh(now)?fr.watts:NAN,p3,sizeof p3),reading(shelly.totalPower(now),pt,sizeof pt));
  out.printf("SCHEDULING\nMode: %s | Desired: %u AWGs | Selected: %u | Pending requests: %u | Awaiting confirmation: %u\nReason: %s\n",
       scheduleMode,desired,unsigned(bool(plan&1)+bool(plan&2)),unsigned(bool(pending&1)+bool(pending&2)),unsigned(bool(awaitingMask()&1)+bool(awaitingMask()&2)),why);
  out.printf("AWG1: %s | AWG2: %s\n",state(h,0),state(h,1));
 }
 void diagnostics(Print& out){
  const auto sensor=[&](const char* label,const suelo::Reading& r){
    const uint32_t age=r.health.ok?uint32_t(millis()-r.health.lastGood):UINT32_MAX;
    out.printf("SENSOR %s valid=%d fresh=%d ok=%lu fail=%lu age_ms=%lu raw_value=%.3f\n",
      label,r.health.valid,r.fresh(10000),(unsigned long)r.health.ok,
      (unsigned long)r.health.fail,(unsigned long)age,double(r.value));
  };
  sensor("plenum_temperature",plenum.temperature);
  sensor("plenum_humidity",plenum.humidity);
  const char* roles[]={"earth_0","earth_1","earth_2","earth_in","earth_60ft","earth_120ft"};
  for(unsigned i=0;i<6;i++)sensor(roles[i],earth.readings[i]);
  out.printf("SITE_HW sht_sda=%d sht_scl=%d earth_pin=%d fan_pin=%d fan_initialized=%d fan_duty=%u\n",
    SHT_SDA,SHT_SCL,EARTH_PIN,FAN_PIN,fanOK,fanOK?fan.duty():0);
  out.printf("SITE_SD enabled=%d healthy=%d successes=%lu errors=%lu\n",
    sdEnabled,sd.healthy(),(unsigned long)sd.successfulJobs(),(unsigned long)sd.failedJobs());
  fanStatus(out);
  if(cloudReady){cloud.printStatus(out);cloud.printSyncStatus(out);}
  out.printf("SITE_SCHEDULE mode=%d limits_set=%d sim=%d min_c=%.2f min_rh=%.2f soc1=%.2f soc2=%.2f solar1_w=%.2f solar2_w=%.2f desired=%u plan_mask=%u pending_mask=%u awaiting_mask=%u cmd_fail_awg1=%lu cmd_fail_awg2=%lu last_cmd_fail=%s last_start_ms=%lu\n",
    mode,limitsSet,sim,double(minT),double(minRH),double(soc1),double(soc2),
    double(solar1),double(solar2),desired,unsigned(plan),unsigned(pending),unsigned(awaitingMask()),(unsigned long)failures[0],(unsigned long)failures[1],lastFailure,(unsigned long)lastStart);
 }
 void report(const suphealth::Monitor& h,Print& out=Serial)const{char b[480];fields(b,sizeof b,h);out.println(b);}
 bool command(const String& s,const suphealth::Monitor& h,Print& out=Serial){
  if(s=="pmon status"){pmon.status(out);return true;}
  if(s.startsWith("pmon peer ")){char ip[16],key[65],extra;bool ok=sscanf(s.c_str(),"pmon peer %15s %64s %c",ip,key,&extra)==2&&pmon.configure(ip,key);memset(key,0,sizeof key);out.println(ok?"PMON peer saved; key hidden":"PMON peer rejected");return true;}
  if(s=="sd status"){sd.status(sdEnabled,out);return true;}
  if(s=="fan status"||s=="shelly status"){fanStatus(out);return true;}
  if(s=="sensors status"||s=="schedule status"){report(h,out);return true;}
  if(s=="fan auto"||s=="fan on"||s=="fan off"){
   auto m=s=="fan auto"?supshelly::Mode::AUTO:s=="fan on"?supshelly::Mode::ON:supshelly::Mode::OFF;
   out.println(saveFanMode(m)?"FAN MODE SAVED; check fan status for relay confirmation":"FAN MODE STORAGE FAILED");return true;
  }
  if(s=="shelly awg1 on"||s=="shelly awg1 off"||s=="shelly awg2 on"||s=="shelly awg2 off"){
   unsigned i=s.startsWith("shelly awg1 ")?0:1;bool on=s.endsWith(" on");
   out.println(shelly.requestRelay(i,on)?"SHELLY REQUEST QUEUED; check shelly status":"SHELLY REQUEST REJECTED");return true;
  }
  if(s=="shelly logging on"||s=="shelly logging off"){
   Preferences p;bool on=s.endsWith(" on");bool ok=p.begin("sup1fan",false);if(ok){ok=p.putBool("logging",on)==1;p.end();}if(ok)shellyLogging=on;
   out.println(ok?(on?"SHELLY LOGGING ON; receiver v6 required":"SHELLY LOGGING OFF"):"SHELLY LOGGING STORAGE FAILED");return true;
  }
  if(s=="sensors inventory"){earth.printInventory(out);return true;}
  if(s.startsWith("fan duty ")){unsigned n;char extra;if(sscanf(s.c_str(),"fan duty %u %c",&n,&extra)==1&&(n==0||(n>=50&&n<=100)))out.println(duty(n)?"FAN OK":"FAN FAILED");else out.println("FAN_REJECT use 0 or 50..100");return true;}
  if(s=="sd on"||s=="sd off"){sdEnabled=s.endsWith("on");if(cloudReady)cloud.setStorageEnabled(sdEnabled);out.println(sdEnabled?"SD logging ON":"SD logging OFF");return true;}
  if(s.startsWith("sheets ")||s.startsWith("sync ")){
   if(!cloudReady){out.println("Sheets worker unavailable");return true;}
   if(s=="sheets status"){cloud.printStatus(out);cloud.printSyncStatus(out);return true;}
   if(s=="sync status"){cloud.printSyncStatus(out);return true;}
   if(s=="sync now"){out.println(!cloudPaused&&cloud.syncNow()?"SYNC replay requested":"SYNC unavailable; check configuration or OTA");return true;}
   if(s.startsWith("sheets url ")){out.println(cloud.stageUrl(s.c_str()+11)?"Sheets URL staged":"Sheets URL rejected");return true;}
   if(s.startsWith("sheets key ")){out.println(cloud.stageKey(s.c_str()+11)?"Sheets key staged":"Sheets key rejected");return true;}
   if(s=="sheets save"){out.println(!cloudWanted&&cloud.save()?"Sheets saved; reboot to apply":"Rejected: Sheets off, no active sync/upload, valid URL/key and NVS required");return true;}
   if(s=="sheets on"||s=="sheets off"){
    bool on=s.endsWith("on");if(on&&(cloudPaused||!cloud.enable())){out.println("Sheets not configured, paused or reboot required");return true;}
    if(!on)cloud.disable();cloudWanted=on;Preferences p;bool saved=p.begin("sup1cloud",false);if(saved){saved=p.putBool("enabled",on)==1;p.end();}
    out.println(on?(saved?"Sheets ON (persistent)":"Sheets ON (RAM only: NVS save failed)"):(saved?"Sheets OFF (persistent); SD logging continues":"Sheets OFF (RAM only: NVS save failed)"));return true;
   }
   out.println("Unknown Sheets/sync command");return true;
  }
  if(s=="schedule off"){mode=-1;desired=0;plan=pending=0;for(auto& w:awaiting)w=Await{};out.println("SCHEDULE disabled; AWGs left unchanged");return true;}
  if(s=="schedule 0"||s=="schedule 1"||s=="schedule 2"||s=="schedule auto"){
   if(s.endsWith("auto")&&!limitsSet){out.println("SCHEDULE_REJECT configure limits first");return true;}
   mode=s.endsWith("auto")?3:s.endsWith("0")?0:s.endsWith("1")?1:2;
   pending=mode==0?3:0;for(int i=0;i<2;i++)if(h.fresh(i,millis())&&eligible(h.t[i].production))pending|=uint8_t(1u<<i);
   for(auto& w:awaiting)w=Await{};out.println("SCHEDULE accepted; see status");return true;
  }
  if(s.startsWith("schedule limits ")){
   float t,r,a,b,c,d;char extra;
   if(sscanf(s.c_str(),"schedule limits %f %f %f %f %f %f %c",&t,&r,&a,&b,&c,&d,&extra)==6&&isfinite(t)&&isfinite(r)&&isfinite(a)&&isfinite(b)&&isfinite(c)&&isfinite(d)&&t>=-40&&t<=60&&r>=0&&r<=100&&a>=0&&b>=a&&b<=100&&c>=0&&d>=c&&d<=100000){minT=t;minRH=r;soc1=a;soc2=b;solar1=c;solar2=d;limitsSet=true;out.println("SCHEDULE limits set for this boot");}
   else out.println("SCHEDULE_REJECT limits MIN_C MIN_RH SOC1 SOC2 SOLAR1_W SOLAR2_W");
   return true;
  }
  if(s.startsWith("schedule sim ")){
   if(s=="schedule sim off"){sim=false;soc=solar=load=NAN;return true;}
   float a,b,c;char extra;if(sscanf(s.c_str(),"schedule sim %f %f %f %c",&a,&b,&c,&extra)==3&&isfinite(a)&&isfinite(b)&&isfinite(c)&&a>=0&&a<=100&&b>=0&&c>=0&&b<=100000&&c<=100000){sim=true;soc=a;solar=b;load=c;out.println("SIM power inputs active for this boot");}
   else out.println("SIM_REJECT use schedule sim SOC SOLAR_W LOAD_W");return true;
  }
  return false;
 }
 void schedule(suphealth::Monitor& h){
  if(mode<0)return;
  uint32_t now=millis();
  const unsigned previousDesired=desired;
  desired=mode==3?demand(limitsSet&&(sim||pmon.fresh(now))&&plenum.temperature.fresh(10000)&&plenum.humidity.fresh(10000),plenum.temperature.value,plenum.humidity.value,soc,solar,minT,minRH,soc1,soc2,solar1,solar2):unsigned(mode);
  uint8_t available=0;for(int i=0;i<2;i++)if(h.fresh(i,now)&&eligible(h.t[i].production))available|=1u<<i;
  uint8_t next=select(desired,available,plan,h.t[0].operatingSeconds,h.t[1].operatingSeconds);
  pending=updatePending(pending,plan,next,available,previousDesired,desired);plan=next;
  for(int i=0;i<2;i++)if(h.fresh(i,now)&&h.t[i].production==suphealth::Production::OFF&&!(plan&(1u<<i)))pending&=uint8_t(~(1u<<i));
  for(int i=0;i<2;i++){
   auto& w=awaiting[i];if(!w.active)continue;
   uint8_t bit=uint8_t(1u<<i);
   if(bool(plan&bit)!=w.start){
    if(!h.fresh(i,now)||h.t[i].production==suphealth::Production::UNAVAILABLE)unconfirmed(i,h.fresh(i,now)?suphealth::productionName(h.t[i].production):"UNKNOWN");
    else w=Await{}; // Changed scheduling decision cancels the old request.
    continue;
   }
   auto& target=h.t[i];
   if(h.fresh(i,now)&&target.accepted!=w.response&&acknowledged(w.start,target.production)){
    Serial.printf("SITE_ACK %s %s state=%s attempts=%u\n",suphealth::name(i),w.start?"start":"stop",suphealth::productionName(target.production),unsigned(w.attempts));
    w=Await{};continue;
   }
   if(commandAckTimedOut(now,w.first)){unconfirmed(i,h.fresh(i,now)?suphealth::productionName(target.production):"UNKNOWN");continue;}
   if((available&bit)&&commandRetryAllowed(w.attempts,now,w.first)&&h.request(i,w.start,now)){
    ++w.attempts;w.response=target.accepted;
    Serial.printf("SITE_REQUEST_RETRY %s %s attempt=%u\n",suphealth::name(i),w.start?"start":"stop",unsigned(w.attempts));
   }
  }
  // Stops before starts; one-time requests, ten-second stagger for separate AWGs.
  for(int i=0;i<2;i++){uint8_t bit=uint8_t(1u<<i);if((pending&bit)&&!(plan&bit)&&(available&bit)&&!awaiting[i].active&&h.request(i,false,now)){
    pending&=~bit;awaiting[i]={true,false,1,now,h.t[i].accepted};Serial.printf("SITE_REQUEST %s stop sent\n",suphealth::name(i));
  }}
  for(int i=0;i<2;i++){uint8_t bit=uint8_t(1u<<i);if((pending&bit)&&(plan&bit)&&!awaiting[i].active&&h.t[i].production!=suphealth::Production::STOPPING&&startDue(startSent,now,lastStart)&&h.request(i,true,now)){
    pending&=~bit;awaiting[i]={true,true,1,now,h.t[i].accepted};startSent=true;lastStart=now;Serial.printf("SITE_REQUEST %s start sent\n",suphealth::name(i));break;
  }}
 }
 void log(const suphealth::Monitor& h){
  const uint32_t now=millis();if(!cloudReady||!cloud.samplingEnabled()||uint32_t(now-lastLog)<60000)return;
  lastLog=now;suelo::CloudSample row{};for(float& v:row.values)v=NAN;
  auto& v=row.values;
  const float t=value(plenum.temperature),rh=value(plenum.humidity),inlet=value(earth.readings[3]),outlet=value(earth.readings[5]);
  v[0]=t;v[1]=rh;
  if(isfinite(t)&&isfinite(rh)&&rh>0&&rh<=100){const float gamma=logf(rh/100.0f)+17.62f*t/(243.12f+t);v[2]=243.12f*gamma/(17.62f-gamma);}
  v[3]=inlet;v[4]=value(earth.readings[4]);v[5]=outlet;
  if(isfinite(inlet)&&isfinite(outlet))v[6]=inlet-outlet;
  // Slot 7 differential pressure remains missing until hardware exists.
  if(fanOK)v[8]=fan.duty();
  for(int i=0;i<2;i++)if(h.fresh(i,now))v[9+i]=static_cast<unsigned>(h.t[i].production);
  v[11]=mode;v[12]=desired;v[13]=plan;
  if(sim||pmon.fresh(now)){v[14]=soc;v[15]=solar;v[16]=load;}
  v[17]=sim?1:pmon.fresh(now)?2:0;v[18]=failures[0];v[19]=failures[1];v[20]=pending;v[21]=awaitingMask();v[22]=fanOK?1:0;
  if(!cloud.enqueue(row))Serial.println("SUP1 telemetry sample not queued");
  if(shellyLogging){
   // Same 23-value journal envelope, tagged via SUP1 reserved system state.
   suelo::CloudSample power{};power.systemState=suelo::SUP1_EQUIPMENT_SAMPLE;
   for(float& x:power.values)x=NAN;
   for(unsigned i=0;i<3;i++){const auto& r=shelly.reading(i);if(!r.fresh(now))continue;unsigned j=i*5;power.values[j]=r.watts;power.values[j+1]=r.wh;power.values[j+2]=r.output?1:0;power.values[j+3]=r.voltage;power.values[j+4]=r.current;}
   power.values[15]=unsigned(fanMode);power.values[16]=shelly.totalPower(now);
   if(!cloud.enqueue(power))Serial.println("SUP1 equipment sample not queued");
  }
 }
};
}
