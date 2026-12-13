#pragma once
#include <Wire.h>
#include <Preferences.h>
#include "../services/OtaInstaller.h"
#include "../services/AwgLanService.h"
#include "../services/AwgMqttService.h"
#include <new>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/SHT31Driver.h"
#include "../drivers/DS18B20Driver.h"
#include "../drivers/HX711Driver.h"
#include "../drivers/FanDriver.h"
#include "../drivers/ZAFRODriver.h"
#include "../config/SystemConfig.h"
#include "../services/ConnectivityService.h"
#include "../services/GoogleSheetsService.h"
#include "../services/HttpsTransport.h"
#include "../services/SdService.h"
#include "../services/OtaPollService.h"
#include "../config/OTAConfig.h"
#include "../services/ServiceLog.h"
#include "AutoAWGPolicy.h"
#include "TemperatureOffsets.h"
#include "RecoveryInhibit.h"
#include "FanTestPlan.h"
#include "SerialCommandBuffer.h"
namespace suelo {
struct AWGPins {int sda,scl,jtmp,jfan,hxDat,hxClk,fan,tip,sdCs,sdClk,sdMosi,sdMiso,zafTx,zafRx;};
// Supervised autonomous control; always boots in manual mode.
class BenchAWG {
public:
  void begin(const AWGPins& p,const char* id,const char* version=OTAConfig::VERSION,uint32_t build=OTAConfig::BUILD,bool enableLan=false,bool defaultSdOn=true){
    firmwareVersion=version;firmwareBuild=build;
    wirePins=p;snprintf(diagDevice,sizeof diagDevice,"%s",id);
    fan.begin(p.fan);
    if(!registry.load(id))Serial.println("Registry persistence unavailable");
    wireRetry=millis()-2000;
    tmp.begin(p.jtmp,Bus::JTMP,registry);
    if(p.jfan>=0)earth.begin(p.jfan,Bus::JFAN,registry);
    hx.begin(p.hxDat,p.hxClk,id);
    zaf.begin(p.zafTx,p.zafRx);
    if(!network.begin(id))Serial.println("Connectivity initialization failed");
    if(!HttpsTransport::begin())Serial.println("Shared HTTPS lease initialization failed");
    if(!sheets.begin(id,network,sd,p.sdCs>=0,firmwareVersion,firmwareBuild))Serial.println("Sheets initialization failed");
    ota.enable(false); // AWG is command-driven only.
    if(!ota.begin(id,network,firmwareVersion,firmwareBuild))Serial.println("OTA check worker initialization failed");
    installerReady=installer.begin(); restoreOta(id);
    restoreServicePreferences(defaultSdOn);restoreAWGConfig();restoreTemperatureOffsets();
    if(p.sdCs>=0){if(!sd.begin(p.sdCs,p.sdClk,p.sdMosi,p.sdMiso))Serial.println("SD worker unavailable");else if(sdBootEnabled)sd.request(SdService::MOUNT);}
    if(enableLan){lan=new(std::nothrow) AwgLanService;if(lan&&!lan->begin(id,firmwareVersion,firmwareBuild)){delete lan;lan=nullptr;}if(!lan)Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN unavailable; control unaffected\n",id,firmwareVersion,(unsigned long)firmwareBuild);}
    if(enableLan){mqtt=new(std::nothrow) AwgMqttService;if(mqtt&&!mqtt->begin(id,firmwareVersion,firmwareBuild,network)){delete mqtt;mqtt=nullptr;}if(!mqtt)Serial.println("AWG MQTT unavailable; control unaffected");}
    sheets.setStorageEnabled(sdBootEnabled);if(sdBootEnabled)lastCloud=millis()-60000;
    Serial.printf("RESET reason=%d periodic_telemetry=%d\n",int(esp_reset_reason()),telemetry);
    Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu CORE=0.9.6 | SUPERVISED BENCH QUALIFICATION\n",id,firmwareVersion,(unsigned long)firmwareBuild);
    Serial.println("ZAF heartbeat automatic; state-changing commands DISARMED. No automatic power-on command.");
    Serial.println("Keep compressor/mains/actuator power isolated for initial regression. Disarm is NOT shutdown.");
    help();
  }
  void update(){
    uint32_t now=micros();if(lastLoop){uint32_t elapsed=now-lastLoop;if(elapsed>maxLoop)maxLoop=elapsed;}lastLoop=now;
    zaf.update();
    // Avoid synchronous sensor/serial work between native command and paired heartbeat.
    if(zaf.pairPending())return;
    serviceRecovery();
    commands();
    if(zaf.pairPending())return;
    serviceMqttCommand();
    if(zaf.pairPending())return;
    serviceOta();serviceBootHealth();serviceEvent();serviceOtaRequest();
    zaf.update(); if(zaf.pairPending())return;
    if(!wireReady&&millis()-wireRetry>=2000){
      wireRetry=millis();wireReady=Wire.begin(wirePins.sda,wirePins.scl,100000);
      if(wireReady){Wire.setTimeOut(50);inlet.begin(Wire,0x44);outlet.begin(Wire,0x45);}
    }
    if(wireReady){inlet.update();zaf.update();if(zaf.pairPending())return;outlet.update();}
    zaf.update();if(zaf.pairPending())return;
    tmp.update();zaf.update();if(zaf.pairPending())return;
    if(wirePins.jfan>=0)earth.update();
    hx.update(standbyIdle());fan.update();zaf.update();if(zaf.pairPending())return;
    serviceFanTest();serviceAWG();zaf.update();if(zaf.pairPending())return;
    publishLan();publishMqtt();
    if(!maintenance&&!bootPending&&sheets.samplingEnabled()&&millis()-lastCloud>=60000){lastCloud=millis();cloudSample(false);}
    if(diagPeriodic&&!diagStep&&millis()-lastDiag>=300000)diagStep=1;
    if(diagStep){serviceDiag();return;}
    if(telemetry&&millis()-lastPrint>=serialIntervalMs){lastPrint=millis();report();}
  }
private:
  const char* firmwareVersion=OTAConfig::VERSION;uint32_t firmwareBuild=OTAConfig::BUILD;
  AwgLanService* lan=nullptr;uint32_t lastLan=0;
  AwgMqttService* mqtt=nullptr;uint32_t lastMqtt=0;
  AWGPins wirePins{};bool wireReady=false,telemetry=false,fanArmed=false;
  uint32_t wireRetry=0,lastPrint=0,lastDiag=0;
  char diagDevice[12]{};uint8_t diagStep=0;bool diagPeriodic=false;
  SensorRegistry registry;SHT31Driver inlet,outlet;DS18B20Driver tmp,earth;
  HX711Driver hx;FanDriver fan;ZAFRODriver zaf;ConnectivityService network;GoogleSheetsService sheets;OtaPollService ota; OtaInstaller installer;
  SdService sd; bool sdBootEnabled=false;
  bool installerReady=false,maintenance=false,requested=false,wasOn=false,wasSheets=false,failedMaintenance=false;
  uint32_t maintenanceStart=0; OtaManifest updateCandidate{}; char otaNs[16]{};
  struct OtaJournal {uint32_t magic,build;uint8_t fanActive,duty,sheetsOn,phase;};
  OtaJournal journal{};
  CloudOtaEvent event{};bool bootPending=false,eventQueued=false,eventStorageFault=false;
  uint32_t bootStart=0,otaRequestAt=0;
  bool otaRequestPending=false,otaInstallRequested=false;
  const char* otaResult="IDLE";
  bool savePreference(const char* key,bool value){Preferences p;if(!p.begin(otaNs,false))return false;bool ok=p.putBool(key,value)==1;p.end();return ok;}
  void restoreServicePreferences(bool defaultSdOn){
    sdBootEnabled=wirePins.sdCs>=0&&defaultSdOn;Preferences p;
    if(p.begin(otaNs,true)){sdBootEnabled=wirePins.sdCs>=0&&p.getBool("sdboot",defaultSdOn);if(p.isKey("sheetson")){if(p.getBool("sheetson",false)){if(sheets.enable())lastCloud=millis()-60000;}else sheets.disable();}p.end();}
  }
  AutoAWGPolicy control;
  TemperatureOffsets temperatureOffsets;
  void restoreTemperatureOffsets(){Preferences p;if(p.begin(otaNs,true)){TemperatureOffsets v;if(p.getBytesLength("tempofs1")==sizeof v&&p.getBytes("tempofs1",&v,sizeof v)==sizeof v&&v.valid())temperatureOffsets=v;p.end();}}
  void printTemperatureOffsets(){for(unsigned i=0;i<TemperatureOffsets::COUNT;++i)Serial.printf("TEMP_OFFSET %s %+.3f C\n",TemperatureOffsets::name(i),temperatureOffsets.values[i]);}
  float corrected(const Reading& r,unsigned channel)const{return temperatureOffsets.apply(channel,r.value);}
  void sensorCommand(const char* c){
    if(!strcmp(c,"offsets")){printTemperatureOffsets();return;}
    auto z=zaf.getStatus();
    if(control.owned()||maintenance||bootPending||failedMaintenance||autoEnablePending||fanTestActive||!recovery.ready()||!z.valid||!z.powerKnown||z.relayReported||zaf.isBusy()||(z.powerOn&&!z.inhibited)){Serial.println("Sensor configuration rejected: MANUAL, confirmed compressor off/inhibited required");return;}
    if(!strcmp(c,"save")){Preferences p;bool ok=false;if(p.begin(otaNs,false)){ok=p.putBytes("tempofs1",&temperatureOffsets,sizeof temperatureOffsets)==sizeof temperatureOffsets;p.end();}Serial.println(ok?"Temperature offsets saved":"Temperature offset save failed");return;}
    if(!strncmp(c,"offset ",7)){char role[32],v[32],extra;if(sscanf(c+7,"%31s %31s %c",role,v,&extra)!=2){Serial.println("sensor offset ROLE VALUE");return;}char* end;float value=strtof(v,&end);int i=TemperatureOffsets::channel(role);if(i<0||end==v||*end||!temperatureOffsets.set(unsigned(i),value)){Serial.println("Sensor offset rejected: known role, finite -5..+5 C required");return;}printTemperatureOffsets();return;}
    Serial.println("sensor offset ROLE VALUE | sensor offsets | sensor save");
  }
  RecoveryInhibit recovery;
  bool recoveryArmed=false, nativeStatusSeen=false;
  void serviceRecovery(){
    if(maintenance||fanTestActive||autoEnablePending)return;
    auto st=zaf.getStatus();bool valid=st.valid&&st.powerKnown;
    if(valid)nativeStatusSeen=true;
    recovery.observeLoss(valid);
    if(control.owned())return;
    auto before=recovery.state;
    auto a=recovery.tick(millis(),valid,st.powerOn,st.relayReported,st.inhibited,zaf.isBusy(),zaf.txMuted());
    if(a==RecoveryInhibit::INHIBIT){
      recoveryArmed=!zaf.isArmed();
      if((recoveryArmed&&!zaf.arm())||!zaf.inhibitCompressor()){recovery.reject();a=RecoveryInhibit::MUTE;}
    }
    if(a==RecoveryInhibit::MUTE){zaf.muteForFault();Serial.println("RECOVERY inhibition unconfirmed; verify physical shutdown; isolate and reset");}
    if(before!=recovery.state){
      Serial.printf("RECOVERY state=%s\n",RecoveryInhibit::name(recovery.state));
      if(recovery.ready()&&recoveryArmed){zaf.disarm();recoveryArmed=false;}
    }
  }
  AutoAWGPolicy::State lastControlState=AutoAWGPolicy::MANUAL;
  uint8_t lastSensorMask=0,lastSensorFaultMask=0;
  bool controlActionError=false,faultFanAttempted=false,faultRearmAttempted=false;
  AutoAWGPolicy::Action pendingControlAction=AutoAWGPolicy::NOTHING;int pendingControlFan=-1;uint32_t lastPwmAttempt=0; AutoAWGPolicy::Action lastFailedAction=AutoAWGPolicy::NOTHING;bool pwmAttempted=false;
  void restoreAWGConfig(){Preferences p;if(p.begin(otaNs,true)){AutoAWGConfig c;if(p.getBytesLength("awcfg1")==sizeof c&&p.getBytes("awcfg1",&c,sizeof c)==sizeof c&&c.valid())control.cfg=c;p.end();}}
  AutoAWGPolicy::Input controlInput(){auto z=zaf.getStatus();AutoAWGPolicy::Input i{};i.valid=z.valid&&z.powerKnown;i.power=z.powerOn;i.relay=z.relayReported;i.inhibited=z.inhibited;i.permission=z.permission;i.lockout=z.lockout;i.armed=zaf.isArmed();i.busy=zaf.isBusy();i.mode=z.mode;i.fan=z.fanSpeed;
    i.air=corrected(inlet.temperature,TemperatureOffsets::INLET);i.rh=inlet.humidity.value;i.evap=corrected(tmp.readings[0],TemperatureOffsets::EVAP);i.hot=corrected(tmp.readings[1],TemperatureOffsets::HOT);
    i.hotValid=tmp.readings[1].fresh(6000)&&isfinite(i.hot);if(i.hotValid)i.hot=fmaxf(i.hot,tmp.readings[1].value);
    if(!inlet.temperature.fresh(6000)||!isfinite(i.air))i.sensorBadMask|=1;
    if(!inlet.humidity.fresh(6000)||!isfinite(i.rh)||i.rh<0||i.rh>100)i.sensorBadMask|=2;
    if(!tmp.readings[0].fresh(6000)||!isfinite(i.evap))i.sensorBadMask|=4;
    if(!i.hotValid)i.sensorBadMask|=8;
    i.sensors=i.sensorBadMask==0;return i;}
  void printAWGConfig(){const auto& c=control.cfg;Serial.printf("AUTO_CONFIG rh_start=%.1f rh_stop=%.1f frost_c=%.1f frost_s=%lu thaw_c=%.1f thaw_s=%lu max_defrost_s=%lu hot_c=%.1f min_off_s=%lu earth_low=%u earth_med=%u earth_high=%u\n",c.startRH,c.stopRH,c.frostC,(unsigned long)c.frostMs/1000,c.thawC,(unsigned long)c.thawMs/1000,(unsigned long)c.maxDefrostMs/1000,c.hotC,(unsigned long)c.minOffMs/1000,c.externalDuty[0],c.externalDuty[1],c.externalDuty[2]);}
  static const char* actionName(AutoAWGPolicy::Action a){switch(a){case AutoAWGPolicy::INHIBIT:return "INHIBIT";case AutoAWGPolicy::RELEASE:return "RELEASE";case AutoAWGPolicy::CONTINUOUS:return "MODE_CONTINUOUS";case AutoAWGPolicy::SET_FAN:return "SET_FAN";case AutoAWGPolicy::MUTE:return "MUTE";default:return "NONE";}}
  static AutoAWGPolicy::Fault actionFault(AutoAWGPolicy::Action a){switch(a){case AutoAWGPolicy::CONTINUOUS:return AutoAWGPolicy::MODE;case AutoAWGPolicy::SET_FAN:return AutoAWGPolicy::FAN;case AutoAWGPolicy::INHIBIT:return AutoAWGPolicy::INHIBIT_TIMEOUT;default:return AutoAWGPolicy::COMMAND;}}
  void printAWGControl(){auto now=millis();Serial.printf("AUTO state=%s fault=%s state_age_ms=%lu desired_fan=%d tx_muted=%d action_error=%d demand=%d qualify_ms=%lu off_verified=%d off_ms=%lu last_failed_action=%s fault_rearm_attempted=%d\n",AutoAWGPolicy::name(control.state),AutoAWGPolicy::reason(control.fault),(unsigned long)(now-control.entered),control.desiredFan,zaf.txMuted(),controlActionError,control.humidityDemand(),(unsigned long)control.conditionMs(now),control.offVerified(),(unsigned long)control.offMs(now),actionName(lastFailedAction),faultRearmAttempted);Serial.printf("RECOVERY state=%s\n",RecoveryInhibit::name(recovery.state));Serial.printf("AUTO_SENSORS bad_mask=%u last_fault_mask=%u\n",unsigned(controlInput().sensorBadMask),unsigned(lastSensorFaultMask));Serial.printf("AUTO_AIRFLOW override=%d periodic=%d drain_phase=%u drain_confirmed=%d drain_elapsed_ms=%lu interval_s=%lu run_s=%lu thaw_s=%lu\n",control.fanOverride,control.periodicDrain,unsigned(control.drainage),control.drainConfirmed,(unsigned long)control.drainElapsed(now),(unsigned long)control.drainIntervalMs/1000,(unsigned long)control.runDrainMs/1000,(unsigned long)control.thawDrainMs/1000);Serial.printf("AUTO_ENABLE_PENDING=%d FAN_TEST_ACTIVE=%d\n",autoEnablePending,fanTestActive);Serial.printf("AUTO_EARTH override=%d requested_duty=%u available=%d\n",control.earthOverride,control.earthDuty(),fan.available());Serial.printf("AUTO_DRAIN_MIN_C %.3f (nan=disabled; periodic only)\n",control.periodicDrainMinC);printAWGConfig();}
  AutoAWGPolicy::Drain lastDrain=AutoAWGPolicy::NO_DRAIN;
  bool lastDrainConfirmed=false;
  bool autoEnablePending=false,autoEnableCancelled=false;uint32_t autoEnableAt=0;
  bool enableAutoNow(){if(!control.begin(millis(),controlInput()))return false;controlActionError=false;lastSensorMask=0;lastSensorFaultMask=0;lastFailedAction=AutoAWGPolicy::NOTHING;faultFanAttempted=false;faultRearmAttempted=false;pwmAttempted=false;pendingControlAction=AutoAWGPolicy::NOTHING;Serial.println("AUTO ENABLED; compressor off dwell starts now");return true;}
  void serviceAutoEnable(){if(!autoEnablePending)return;auto i=controlInput();if(!i.valid||!i.power||zaf.txMuted()||millis()-autoEnableAt>=15000||(!i.busy&&(!i.inhibited||i.relay))){autoEnablePending=false;control.trip(AutoAWGPolicy::INHIBIT_TIMEOUT,millis());control.muted=true;zaf.muteForFault();Serial.println("AUTO ENABLE FAILED: inhibition unconfirmed; verify physical shutdown");return;}if(i.busy)return;autoEnablePending=false;if(autoEnableCancelled){Serial.println("AUTO activation cancelled; compressor inhibited");return;}if(!enableAutoNow()){Serial.println("AUTO ENABLE FAILED: compressor inhibited; check sensors and status");}}
  bool fanTestActive=false,fanTestPending=false;uint32_t fanTestAt=0,fanTestSent=0,fanTestSeed=1;unsigned fanTestSlot=0,fanTestPass=0,fanTestFail=0,fanTestFirst=0;int fanTestTarget=-1;ZAFRODriver::Counters fanTestBase{},fanTestStep{};
  void fanTestReport(){auto c=zaf.counters();uint32_t a=c.ack-fanTestBase.ack;Serial.printf("FAN_TEST active=%d elapsed_s=%lu requested=%u first_pass=%u passed=%u failed=%u pending=%d tx=%lu ack=%lu timeouts=%lu retries=%lu recovered=%lu exhausted=%lu avg_ack_ms=%lu rx_good=%lu rx_bad=%lu rx_drops=%lu\n",fanTestActive,(unsigned long)(millis()-fanTestAt)/1000,fanTestSlot,fanTestFirst,fanTestPass,fanTestFail,fanTestPending,(unsigned long)(c.transmissions-fanTestBase.transmissions),(unsigned long)a,(unsigned long)(c.timeouts-fanTestBase.timeouts),(unsigned long)(c.retries-fanTestBase.retries),(unsigned long)(c.recovered-fanTestBase.recovered),(unsigned long)(c.exhausted-fanTestBase.exhausted),(unsigned long)(a?(c.latencyTotal-fanTestBase.latencyTotal)/a:0),(unsigned long)(c.goodFrames-fanTestBase.goodFrames),(unsigned long)(c.badFrames-fanTestBase.badFrames),(unsigned long)(c.rxDrops-fanTestBase.rxDrops));}
  void finishFanTest(const char* reason,bool unsafe=false){if(fanTestPending){++fanTestFail;fanTestPending=false;}fanTestActive=false;zaf.disarm();if(unsafe)zaf.muteForFault();Serial.printf("FAN_TEST_END reason=%s; no compressor commands; verify physical state\n",reason);fanTestReport();}
  void fanTestCommand(const char* c){if(!strcmp(c,"status")||!strcmp(c,"results")){fanTestReport();return;}if(!strcmp(c,"stop")){if(fanTestActive)finishFanTest("operator stop");return;}if(strcmp(c,"start")){Serial.println("test fan start/status/stop/results");return;}auto i=controlInput();if(fanTestActive||autoEnablePending||control.owned()||maintenance||bootPending||failedMaintenance||!recovery.ready()||hx.busy()||!i.valid||!i.power||i.relay||!i.inhibited||i.lockout||i.fan<0||!i.armed||i.busy){Serial.println("FAN_TEST rejected: need MANUAL, armed, powered ON, confirmed inhibit/OFF, no lockout or busy state");return;}fanTestActive=true;fanTestPending=false;fanTestAt=millis();fanTestSeed=fanTestAt|1;fanTestSlot=fanTestPass=fanTestFail=fanTestFirst=0;fanTestBase=zaf.counters();Serial.println("FAN_TEST_BEGIN 60 min; fan only; physically isolate compressor for bench qualification");}
  void serviceFanTest(){if(!fanTestActive)return;auto i=controlInput();uint32_t now=millis();if(!i.valid||!i.power||i.relay||!i.inhibited){finishFanTest("inhibit or status lost",true);return;}if(fanTestPending&&!i.busy){auto c=zaf.counters();bool ok=i.fan==fanTestTarget;bool first=ok&&c.timeouts==fanTestStep.timeouts;if(ok)++fanTestPass;else ++fanTestFail;if(first)++fanTestFirst;Serial.printf("FAN_TEST_RESULT slot=%u target=%d actual=%d pass=%d first=%d elapsed_ms=%lu retries=%lu timeouts=%lu rx_bad=%lu sd_busy=%d sheets_busy=%d heap=%lu max_loop_us=%lu\n",fanTestSlot,fanTestTarget,i.fan,ok,first,(unsigned long)(now-fanTestSent),(unsigned long)(c.retries-fanTestStep.retries),(unsigned long)(c.timeouts-fanTestStep.timeouts),(unsigned long)(c.badFrames-fanTestStep.badFrames),sd.busy(),sheets.uploadInFlight(),(unsigned long)ESP.getFreeHeap(),(unsigned long)maxLoop);fanTestPending=false;if(!ok&&!zaf.isArmed()&&!zaf.arm()){finishFanTest("cannot rearm fan-only test");return;}if(fanTestSlot%20==0)fanTestReport();}
    if(now-fanTestAt>=FanTestPlan::durationMs){finishFanTest("complete");return;}if(fanTestPending||i.busy)return;if(!FanTestPlan::due(now-fanTestAt,fanTestSlot))return;if(i.fan<0||i.lockout||!zaf.isArmed()){finishFanTest("fan state unavailable");return;}unsigned stage=FanTestPlan::stage(fanTestSlot);int target=FanTestPlan::target(fanTestSlot,i.fan,fanTestSeed);fanTestStep=zaf.counters();fanTestTarget=target;fanTestSent=now;++fanTestSlot;fanTestPending=zaf.setFanSpeed(target);Serial.printf("FAN_TEST_REQUEST slot=%u stage=%u from=%d target=%d uptime_ms=%lu status_age_ms=%lu sd_busy=%d sheets_busy=%d heap=%lu max_loop_us=%lu\n",fanTestSlot,stage+1,i.fan,target,(unsigned long)now,(unsigned long)zaf.getStatus().ageMs,sd.busy(),sheets.uploadInFlight(),(unsigned long)ESP.getFreeHeap(),(unsigned long)maxLoop);if(!fanTestPending){++fanTestFail;finishFanTest("request rejected");}}
  void serviceAWG(){if(maintenance||bootPending||failedMaintenance||fanTestActive)return;serviceAutoEnable();
    if(control.owned()){
      auto i=controlInput();uint32_t now=millis();
      if(i.sensorBadMask!=lastSensorMask){Serial.printf("AUTO_SENSOR bad_mask=%u uptime_ms=%lu\n",unsigned(i.sensorBadMask),(unsigned long)now);lastSensorMask=i.sensorBadMask;}
      // The driver acknowledges individual native messages. Verify the completed
      // goal once the command queue is idle; never blindly retry a toggle.
      if(pendingControlAction!=AutoAWGPolicy::NOTHING&&!i.busy){
        bool ok=i.valid;switch(pendingControlAction){case AutoAWGPolicy::INHIBIT:ok=ok&&i.inhibited&&!i.relay;break;case AutoAWGPolicy::RELEASE:ok=ok&&!i.inhibited&&i.permission;break;case AutoAWGPolicy::CONTINUOUS:ok=ok&&i.mode==16;break;case AutoAWGPolicy::SET_FAN:ok=ok&&i.fan==pendingControlFan;break;default:break;}
        auto completed=pendingControlAction;pendingControlAction=AutoAWGPolicy::NOTHING;if(!ok){lastFailedAction=completed;Serial.printf("AUTO goal not confirmed action=%s\n",actionName(completed));controlActionError=true;if(completed==AutoAWGPolicy::SET_FAN&&control.state==AutoAWGPolicy::RUN&&i.valid&&i.power&&i.relay&&!i.inhibited&&i.mode==16&&i.fan==2&&zaf.getStatus().ageMs<1000&&i.sensors&&i.hot<control.cfg.hotC&&i.evap>=control.cfg.frostC&&i.rh>control.cfg.stopRH&&zaf.arm()){control.drainage=AutoAWGPolicy::NO_DRAIN;control.drainConfirmed=false;control.periodicDrain=false;control.setOverride(2);i=controlInput();Serial.println("AUTO FAN RECOVERED: confirmed HIGH; periodic drainage disabled; HIGH override set");}else control.trip(actionFault(completed),now);}
      }
      if(control.state==AutoAWGPolicy::FAULT&&i.valid&&i.power&&(i.relay||!i.inhibited)&&!i.armed&&!i.busy&&!zaf.txMuted()&&lastFailedAction!=AutoAWGPolicy::INHIBIT){if(zaf.arm())i=controlInput();}
      auto o=control.tick(now,i);
      if(i.valid&&i.power&&(i.relay||!i.inhibited)&&(control.state==AutoAWGPolicy::FAULT||control.state==AutoAWGPolicy::STOPPING||control.state==AutoAWGPolicy::DEFROST||control.state==AutoAWGPolicy::WAIT)&&i.busy&&pendingControlAction!=AutoAWGPolicy::INHIBIT){if(zaf.prioritizeInhibit()){pendingControlAction=AutoAWGPolicy::INHIBIT;o.action=AutoAWGPolicy::NOTHING;}}
      if(control.state==AutoAWGPolicy::FAULT&&control.fault==AutoAWGPolicy::SENSOR&&lastControlState!=AutoAWGPolicy::FAULT)lastSensorFaultMask=i.sensorBadMask;
      // One fresh-state, fan-only recovery attempt after confirmed inhibition.
      // Never rearm a running/unconfirmed compressor or release from FAULT.
      if(!faultRearmAttempted&&!faultFanAttempted&&control.mayRearmFaultFan(now,i,zaf.getStatus().ageMs)){
        faultRearmAttempted=true;bool rearmed=zaf.arm();Serial.printf("AUTO fault fan-only rearm=%d\n",rearmed);if(rearmed){i=controlInput();o=control.tick(now,i);}
      }
      if(control.owned()){
        // Faults clear the override and use HIGH; otherwise honor the operator duty.
        unsigned duty=control.earthDuty();
        if(fan.available()&&(!fan.active()||fan.duty()!=duty)){
          if(!pwmAttempted||now-lastPwmAttempt>=1000||o.action==AutoAWGPolicy::RELEASE){pwmAttempted=true;lastPwmAttempt=now;if(fan.manualDuty(duty))fanArmed=true;else{control.trip(AutoAWGPolicy::FAN,now);if(o.action==AutoAWGPolicy::RELEASE||o.action==AutoAWGPolicy::CONTINUOUS)o.action=AutoAWGPolicy::NOTHING;}}
          // Do not release the compressor if the required PWM setting is not established.
          if((!fan.active()||fan.duty()!=duty)&&o.action==AutoAWGPolicy::RELEASE){control.trip(AutoAWGPolicy::FAN,now);o.action=AutoAWGPolicy::NOTHING;}
        }
        if(control.state==AutoAWGPolicy::FAULT&&o.action==AutoAWGPolicy::SET_FAN){if(faultFanAttempted)o.action=AutoAWGPolicy::NOTHING;else faultFanAttempted=true;}
        bool ok=true;switch(o.action){case AutoAWGPolicy::INHIBIT:ok=zaf.inhibitCompressor();break;case AutoAWGPolicy::RELEASE:ok=zaf.releaseCompressor();break;case AutoAWGPolicy::CONTINUOUS:ok=zaf.setMode(16);break;case AutoAWGPolicy::SET_FAN:ok=zaf.setFanSpeed(o.fan);break;case AutoAWGPolicy::MUTE:zaf.muteForFault();pendingControlAction=AutoAWGPolicy::NOTHING;break;default:break;}
        if(!ok){lastFailedAction=o.action;Serial.printf("AUTO command rejected action=%s\n",actionName(o.action));controlActionError=true;control.trip(actionFault(o.action),now);if(o.action==AutoAWGPolicy::INHIBIT){control.muted=true;zaf.muteForFault();}}
        else if(o.action!=AutoAWGPolicy::NOTHING&&o.action!=AutoAWGPolicy::MUTE){pendingControlAction=o.action;pendingControlFan=o.fan;Serial.printf("AUTO request action=%s fan=%d\n",actionName(o.action),o.fan);}
      }
    }
    if(control.drainage!=lastDrain){Serial.printf("AUTO_DRAIN phase=%u previous=%u uptime_ms=%lu hx_g=%.3f evap_c=%.3f\n",unsigned(control.drainage),unsigned(lastDrain),(unsigned long)millis(),hx.grams.fresh(6000)?hx.grams.value:NAN,tmp.readings[0].fresh(6000)?corrected(tmp.readings[0],TemperatureOffsets::EVAP):NAN);lastDrain=control.drainage;}
    if(control.drainConfirmed&&!lastDrainConfirmed)Serial.printf("AUTO_DRAIN_LOW_CONFIRMED phase=%u uptime_ms=%lu hx_g=%.3f\n",unsigned(control.drainage),(unsigned long)millis(),hx.grams.fresh(6000)?hx.grams.value:NAN);
    lastDrainConfirmed=control.drainConfirmed;
    if(control.state!=lastControlState){Serial.printf("AUTO_TRANSITION from=%s to=%s reason=%s uptime_ms=%lu\n",AutoAWGPolicy::name(lastControlState),AutoAWGPolicy::name(control.state),AutoAWGPolicy::reason(control.fault),(unsigned long)millis());lastControlState=control.state;}
  }
  void printAWGLimits(){
    Serial.println("AUTO_LIMITS key range default (current in AUTO_CONFIG/AUTO_AIRFLOW)");
    Serial.println("rh_start 10..95 50; rh_stop 10..95 45; start > stop");
    Serial.println("frost_c -20..5 0; thaw_c 0..20 5; thaw - frost >= 0.5 C");
    Serial.println("hot_c 40..85 75; frost_s 10..600 120; thaw_s 10..600 60");
    Serial.println("min_off_s 190..900 200; max_defrost_s > min_off_s and thaw_s, <=7200 1800");
    Serial.println("earth_low/med/high 0..100 40/70/100; low <= med <= high");
    Serial.println("drain_interval_s 60..3600 600; drain_run_s 5..30 10; drain_thaw_s 5..120 60 (volatile)");
    Serial.println("drain_min_c -20..20 or off; default off (volatile, periodic only)");printAWGControl();
  }
  void awgCommand(const char* c){
    if(!strcmp(c,"status")){printAWGControl();return;}if(!strcmp(c,"config")){printAWGConfig();return;}
    if(!strcmp(c,"limits")){printAWGLimits();return;}
    if(!strcmp(c,"earth status")){Serial.printf("AUTO_EARTH override=%d requested_duty=%u available=%d actual_gpio_duty=%u active=%d\n",control.earthOverride,control.earthDuty(),fan.available(),fan.duty(),fan.active());return;}
    if(!strncmp(c,"earth ",6)){
      if(!fan.available()||maintenance||bootPending||failedMaintenance){Serial.println("AUTO earth unavailable");return;}
      const char* arg=c+6;int duty=-2;if(!strcmp(arg,"off"))duty=0;else if(!strcmp(arg,"reset"))duty=-1;else{char* end;long d=strtol(arg,&end,10);if(end!=arg&&!*end&&d>=0&&d<=100)duty=int(d);}
      Serial.println(control.setEarthOverride(duty)?"AUTO earth override accepted (volatile raw PWM; verify polarity and airflow)":"AUTO earth rejected: need WAIT/RUN/DEFROST and off/reset/0..100");return;
    }
    if(!strcmp(c,"on")){auto i=controlInput();if(autoEnablePending||fanTestActive||control.owned()||!recovery.ready()||maintenance||bootPending||failedMaintenance||hx.busy()||!control.cfg.valid()||!i.valid||!i.power||!i.armed||i.fan<0||i.busy||!i.sensors||i.hot>=control.cfg.hotC){Serial.println("AUTO NOT ENABLED: check powered ON, armed, fresh sensors, known fan, idle command queue and recovery; inspect diag");return;}if(i.inhibited&&!i.relay){enableAutoNow();return;}if(!zaf.inhibitCompressor()){Serial.println("AUTO NOT ENABLED: inhibit request rejected; verify physical shutdown");return;}autoEnableCancelled=false;autoEnablePending=true;autoEnableAt=millis();Serial.println("AUTO ENABLE PENDING: establishing compressor inhibition; not yet AUTO_RUN");return;}
    if(!strcmp(c,"off")){if(control.state==AutoAWGPolicy::FAULT){if(control.leaveFault(controlInput(),millis())){controlActionError=false;lastFailedAction=AutoAWGPolicy::NOTHING;faultFanAttempted=false;faultRearmAttempted=false;pendingControlAction=AutoAWGPolicy::NOTHING;Serial.println("AUTO fault acknowledged; manual mode, compressor remains inhibited or standby");}else Serial.println("AUTO fault remains: confirm inhibit/standby; if TX muted, isolate compressor and reset");}else if(control.owned()){control.stop(millis());Serial.println("AUTO stopping: inhibit then return to manual; fans retained");}else Serial.println("Already MANUAL");return;}
    if(!strncmp(c,"fan ",4)||!strcmp(c,"drain")||!strcmp(c,"defrost")||!strcmp(c,"drain on")||!strcmp(c,"drain off")){
      if(maintenance||bootPending||failedMaintenance){Serial.println("AUTO command rejected: maintenance");return;}
      auto i=controlInput();bool ok=false;
      if(!strcmp(c,"drain on")||!strcmp(c,"drain off")){control.periodicDrain=!strcmp(c,"drain on");ok=true;}
      else if(!strcmp(c,"drain"))ok=control.requestDrain(millis(),i);
      else if(!strcmp(c,"defrost"))ok=control.requestDefrost(millis(),i);
      else if(i.valid&&i.armed&&i.sensors&&!i.busy){int f=!strcmp(c,"fan low")?0:!strcmp(c,"fan med")?1:!strcmp(c,"fan high")?2:!strcmp(c,"fan reset")?-1:-2;ok=control.setOverride(f);}
      Serial.println(ok?"AUTO airflow request accepted; verify status":"AUTO airflow request rejected: need eligible AUTO state and fresh status");return;
    }
    if(control.owned()||maintenance||bootPending||failedMaintenance){Serial.println("AUTO configuration rejected: manual mode required");return;}
    auto z=zaf.getStatus();if(!z.valid||!z.powerKnown||z.relayReported||zaf.isBusy()||(z.powerOn&&!z.inhibited)){Serial.println("AUTO configuration rejected: confirm compressor off/inhibited");return;}
    if(!strcmp(c,"save")){Preferences p;bool ok=false;if(p.begin(otaNs,false)){ok=p.putBytes("awcfg1",&control.cfg,sizeof control.cfg)==sizeof control.cfg;p.end();}Serial.println(ok?"AUTO base configuration saved (drainage settings and enablement are volatile)":"AUTO configuration save failed");return;}
    if(!strncmp(c,"set ",4)){char key[32],value[32],extra; if(sscanf(c+4,"%31s %31s %c",key,value,&extra)!=2){Serial.println("AUTO set: KEY VALUE");return;}if(!strcmp(key,"drain_min_c")&&!strcmp(value,"off")){control.periodicDrainMinC=NAN;Serial.println("Periodic drainage temperature gate OFF (volatile)");return;}char* end;float v=strtof(value,&end);if(end==value||*end||!isfinite(v)){Serial.println("AUTO invalid value");return;}auto n=control.cfg;
      if(!strcmp(key,"drain_min_c")){if(v< -20||v>20){Serial.println("drain_min_c: -20..20 C or off");return;}control.periodicDrainMinC=v;Serial.println("Periodic drainage temperature gate set (volatile)");return;}
      if(!strcmp(key,"drain_interval_s")||!strcmp(key,"drain_run_s")||!strcmp(key,"drain_thaw_s")){
        if(floorf(v)!=v||(!strcmp(key,"drain_interval_s")&&(v<60||v>3600))||(!strcmp(key,"drain_run_s")&&(v<5||v>30))||(!strcmp(key,"drain_thaw_s")&&(v<5||v>120))){Serial.printf("AUTO parameter rejected: %s requires integer in range; see auto limits\n",key);return;}
        if(!strcmp(key,"drain_interval_s"))control.drainIntervalMs=uint32_t(v)*1000;else if(!strcmp(key,"drain_run_s"))control.runDrainMs=uint32_t(v)*1000;else control.thawDrainMs=uint32_t(v)*1000;
        Serial.println("AUTO drainage timing set for this boot (not saved)");printAWGControl();return;
      }
      if(!strcmp(key,"rh_start"))n.startRH=v;else if(!strcmp(key,"rh_stop"))n.stopRH=v;else if(!strcmp(key,"frost_c"))n.frostC=v;else if(!strcmp(key,"thaw_c"))n.thawC=v;else if(!strcmp(key,"hot_c"))n.hotC=v;
      else if(v>=0&&v<=7200&&floorf(v)==v){uint32_t ms=uint32_t(v)*1000;if(!strcmp(key,"frost_s"))n.frostMs=ms;else if(!strcmp(key,"thaw_s"))n.thawMs=ms;else if(!strcmp(key,"max_defrost_s"))n.maxDefrostMs=ms;else if(!strcmp(key,"min_off_s"))n.minOffMs=ms;else if(v<=100&&!strcmp(key,"earth_low"))n.externalDuty[0]=uint8_t(v);else if(v<=100&&!strcmp(key,"earth_med"))n.externalDuty[1]=uint8_t(v);else if(v<=100&&!strcmp(key,"earth_high"))n.externalDuty[2]=uint8_t(v);else{Serial.printf("AUTO parameter rejected: %s unknown or invalid integer/range; see auto limits\n",key);return;}}
      else{Serial.printf("AUTO parameter rejected: %s unknown or invalid integer/range; see auto limits\n",key);return;}if(const char* error=n.error()){Serial.printf("AUTO parameter rejected: %s\n",error);return;}control.cfg=n;printAWGConfig();return;}
    Serial.println("Unknown AUTO command; type help");
  }
  void sdCommand(const char* c){
    if(!strcmp(c,"status")){sd.status(sdBootEnabled);return;}
    if(!sd.available()){Serial.println("SD unavailable: pin map disabled or worker failed");return;}
    if(sd.busy()){Serial.println("SD busy; retry after job completes");return;}
    if(!strcmp(c,"on")||!strcmp(c,"off")){bool on=!strcmp(c,"on");if(!savePreference("sdboot",on)){Serial.println("SD preference save failed");return;}bool newlyEnabled=on&&!sdBootEnabled;sdBootEnabled=on;sheets.setStorageEnabled(on);if(newlyEnabled)lastCloud=millis()-60000;Serial.printf("SD service %s (persistent; on-demand)\n",on?"ON":"OFF");Serial.println(sd.request(on?SdService::MOUNT:SdService::UNMOUNT)?"SD job queued":"SD job rejected");return;}
    // Explicit diagnostic requests remain possible with automatic boot probe disabled.
    SdService::Job job;
    if(!strcmp(c,"mount"))job=SdService::MOUNT;else if(!strcmp(c,"unmount"))job=SdService::UNMOUNT;else if(!strcmp(c,"info"))job=SdService::INFO;else if(!strcmp(c,"test"))job=SdService::TEST;else if(!strcmp(c,"files"))job=SdService::FILES;else if(!strcmp(c,"stress"))job=SdService::STRESS;else{Serial.println("Unknown SD command");return;}
    Serial.println(sd.request(job)?"SD job queued":"SD job rejected");
  }
  bool persistEvent(){Preferences p;if(!p.begin(otaNs,false))return false;bool ok=p.putBytes("event",&event,sizeof event)==sizeof event;p.end();return ok;}
  void setTelemetry(bool enabled){
    if(maintenance||bootPending){telemetry=enabled;Serial.println("Telemetry changed for this boot only; OTA in progress, preference not saved");return;}
    telemetry=enabled;Preferences p;bool ok=false;if(p.begin(otaNs,false)){ok=p.putBool("serialprint",enabled)==1;p.end();}
    Serial.printf("Telemetry %s (%s)\n",enabled?"ON":"OFF",ok?"persistent":"RAM only: NVS save failed");
  }
  bool clearEvent(){CloudOtaEvent old=event;event={};if(!persistEvent()){event=old;return false;}sheets.discardEvent(old.token);eventQueued=false;eventStorageFault=false;return true;}
  bool beginEvent(uint32_t source,uint32_t target){event={};event.magic=0x4f544502;event.token=esp_random();if(!event.token)event.token=1;event.sourceBuild=source;event.targetBuild=target;if(network.clockSynced())ConnectivityService::utc(event.started,sizeof event.started);eventQueued=false;return persistEvent();}
  void finishEvent(uint8_t outcome,int error){if(!event.token)return;event.outcome=outcome;event.error=error;if(network.clockSynced())ConnectivityService::utc(event.finished,sizeof event.finished);if(!persistEvent()){eventStorageFault=true;Serial.println("OTA event persistence failed");}}
  void serviceEvent(){if(maintenance||bootPending||!event.token||!event.outcome||eventStorageFault)return;if(sheets.eventAck()==event.token){if(clearEvent())Serial.println("OTA_EVENT uploaded");else eventStorageFault=true;return;}if(!eventQueued&&sheets.configured())eventQueued=sheets.enqueueEvent(event);}
  void serviceBootHealth(){if(!bootPending)return;auto z=zaf.getStatus();bool healthy=z.valid&&z.powerKnown&&!z.relayReported&&(!z.powerOn||z.inhibited)&&inlet.temperature.fresh(6000)&&inlet.humidity.fresh(6000)&&outlet.temperature.fresh(6000)&&outlet.humidity.fresh(6000);for(int i=0;i<3;++i)healthy=healthy&&tmp.readings[i].fresh(6000);healthy=healthy&&hx.health.valid&&millis()-hx.health.lastGood<=3000;
    if(healthy){bootPending=false;finishEvent(1,0);if(eventStorageFault||!saveOta(2)){failedMaintenance=true;saveOta(3);finishEvent(3,-232);Serial.println("OTA_BOOT_FAIL journal");return;}Serial.println("OTA_EVENT OTA_BOOT_PASS");}
    else if(millis()-bootStart>=OTAConfig::BOOT_HEALTH_MS){bootPending=false;failedMaintenance=true;if(!saveOta(3))eventStorageFault=true;finishEvent(3,-231);Serial.println("OTA_EVENT OTA_BOOT_FAIL diagnostics; compressor not released");}}
  // Explicit update request: check once, then recheck safe standby before installing.
  bool otaUpdateAllowed(){return !control.owned()&&!fanTestActive&&!autoEnablePending&&installerReady&&installer.state()==OtaInstaller::IDLE&&!maintenance&&!bootPending&&!failedMaintenance&&!eventStorageFault&&!(event.token&&sheets.configured())&&!hx.busy()&&safeOta();}
  void requestOta(bool install){
    if(otaRequestPending||ota.oncePending()){Serial.println("OTA request already pending");return;}
    if(maintenance||bootPending||!network.connected()||!network.clockSynced()||(install&&!otaUpdateAllowed())){otaResult="REJECTED";Serial.println("OTA rejected: need network/clock and, for update, confirmed compressor-off manual state");return;}
    if(!ota.requestOnce()){otaResult="UNAVAILABLE";return;}
    otaRequestPending=true;otaInstallRequested=install;otaRequestAt=millis();otaResult=install?"UPDATE_REQUESTED":"CHECK_REQUESTED";
    Serial.printf("OTA %s\n",otaResult);
  }
  void serviceOtaRequest(){
    if(!otaRequestPending)return;
    if(millis()-otaRequestAt>=60000){ota.cancelOnce();otaRequestPending=false;otaResult="TIMEOUT";Serial.println("OTA request timed out; no install");return;}
    if(ota.oncePending())return;
    otaRequestPending=false;
    OtaManifest m;
    if(!ota.newer(m)){otaResult=ota.stateCode()==5?"CHECK_FAILED":"NO_NEWER_BUILD";return;}
    if(!otaInstallRequested){otaResult="UPDATE_AVAILABLE";return;}
    if(!otaUpdateAllowed()){otaResult="REJECTED";Serial.println("OTA update rejected: safe state changed");return;}
    startOta();otaResult=maintenance?"INSTALLING":"REJECTED";
  }

  uint8_t systemCode()const{return maintenance?1:failedMaintenance?2:bootPending?3:uint8_t(control.state);}
  const char* systemName()const{return maintenance?"OTA_MAINTENANCE":failedMaintenance?"OTA_FAILED":bootPending?"OTA_BOOT_VALIDATION":AutoAWGPolicy::name(control.state);}
  uint32_t lastCloud=0,lastLoop=0,maxLoop=0,commandCount=0,overflowCount=0;
  SerialCommandBuffer serialInput;
  uint32_t serialIntervalMs=10000, serialInvalidLines=0;
  bool saveOta(uint8_t phase){journal.phase=phase;Preferences p;if(!p.begin(otaNs,false))return false;bool ok=p.putBytes("journal",&journal,sizeof journal)==sizeof journal;p.end();return ok;}
  void restoreOta(const char* id){snprintf(otaNs,sizeof otaNs,"ota_%s",id);Preferences p;if(p.begin(otaNs,true)){if(p.getBytesLength("journal")==sizeof journal)p.getBytes("journal",&journal,sizeof journal);telemetry=p.getBool("serialprint",false);if(p.getBytesLength("event")==sizeof event)p.getBytes("event",&event,sizeof event);p.end();}
    if(event.magic!=0x4f544502||!memchr(event.started,0,sizeof event.started)||!memchr(event.finished,0,sizeof event.finished))event={};
    if(journal.magic!=0x4f544101){if(event.token&&!event.outcome){failedMaintenance=true;journal={0x4f544101,event.targetBuild,0,0,0,3};if(!saveOta(3))eventStorageFault=true;finishEvent(2,-230);}return;}
    if(journal.phase==3){if(event.token&&!event.outcome)finishEvent(2,-230);if(journal.sheetsOn&&sheets.enable())lastCloud=millis()-60000;failedMaintenance=true;Serial.println("OTA_EVENT OTA_FAILED_LATCH_RESTORED");return;}
    if(journal.phase!=1){if(event.token&&!event.outcome){failedMaintenance=true;journal={0x4f544101,event.targetBuild,0,0,0,3};if(!saveOta(3))eventStorageFault=true;finishEvent(2,-230);}return;}
    if(!event.token||event.targetBuild!=journal.build){if(!beginEvent(0,journal.build))eventStorageFault=true;}
    bool installed=journal.build==firmwareBuild;
    Serial.printf("OTA_EVENT %s target_build=%lu; compressor control remains disarmed\n",installed?"OTA_BOOTED":"OTA_INTERRUPTED",(unsigned long)journal.build);
    if(installed&&journal.fanActive&&journal.duty<=100){fanArmed=fan.manualDuty(journal.duty);Serial.printf("OTA fan restore=%d\n",fanArmed);}
    if(journal.sheetsOn&&sheets.enable())lastCloud=millis()-60000;
    failedMaintenance=!installed; // interrupted update requires explicit acknowledgement
    if(installed){bootPending=true;bootStart=millis();}
    else{if(!saveOta(3))eventStorageFault=true;finishEvent(2,-230);}
  }
  bool safeOta(){auto st=zaf.getStatus();return st.valid&&st.powerKnown&&!st.relayReported&&!zaf.isBusy()&&(!st.powerOn||st.inhibited);}
  void failOta(const char* why){installer.permit(false);maintenance=false;sheets.resume();failedMaintenance=true;if(!saveOta(3))eventStorageFault=true;finishEvent(2,installer.lastError()?installer.lastError():-230);otaResult="INSTALL_FAILED";if(wasSheets)sheets.enable();Serial.printf("OTA_EVENT OTA_FAILED %s; compressor not released\n",why);}
  void startOta(){
    if(control.owned()||fanTestActive||autoEnablePending){Serial.println("OTA rejected: auto off and confirmed inhibit first");return;}
    auto st=zaf.getStatus();if(sd.busy()){Serial.println("OTA rejected: SD job active");return;}if(!installerReady||maintenance||bootPending||failedMaintenance||eventStorageFault||(event.token&&sheets.configured())||hx.busy()||installer.state()!=OtaInstaller::IDLE||!st.valid||!st.powerKnown||zaf.isBusy()||!ota.newer(updateCandidate)){Serial.println("OTA rejected: need fresh newer manifest, idle ZAF/HX, known power, no fault/boot latch or pending event");return;}
    if(!sheets.quiesce()){Serial.println("OTA deferred: telemetry commit or cloud transaction active; retry after queue drains");return;}
    installer.permit(false);wasOn=st.powerOn;wasSheets=sheets.enabled();maintenance=true;requested=false;inhibitRequested=false;maintenanceStart=millis();sheets.disable();
    journal={0x4f544101,updateCandidate.build,uint8_t(fan.active()),uint8_t(fan.duty()),uint8_t(wasSheets),0};
    if(!beginEvent(firmwareBuild,updateCandidate.build)){eventStorageFault=true;failOta("event journal unavailable");return;}
    Serial.println("OTA_EVENT OTA_MAINTENANCE_BEGIN; fan settings unchanged");
  }
  void serviceOta(){
    if(!maintenance)return;
    if(!requested){
      auto st=zaf.getStatus();
      if(millis()-maintenanceStart>15000){failOta("maintenance timeout");return;}
      if(!st.valid||!st.powerKnown||st.powerOn!=wasOn)return;
      if(wasOn&&!st.inhibited&&!zaf.isBusy()){
        if(!zaf.isArmed()){failOta("arm ZAF before active maintenance");return;}
        // One acknowledged goal only, no blind retry after fault.
        if(!inhibitRequested){inhibitRequested=zaf.inhibitCompressor();if(!inhibitRequested){failOta("inhibit rejected");return;}}
      }
      if(!safeOta()||zaf.getStatus().powerOn!=wasOn)return;
      if(!saveOta(1)){failOta("journal unavailable");return;}
      // Recheck after NVS write, before granting the transaction latch.
      if(!safeOta()||zaf.getStatus().powerOn!=wasOn){saveOta(3);failOta("initial compressor-off confirmation lost");return;}
      installer.permit(true);
      if(!installer.start(updateCandidate,firmwareBuild)){saveOta(3);failOta("installer start rejected");return;}
      requested=true;Serial.println("OTA_EVENT OTA_COMPRESSOR_OFF; OTA_DOWNLOAD_BEGIN");return;
    }
    if(installer.state()==OtaInstaller::FAILED){saveOta(3);failOta("download or verification failed");return;}
    if(installer.state()==OtaInstaller::VERIFIED){
      if(!installer.activate()){saveOta(3);failOta("boot selection failed");return;}
      Serial.println("OTA_EVENT OTA_VERIFY_PASS; OTA_RESTART");ESP.restart();
    }
  }
  bool inhibitRequested=false;
  void otaStatus(){auto r=esp_ota_get_running_partition();auto n=esp_ota_get_next_update_partition(nullptr);Serial.printf("OTA slots running=%s next=%s\n",r?r->label:"?",n?n->label:"?");ota.printStatus();installer.status();Serial.printf("SYSTEM_STATE=%s journal_phase=%u target_build=%lu ota_result=%s event_pending=%d event_storage_fault=%d\n",systemName(),journal.phase,(unsigned long)journal.build,otaResult,event.token!=0,eventStorageFault);}
  bool standbyIdle(){auto s=zaf.getStatus();return s.valid&&s.powerKnown&&!s.powerOn&&!s.relayReported&&!zaf.isBusy();}
  // Explicit local bench provisioning only; never infer physical isolation from stale status.
  bool benchProvisionAllowed(){auto st=zaf.getStatus();return !strcmp(diagDevice,"AWG2")&&!nativeStatusSeen&&!st.valid&&recovery.state==RecoveryInhibit::WAIT_STATUS&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!fanTestActive&&!hx.busy()&&!zaf.isArmed()&&!zaf.isBusy()&&!zaf.txMuted()&&!fan.active()&&!fanArmed;}
  void serviceMqttCommand(){
    if(!mqtt)return;
    mqtt->suspend(maintenance||bootPending);
    AwgMqttService::Request r{};
    if(mqtt->take(r,maintenance||bootPending)){
      // Same dispatcher and all existing recovery/ownership/actuator guards.
      command(awgmqtt::name(r.cmd));mqtt->finish(r,true);
    }
  }
  void publishMqtt(){
    if(!mqtt||!mqtt->active()||millis()-lastMqtt<500)return;
    lastMqtt=millis();AwgMqttService::Snapshot s{};s.at=lastMqtt;s.valid=true;s.blocked=maintenance||bootPending;
    auto z=zaf.getStatus();auto i=controlInput();bool known=z.valid&&z.powerKnown;
    snprintf(s.text,sizeof s.text,"DEVICE=%s VERSION=%s BUILD=%lu CORE=0.9.6 uptime_ms=%lu system=%s auto=%s fault=%s recovery=%s equipment_known=%d power=%d relay=%d inhibited=%d lockout=%d armed=%d busy=%d tx_muted=%d fan=%d mode=%d status_age_ms=%lu auto_pending=%d sensor_bad_mask=%u inlet_c=%.2f rh=%.2f evap_c=%.2f hot_c=%.2f heap=%lu min_heap=%lu largest_internal=%lu max_loop_us=%lu ota_state=%u ota_candidate=%lu ota_http=%d ota_result=%s",
      diagDevice,firmwareVersion,(unsigned long)firmwareBuild,(unsigned long)lastMqtt,systemName(),AutoAWGPolicy::name(control.state),AutoAWGPolicy::reason(control.fault),RecoveryInhibit::name(recovery.state),
      int(known),known?int(z.powerOn):-1,known?int(z.relayReported):-1,known?int(z.inhibited):-1,known?int(z.lockout):-1,int(zaf.isArmed()),int(zaf.isBusy()),int(zaf.txMuted()),known?int(z.fanSpeed):-1,known?int(z.mode):-1,(unsigned long)z.ageMs,int(autoEnablePending),unsigned(i.sensorBadMask),
      (i.sensorBadMask&1)?NAN:i.air,(i.sensorBadMask&2)?NAN:i.rh,(i.sensorBadMask&4)?NAN:i.evap,(i.sensorBadMask&8)?NAN:i.hot,(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap(),(unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned long)maxLoop,unsigned(ota.stateCode()),(unsigned long)ota.candidateBuild(),ota.lastHttp(),otaResult);
    mqtt->publish(s);
  }
  void mqttCommand(const char* c){
    if(!strcmp(c,"status")){if(mqtt)mqtt->status();else Serial.println("MQTT unavailable");return;}
    if(!strcmp(c,"off")){if(mqtt)mqtt->off();Serial.println("MQTT disabled until reboot; equipment state unchanged");return;}
    bool safe=(standbyIdle()&&recovery.ready()&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!fanTestActive&&!hx.busy())||benchProvisionAllowed();
    if(!safe){Serial.println("MQTT config rejected: confirmed standby or isolated AWG2 bench required");return;}
    bool ok=false;
    if(!strncmp(c,"configure ",10))ok=AwgMqttService::configure(diagDevice,c+10);
    else if(!strcmp(c,"clear")){ok=AwgMqttService::clear(diagDevice);if(ok&&mqtt)mqtt->off();}
    if(ok)Serial.println("MQTT configuration saved; reset to apply");
    else Serial.println("MQTT config rejected; mqtt configure USER PASSWORD | mqtt clear");
  }
  void publishLan(){
    if(!lan||millis()-lastLan<500)return;lastLan=millis();
    lanproto::Sample s{};s.at=lastLan;s.valid=true;
    auto z=zaf.getStatus();
    s.equipmentKnown=z.valid&&z.powerKnown;
    s.fault=failedMaintenance||recovery.state==RecoveryInhibit::FAILED||control.state==AutoAWGPolicy::FAULT||zaf.txMuted();
    s.standby=standbyIdle()&&recovery.ready()&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!fanTestActive&&!hx.busy()&&!zaf.isArmed()&&!fan.active();
    if(inlet.temperature.fresh(6000)){float v=corrected(inlet.temperature,TemperatureOffsets::INLET);if(isfinite(v)&&v>=-60&&v<=100)s.temp10=int32_t(lroundf(v*10));}
    if(inlet.humidity.fresh(6000)){float v=inlet.humidity.value;if(isfinite(v)&&v>=0&&v<=100)s.rh10=int32_t(lroundf(v*10));}
    if(hx.calibrated()&&hx.grams.fresh(6000)){float g=hx.grams.value;if(isfinite(g)&&g>=-1000000&&g<=1000000)s.hxGrams=int32_t(lroundf(g));}
    auto temp=[&](const Reading& r,unsigned ch)->int32_t {if(!r.fresh(6000))return lanproto::MISSING;float v=corrected(r,ch);return isfinite(v)&&v>=-100&&v<=150?int32_t(lroundf(v*10)):lanproto::MISSING;};
    s.outlet10=temp(outlet.temperature,TemperatureOffsets::OUTLET);
    if(outlet.humidity.fresh(6000)&&isfinite(outlet.humidity.value)&&outlet.humidity.value>=0&&outlet.humidity.value<=100)s.outletRh10=int32_t(lroundf(outlet.humidity.value*10));
    s.evap10=temp(tmp.readings[0],TemperatureOffsets::EVAP);s.comp10=temp(tmp.readings[1],TemperatureOffsets::HOT);s.earth10=temp(tmp.readings[2],TemperatureOffsets::EARTH);
    if(s.temp10!=lanproto::MISSING&&s.rh10>0&&s.rh10<=1000){float t=corrected(inlet.temperature,TemperatureOffsets::INLET),g=logf(inlet.humidity.value/100.f)+17.62f*t/(243.12f+t);float d=243.12f*g/(17.62f-g);if(isfinite(d)&&d>=-100&&d<=100)s.dew10=int32_t(lroundf(d*10));}
    s.rssi=network.signalDbm();
    if(!z.valid||!z.powerKnown)s.standby=false;
    lan->publish(s);
  }
  void lanCommand(unsigned d,const char* c,bool bench=false){
    if(!lan){Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN unavailable\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild);return;}
    if(!strcmp(c,"status")){lan->status();return;}
    bool safe=standbyIdle()&&recovery.ready()&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!fanTestActive&&!hx.busy()&&!zaf.isArmed()&&!fan.active();
    bool ok=false;if(bench?benchProvisionAllowed():safe){if(!strcmp(c,"clear"))ok=lan->clear(d);else if(!strncmp(c,"peer ",5)){char ip[16],key[65],extra;if(sscanf(c+5,"%15s %64s %c",ip,key,&extra)==2)ok=lan->configure(d,ip,key);memset(key,0,sizeof key);}}
    Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN_CONFIG %s\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild,ok?"QUEUED; wait for SAVED":"REJECTED; standby or explicit isolated bench provisioning and valid syntax required");
  }
  bool cloudSample(bool test){
    CloudSample s{};s.uptime=millis();s.systemState=systemCode();s.otaState=ota.stateCode();for(auto& v:s.values)v=NAN;
    auto put=[&](int i,const Reading& r){if(r.fresh(6000))s.values[i]=r.value;};
    auto putTemp=[&](int i,const Reading& r,unsigned channel){if(r.fresh(6000))s.values[i]=corrected(r,channel);};
    putTemp(0,inlet.temperature,TemperatureOffsets::INLET);put(1,inlet.humidity);putTemp(2,outlet.temperature,TemperatureOffsets::OUTLET);put(3,outlet.humidity);
    if(isfinite(s.values[0])&&s.values[1]>0&&s.values[1]<=100){float t=s.values[0],g=logf(s.values[1]/100.f)+17.62f*t/(243.12f+t);s.values[4]=243.12f*g/(17.62f-g);}
    for(int i=0;i<3;++i)putTemp(5+i,tmp.readings[i],unsigned(i));
    if(wirePins.jfan>=0)for(int i=3;i<6;++i)put(5+i,earth.readings[i]);
    if(hx.health.valid&&millis()-hx.health.lastGood<=3000)s.values[11]=hx.raw;
    if(hx.calibrated())put(12,hx.grams);
    auto z=zaf.getStatus();if(z.valid){if(z.powerKnown)s.values[13]=z.powerOn;s.values[14]=z.relayReported;s.values[15]=z.inhibited;s.values[16]=z.lockout;s.values[17]=z.permission;if(z.fanSpeed>=0)s.values[18]=z.fanSpeed;s.values[19]=z.ageMs;}
    if(fan.available()&&fan.active())s.values[20]=fan.duty();s.values[21]=ESP.getFreeHeap();s.values[22]=ESP.getMinFreeHeap();
    return sheets.enqueue(s,test);
  }
  void memoryStatus(){
    Serial.printf("STACK free_bytes net=%lu cloud=%lu poll=%lu installer=%lu loop=%lu\n",(unsigned long)network.stackFree(),(unsigned long)sheets.stackFree(),(unsigned long)ota.stackFree(),(unsigned long)installer.stackFree(),(unsigned long)uxTaskGetStackHighWaterMark(nullptr));
    const auto* running=esp_ota_get_running_partition();const auto* next=esp_ota_get_next_update_partition(nullptr);
    Serial.printf("MEM flash=%lu sketch=%lu running_slot=%lu next_ota_slot=%lu heap=%lu min_heap=%lu largest_internal=%lu\n",(unsigned long)ESP.getFlashChipSize(),(unsigned long)ESP.getSketchSize(),(unsigned long)(running?running->size:0),(unsigned long)(next?next->size:0),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap(),(unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
  }
  void printReading(const char* name,const Reading& r){
    Serial.printf("%s: ",name);if(r.fresh(6000))Serial.printf("%.3f",r.value);else Serial.print("UNAVAILABLE");
    Serial.printf(" | OK=%lu FAIL=%lu\n",(unsigned long)r.health.ok,(unsigned long)r.health.fail);
  }
  void printTemperature(const char* name,const Reading& r,unsigned channel){
    Serial.printf("%s: ",name);if(r.fresh(6000))Serial.printf("%.3f (raw=%.3f offset=%+.3f)",corrected(r,channel),r.value,temperatureOffsets.values[channel]);else Serial.print("UNAVAILABLE");Serial.printf(" | OK=%lu FAIL=%lu\n",(unsigned long)r.health.ok,(unsigned long)r.health.fail);
  }
  void sensorReport(){
    Serial.printf("\n--- AWG uptime=%lu ms ---\n",(unsigned long)millis());
    printTemperature("SHT_INLET_C",inlet.temperature,TemperatureOffsets::INLET);printReading("SHT_INLET_RH",inlet.humidity);
    printTemperature("SHT_OUTLET_C",outlet.temperature,TemperatureOffsets::OUTLET);printReading("SHT_OUTLET_RH",outlet.humidity);
    for(int i=0;i<3;i++)printTemperature(roleName(Role(i)),tmp.readings[i],unsigned(i));
    if(wirePins.jfan>=0){for(int i=3;i<6;i++)printReading(roleName(Role(i)),earth.readings[i]);}else Serial.println("JFAN: DISABLED");
    if(inlet.temperature.fresh(6000)&&inlet.humidity.fresh(6000)&&inlet.humidity.value>0&&inlet.humidity.value<=100){
      float t=corrected(inlet.temperature,TemperatureOffsets::INLET),g=logf(inlet.humidity.value/100.f)+17.62f*t/(243.12f+t);
      Serial.printf("INLET_DEW_POINT_C: %.3f\n",243.12f*g/(17.62f-g));
    }else Serial.println("INLET_DEW_POINT_C: UNAVAILABLE");
    if(hx.health.valid&&millis()-hx.health.lastGood<=3000)Serial.printf("HX_RAW: %ld\n",hx.raw);else Serial.println("HX_RAW: UNAVAILABLE");
    if(hx.calibrated())printReading("HX_GRAMS",hx.grams);else Serial.println("HX_GRAMS: UNCALIBRATED");
    Serial.printf("HX_JOB: %s\n",hx.busy()?"BUSY":"IDLE");
    if(!fan.available())Serial.println("PWM_FAN: DISABLED");
    else if(fan.active())Serial.printf("PWM_FAN: GPIO duty=%u%% (not measured speed)\n",fan.duty());
    else Serial.println("PWM_FAN: RELEASED (physical fan state unconfirmed)");
    Serial.println("TIPPING BUCKET: DISABLED");
  }
  void report(){Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild);sensorReport();printAWGControl();sd.status(sdBootEnabled);
    zaf.printStatus();
    network.printWifi();network.printTime();sheets.printStatus();otaStatus();
  }
  void serviceDiag(){
    switch(diagStep++){
      case 1: Serial.printf("===== SUELO DIAGNOSTICS BEGIN =====\nDEVICE=%s VERSION=%s BUILD=%lu CORE=0.9.6 RESET=%d UPTIME_MS=%lu\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild,int(esp_reset_reason()),(unsigned long)millis());break;
      case 2: sensorReport();break;
      case 3: zaf.printStatus();hx.printStatus();break;
      case 9: printAWGControl();break;
      case 4: Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu SD_PINS cs=%d clk=%d mosi=%d miso=%d tip=%d\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild,wirePins.sdCs,wirePins.sdClk,wirePins.sdMosi,wirePins.sdMiso,wirePins.tip);sd.status(sdBootEnabled);break;
      case 5: sheets.printStatus();break;
      case 6: network.printWifi();network.printTime();break;
      case 7: otaStatus();break;
      case 8: memoryStatus();break;
      case 10: if(lan)lan->status();if(mqtt)mqtt->status();break;
      default: Serial.printf("SERIAL commands=%lu overflow=%lu max_loop_us=%lu\n===== SUELO DIAGNOSTICS END =====\n",(unsigned long)commandCount,(unsigned long)overflowCount,(unsigned long)maxLoop);diagStep=0;lastDiag=millis();break;
    }
  }
  void help(){Serial.println(
    "Commands (newline): help, status, diag [on/off], log quiet/normal/debug, inventory, telemetry on/off | telemetry interval SECONDS\n"
    "auto on/off/status/config/limits/save | auto set KEY VALUE\n"
    "auto earth off/0..100/reset/status (raw PWM; volatile)\n"
    "sensor offset ROLE VALUE | sensor offsets | sensor save\n"
    "auto fan low/med/high/reset | auto drain [on/off] | auto defrost\n"
    "test fan start/status/stop/results (60 min, inhibited fan-only test)\n"
    "bind ROLE ROM, unbind ROLE, tare, cal GRAMS\n"
    "mqtt status | configure USER PASSWORD | clear | off (local only; configure/clear in standby; reboot to apply)\n"
    "wifi status | reconnect | ssid VALUE | password VALUE | save | clear; time status | sync\n"
    "wifi save/clear: confirmed standby only; reset via USB EN to apply. No credential echo.\n"
    "AWG2 isolated bench ONLY: bench wifi save | bench lan peer IP KEY | bench health peer IP KEY (or clear). Physically disconnect ZAFRO and disable SUP recovery.\n"
    "sheets status | url VALUE | key VALUE | save | on | off | test\n"
    "ota status | check | update | cancel | acknowledge | event clear (on demand only)\n"
    "sd status | info | mount | unmount | test | files | stress | on | off\n"
    "sync status | now (request journal replay); sheets off pauses uploads, not SD logging\n"
    "hx status | hx clear; tare/cal require confirmed standby; memory; version\n"
    "AWG LAN: health peer IP KEY | health status | health clear | lan peer IP KEY | lan status | lan clear (local standby only)\n"
    "zaf arm | disarm | status | stats | raw on | raw off\n"
    "zaf power on | off | toggle\n"
    "zaf comp inhibit | release\n"
    "zaf fan low | med | high | cycle\n"
    "zaf mode dry | basement | living | continuous | cycle\n"
    "fan arm | fan 0..100 | fan release (AWG1 raw GPIO duty, held)\n"
    "stop (AUTO: inhibit then manual, fans retained; MANUAL: request ZAFRO standby; NOT emergency stop)\n"
    "Light and direct Auto Humidity commands intentionally omitted.");}
  static int parseRole(const char* n){for(int i=0;i<6;i++)if(!strcmp(n,roleName(Role(i))))return i;return -1;}
  static bool parseROM(const char* s,uint8_t* rom){if(strlen(s)!=23)return false;for(int i=0;i<8;i++){unsigned v;char c[3]={s[i*3],s[i*3+1],0};if(!isxdigit((unsigned char)c[0])||!isxdigit((unsigned char)c[1])||(i<7&&s[i*3+2]!='-')||sscanf(c,"%x",&v)!=1)return false;rom[i]=v;}return true;}
  void accepted(bool ok){Serial.println(ok?"REQUEST ACCEPTED; verify status/ACK":"REJECTED: check arming, fresh status, power and pending command");}
  void zafCommand(const char* c){
    if(!strcmp(c,"arm")){Serial.println(zaf.arm()?"ZAF ARMED (manual commands)":"ZAF ARM REJECTED: need fresh known status and idle command queue");return;}
    if(!strcmp(c,"disarm")){zaf.disarm();Serial.println("ZAF DISARMED; equipment NOT necessarily off; heartbeat continues");return;}
    if(!strcmp(c,"status")||!strcmp(c,"stats")){zaf.printStatus();return;}
    if(!strcmp(c,"raw on")){zaf.setRawLoggingEnabled(true);return;}
    if(!strcmp(c,"raw off")){zaf.setRawLoggingEnabled(false);return;}
    if(!strcmp(c,"power on"))accepted(!hx.busy()&&zaf.setPower(true));
    else if(!strcmp(c,"power off"))accepted(zaf.setPower(false));
    else if(!strcmp(c,"power toggle"))accepted(!hx.busy()&&zaf.togglePower());
    else if(!strcmp(c,"comp inhibit"))accepted(zaf.inhibitCompressor());
    else if(!strcmp(c,"comp release"))accepted(zaf.releaseCompressor());
    else if(!strcmp(c,"fan low"))accepted(zaf.setFanSpeed(0));
    else if(!strcmp(c,"fan med"))accepted(zaf.setFanSpeed(1));
    else if(!strcmp(c,"fan high"))accepted(zaf.setFanSpeed(2));
    else if(!strcmp(c,"fan cycle"))accepted(zaf.cycleFanSpeed());
    else if(!strcmp(c,"mode dry"))accepted(zaf.setMode(2));
    else if(!strcmp(c,"mode basement"))accepted(zaf.setMode(4));
    else if(!strcmp(c,"mode living"))accepted(zaf.setMode(8));
    else if(!strcmp(c,"mode continuous"))accepted(zaf.setMode(16));
    else if(!strcmp(c,"mode cycle"))accepted(zaf.cycleMode());
    else Serial.println("Unknown ZAF command; type help");
  }
  void command(const char* line){
    Serial.printf("CMD seq=%lu uptime_ms=%lu\n",(unsigned long)++commandCount,(unsigned long)millis());
    if((maintenance||bootPending)&&strcmp(line,"ota status")&&strcmp(line,"memory")&&strcmp(line,"zaf status")&&strcmp(line,"zaf stats")&&strcmp(line,"serial stats")&&strcmp(line,"telemetry off")&&strcmp(line,"sd status")&&strcmp(line,"diag")){Serial.println("OTA maintenance: command locked; physical disconnect if needed");return;}
    if(failedMaintenance&&(!strcmp(line,"zaf comp release")||!strcmp(line,"zaf power on")||!strcmp(line,"zaf power toggle"))){Serial.println("OTA failure latch; inspect and acknowledge first");return;}
    if(!recovery.ready()&&(!strcmp(line,"zaf comp release")||!strcmp(line,"zaf power on")||!strcmp(line,"zaf power toggle"))){Serial.println("Recovery inhibition not confirmed; inspect diag before enabling compressor");return;}
    if(autoEnablePending&&(!strcmp(line,"auto off")||!strcmp(line,"stop"))){autoEnableCancelled=true;Serial.println("AUTO activation cancellation requested; inhibition will complete");return;}
    if(fanTestActive||autoEnablePending){bool readOnly=!strcmp(line,"diag")||!strcmp(line,"diag on")||!strcmp(line,"diag off")||!strcmp(line,"auto status")||!strcmp(line,"zaf status")||!strcmp(line,"zaf stats")||!strcmp(line,"memory")||!strcmp(line,"ota status")||!strcmp(line,"test fan status")||!strcmp(line,"test fan results")||!strcmp(line,"test fan stop");if(!readOnly){Serial.println("Exclusive commissioning/activation operation in progress; use physical disconnect if needed");return;}}
    // Exclusive supervisor ownership of actuator commands and sensor configuration.
    if(control.owned()&&((!strncmp(line,"zaf ",4)&&strcmp(line,"zaf status")&&strcmp(line,"zaf stats")&&strcmp(line,"zaf raw on")&&strcmp(line,"zaf raw off"))||!strncmp(line,"fan ",4)||!strncmp(line,"bind ",5)||!strncmp(line,"unbind ",7)||!strcmp(line,"tare")||!strcmp(line,"hx tare")||!strncmp(line,"cal ",4)||!strcmp(line,"hx clear"))){Serial.println("AUTO owns actuators and sensor configuration; auto off first");return;}
    if(!strncmp(line,"mqtt ",5))mqttCommand(line+5);
    else if(!strcmp(line,"bench wifi save"))Serial.println(benchProvisionAllowed()&&network.saveCredentials()?"WiFi saved; reset to apply":"Bench WiFi save rejected");
    else if(!strncmp(line,"bench lan ",10))lanCommand(1,line+10,true);
    else if(!strncmp(line,"bench health ",13))lanCommand(0,line+13,true);
    else if(!strncmp(line,"health ",7))lanCommand(0,line+7);
    else if(!strncmp(line,"lan ",4))lanCommand(1,line+4);
    else if(!strncmp(line,"test fan ",9))fanTestCommand(line+9);
    else if(!strncmp(line,"auto ",5))awgCommand(line+5);
    else if(!strncmp(line,"sensor ",7))sensorCommand(line+7);
    else if(!strcmp(line,"help"))help();
    else if(!strcmp(line,"status"))report();
    else if(!strcmp(line,"diag")){if(!diagStep)diagStep=1;}
    else if(!strcmp(line,"diag on")){diagPeriodic=true;if(!diagStep)diagStep=1;Serial.println("Periodic diagnostics ON");}
    else if(!strcmp(line,"diag off")){diagPeriodic=false;Serial.println("Periodic diagnostics OFF");}
    else if(!strcmp(line,"log quiet")){serviceLogLevel().store(0);Serial.println("Service log QUIET");}
    else if(!strcmp(line,"log normal")){serviceLogLevel().store(1);Serial.println("Service log NORMAL");}
    else if(!strcmp(line,"log debug")){serviceLogLevel().store(2);Serial.println("Service log DEBUG");}
    else if(!strcmp(line,"telemetry on")){setTelemetry(true);}
    else if(!strcmp(line,"telemetry off")){setTelemetry(false);}
    else if(!strncmp(line,"telemetry interval ",19)){char* end=nullptr;const char* arg=line+19;unsigned long sec=strtoul(arg,&end,10);if(end==arg||*end||sec<2||sec>3600)Serial.println("Telemetry interval rejected: 2..3600 seconds");else{serialIntervalMs=uint32_t(sec)*1000;Serial.printf("Telemetry interval %lu s (RAM only)\n",sec);}}
    else if(!strcmp(line,"serial probe 0123456789 ABC xyz"))Serial.println("SERIAL_PROBE PASS");
    else if(!strcmp(line,"memory"))memoryStatus();
    else if(!strcmp(line,"serial stats"))Serial.printf("SERIAL commands=%lu overflow=%lu max_loop_us=%lu rx_bytes=%lu invalid_bytes=%lu invalid_lines=%lu probe_matches=%lu\n",(unsigned long)commandCount,(unsigned long)overflowCount,(unsigned long)maxLoop,(unsigned long)serialInput.bytes,(unsigned long)serialInput.invalidBytes,(unsigned long)serialInvalidLines,(unsigned long)serialInput.probeMatches);
    else if(!strcmp(line,"ota status"))otaStatus();
    else if(!strcmp(line,"ota update"))requestOta(true);
    else if(!strcmp(line,"ota event clear")){if(!maintenance&&!bootPending&&clearEvent())Serial.println("OTA event discarded explicitly");else Serial.println("OTA event clear rejected");}
    else if(!strcmp(line,"ota acknowledge")){if(!maintenance&&!bootPending&&safeOta()){if(journal.magic==0x4f544101&&!saveOta(4)){Serial.println("OTA acknowledge failed: journal write");return;}installer.clear();failedMaintenance=false;Serial.println("OTA failure acknowledged; compressor not released");}else Serial.println("OTA acknowledge rejected");}
    else if(!strcmp(line,"ota check"))requestOta(false);
    else if(!strcmp(line,"ota cancel")){if(otaRequestPending){ota.cancelOnce();otaRequestPending=false;otaResult="CANCELLED";}Serial.println("OTA pending request cancelled; in-flight check may finish without install");}
    else if(!strcmp(line,"sync status"))sheets.printSyncStatus();
    else if(!strcmp(line,"sync now"))Serial.println(sheets.syncNow()?"SYNC replay requested":"SYNC not configured or reset required");
    else if(!strcmp(line,"sheets status"))sheets.printStatus();
    else if(!strncmp(line,"sheets url ",11))Serial.println(sheets.stageUrl(line+11)?"Sheets URL staged":"Sheets URL rejected");
    else if(!strncmp(line,"sheets key ",11))Serial.println(sheets.stageKey(line+11)?"Sheets key staged":"Sheets key rejected");
    else if(!strcmp(line,"sheets save"))Serial.println(standbyIdle()&&!hx.busy()&&!sheets.enabled()&&sheets.save()?"Sheets saved; reset to apply":"Rejected: standby, Sheets off, valid configuration required");
    else if(!strcmp(line,"sheets on")){if(sheets.enable()){if(!sdBootEnabled)lastCloud=millis()-60000;Serial.println(savePreference("sheetson",true)?"Sheets ON (persistent)":"Sheets ON (RAM only: NVS save failed)");}else Serial.println("Sheets not configured or reset required");}
    else if(!strcmp(line,"sheets off")){sheets.disable();Serial.println(savePreference("sheetson",false)?"Sheets OFF (persistent); SD logging continues if enabled; in-flight request may finish":"Sheets OFF (RAM only: NVS save failed)");}
    else if(!strcmp(line,"sheets test"))Serial.println(cloudSample(true)?"Sheets test queued":"Sheets test rejected: check config or SD enablement and queue");
    else if(!strcmp(line,"hx status"))hx.printStatus();
    else if(!strcmp(line,"hx clear"))Serial.println(standbyIdle()&&hx.clear()?"HX saved calibration cleared":"Rejected: need standby, idle HX, and NVS");
    else if(!strncmp(line,"wifi ssid ",10))Serial.println(network.stageSSID(line+10)?"SSID staged":"SSID rejected");
    else if(!strncmp(line,"wifi password ",14))Serial.println(network.stagePassword(line+14)?"Password staged":"Password rejected");
    else if(!strcmp(line,"wifi save"))Serial.println(standbyIdle()&&!hx.busy()&&network.saveCredentials()?"WiFi saved; reset to apply":"Rejected: check standby, credentials, HX and NVS");
    else if(!strcmp(line,"wifi clear"))Serial.println(standbyIdle()&&!hx.busy()&&network.clearCredentials()?"WiFi override cleared; reset to use build fallback":"Rejected: check standby, HX and NVS");
    else if(!strcmp(line,"wifi status"))network.printWifi();
    else if(!strcmp(line,"wifi reconnect"))Serial.println(network.reconnect()?"WiFi reconnect requested":"WiFi unavailable; check private config");
    else if(!strcmp(line,"time status"))network.printTime();
    else if(!strcmp(line,"time sync"))Serial.println(network.sync()?"NTP sync requested":"NTP request rejected: WiFi not connected");
    else if(!strcmp(line,"version"))Serial.printf("DEVICE=%s VERSION=%s BUILD=%lu CORE=0.9.6 | on-demand OTA\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild);
    else if(!strncmp(line,"zaf ",4))zafCommand(line+4);
    else if(!strcmp(line,"stop")&&control.owned()){control.stop(millis());Serial.println("AUTO stop requested: inhibit compressor; fans retained");}
    else if(!strcmp(line,"stop")){accepted(zaf.requestStandby());Serial.println("Verify standby and relay OFF; PWM unchanged. Use physical disconnect if required.");}
    else if(!strcmp(line,"fan arm")){fanArmed=fan.available();Serial.println(fanArmed?"PWM ARMED: verify polarity and airflow; raw duty only":"PWM unavailable");}
    else if(!strcmp(line,"fan release")){
      auto st=zaf.getStatus();
      if(!st.valid||!st.powerKnown||st.powerOn)Serial.println("Release rejected: confirm ZAFRO standby first");
      else{fan.release();fanArmed=false;Serial.println("PWM released; actual fan state unconfirmed");}
    }
    else if(!strncmp(line,"fan ",4)){
      char* end;long pct=strtol(line+4,&end,10);
      if(end==line+4||*end||pct<0||pct>100||!fanArmed)Serial.println("Rejected: fan arm first; raw duty 0..100");
      else if(fan.manualDuty((unsigned)pct))Serial.printf("GPIO PWM duty=%ld%%; held until changed/released/reset\n",pct);
      else Serial.println("PWM request failed");
    }
    else if(!strcmp(line,"inventory")){Serial.println("JTMP:");tmp.printInventory(Serial);if(wirePins.jfan>=0){Serial.println("JFAN:");earth.printInventory(Serial);}else Serial.println("JFAN: DISABLED");}
    else if(!strcmp(line,"tare")||!strcmp(line,"hx tare"))Serial.println(standbyIdle()&&hx.tare()?"Tare started":"Rejected: confirmed standby and idle HX required");
    else if(!strncmp(line,"cal ",4)){char* end;float g=strtof(line+4,&end);Serial.println(end!=line+4&&*end==0&&standbyIdle()&&hx.calibrate(g)?"Calibration started":"Rejected");}
    else if(!strncmp(line,"sd ",3))sdCommand(line+3);
    else if(!strncmp(line,"bind ",5)){
      char role[32],romText[32],extra;uint8_t rom[8];int i=-1;
      if(sscanf(line+5,"%31s %31s %c",role,romText,&extra)==2&&(i=parseRole(role))>=0&&(i<3||wirePins.jfan>=0)&&parseROM(romText,rom)&&(i<3?tmp:earth).observed(rom)&&registry.assign(Role(i),i<3?Bus::JTMP:Bus::JFAN,rom))Serial.println("Saved; applies on next scan");else Serial.println("Rejected: verify role, ROM, bus, inventory and uniqueness");
    }
    else if(!strncmp(line,"unbind ",7)){int i=parseRole(line+7);Serial.println(i>=0&&registry.clear(Role(i))?"Factory aliases restored":"Rejected");}
    else Serial.printf("Unknown command; type help (length=%u, rx_bytes=%lu, invalid_bytes=%lu)\n",unsigned(strlen(line)),(unsigned long)serialInput.bytes,(unsigned long)serialInput.invalidBytes);
  }
  // Process at most one full line per loop so protocol servicing is not starved.
  void commands(){
    unsigned budget=100;
    while(budget--&&Serial.available()){
      auto result=serialInput.feed(Serial.read());
      if(result==SerialCommandBuffer::NONE)continue;
      if(result==SerialCommandBuffer::READY){command(serialInput.text);}
      else if(result==SerialCommandBuffer::OVERFLOW){++overflowCount;Serial.println("Command too long; discarded");}
      else {++serialInvalidLines;Serial.println("SERIAL invalid byte(s); line discarded");}
      serialInput.clear();return;
    }
  }
};
} // namespace suelo
