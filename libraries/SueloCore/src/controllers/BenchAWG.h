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
#include "SerialCommandBuffer.h"
#include "AwgWaterAccounting.h"
#include "../services/AwgPump.h"
namespace suelo {
struct AWGPins {int sda,scl,jtmp,hxDat,hxClk,sdCs,sdClk,sdMosi,sdMiso,zafTx,zafRx;};
// Supervised autonomous control; always boots in manual mode.
class BenchAWG {
  class CommandConsole : public Print {
    AwgMqttService* bridge=nullptr;
    bool capturing=false,diagnostic=false;
    char buffer[360]{};
    size_t used=0;
    void send(){
      if(!used)return;
      buffer[used]=0;
      if(bridge&&capturing&&!bridge->reply(buffer,diagnostic))
        Serial.println("MQTT_REPLY_OVERFLOW: check mqtt status; incomplete command output");
      used=0;buffer[0]=0;
    }
  public:
    void attach(AwgMqttService* p){bridge=p;}
    void capture(bool diag){send();capturing=true;diagnostic=diag;}
    void finish(){send();capturing=false;}
    bool active()const{return capturing;}
    size_t write(uint8_t c)override{
      Serial.write(c);
      if(capturing){
        if(used>=sizeof(buffer)-1)send();
        buffer[used++]=char(c);
        if(c=='\n')send();
      }
      return 1;
    }
    size_t write(const uint8_t* bytes,size_t len)override{
      Serial.write(bytes,len);
      if(capturing)for(size_t i=0;i<len;++i){
        if(used>=sizeof(buffer)-1)send();
        buffer[used++]=char(bytes[i]);
        if(bytes[i]=='\n')send();
      }
      return len;
    }
    int available(){return Serial.available();}
    int read(){return Serial.read();}
  };
  CommandConsole console;
public:
  void begin(const AWGPins& p,const char* id,const char* version=OTAConfig::VERSION,uint32_t build=OTAConfig::BUILD,bool enableLan=false,bool defaultSdOn=true){
    firmwareVersion=version;firmwareBuild=build;
    wirePins=p;snprintf(diagDevice,sizeof diagDevice,"%s",id);
    if(!registry.load(id))console.println("Registry persistence unavailable");
    wireRetry=millis()-2000;
    tmp.begin(p.jtmp,Bus::JTMP,registry);
    hx.begin(p.hxDat,p.hxClk,id);
    zaf.begin(p.zafTx,p.zafRx);
    if(!network.begin(id))console.println("Connectivity initialization failed");
    if(!HttpsTransport::begin())console.println("Shared HTTPS lease initialization failed");
    if(!sheets.begin(id,network,sd,p.sdCs>=0,firmwareVersion,firmwareBuild))console.println("Sheets initialization failed");
    ota.enable(false); // AWG is command-driven only.
    if(!ota.begin(id,network,firmwareVersion,firmwareBuild))console.println("OTA check worker initialization failed");
    installerReady=installer.begin(); restoreOta(id);restoreWater();pump.begin(id);
    restoreServicePreferences(defaultSdOn);restoreAWGConfig();restoreTemperatureOffsets();
    if(p.sdCs>=0){if(!sd.begin(p.sdCs,p.sdClk,p.sdMosi,p.sdMiso))console.println("SD worker unavailable");else if(sdBootEnabled)sd.request(SdService::MOUNT);}
    if(enableLan){lan=new(std::nothrow) AwgLanService;if(lan&&!lan->begin(id,firmwareVersion,firmwareBuild)){delete lan;lan=nullptr;}if(!lan)console.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN unavailable; control unaffected\n",id,firmwareVersion,(unsigned long)firmwareBuild);}
    if(enableLan){mqtt=new(std::nothrow) AwgMqttService;if(mqtt&&!mqtt->begin(id,firmwareVersion,firmwareBuild,network)){delete mqtt;mqtt=nullptr;}if(!mqtt)console.println("AWG MQTT unavailable; control unaffected");console.attach(mqtt);}
    sheets.setStorageEnabled(sdBootEnabled);if(sdBootEnabled)lastCloud=millis()-60000;
    console.printf("RESET reason=%d periodic_telemetry=%d\n",int(esp_reset_reason()),telemetry);
    console.printf("DEVICE=%s VERSION=%s BUILD=%lu CORE=0.10.21 | INTEGRATION CANDIDATE\n",id,firmwareVersion,(unsigned long)firmwareBuild);
    console.println("ZAF heartbeat automatic; no production request at boot. Native protection retained.");
    console.println("Keep compressor/mains/actuator power isolated for initial regression. Disarm is NOT shutdown.");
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
    if(lan){auto r=lan->take();if(r==lanproto::Request::START)requestStart("SUP1");else if(r==lanproto::Request::STOP)requestStop("SUP1");}
    if(zaf.pairPending())return;
    serviceOta();serviceBootHealth();serviceEvent();serviceOtaRequest();
    zaf.update(); if(zaf.pairPending())return;
    if(!wireReady&&millis()-wireRetry>=2000){
      wireRetry=millis();wireReady=Wire.begin(wirePins.sda,wirePins.scl,100000);
      if(wireReady)Wire.setTimeOut(50);
    }
    if(wireReady){if(!outletAddress&&millis()-shtRetry>=2000){shtRetry=millis();for(uint8_t a:{uint8_t(0x44),uint8_t(0x45)}){Wire.beginTransmission(a);if(Wire.endTransmission()==0){outletAddress=a;outlet.begin(Wire,a);console.printf("EXHAUST SHT address=0x%02X\n",a);break;}}}if(outletAddress)outlet.update();}
    zaf.update();if(zaf.pairPending())return;
    tmp.update();zaf.update();if(zaf.pairPending())return;
    hx.update(calibrationAllowed());zaf.update();if(zaf.pairPending())return;
    serviceProduction();serviceAWG();trackOperating();serviceWaterAccounting();
    const bool weightReady=hx.calibrated()&&!hx.busy()&&hx.grams.fresh(3000)&&isfinite(hx.grams.value);
    const bool baselineReady=weightReady&&water.baselineGrams!=INT32_MIN&&water.pendingGrams==INT32_MIN&&fabsf(hx.grams.value-water.baselineGrams)<25;
    pump.service(weightReady,hx.grams.value,baselineReady,maintenance||bootPending,[this](){return saveWater();});zaf.update();if(zaf.pairPending())return;
    publishLan();publishMqtt();
    if(!maintenance&&!bootPending&&sheets.samplingEnabled()&&millis()-lastCloud>=60000){lastCloud=millis();cloudSample(false);}
    if(diagPeriodic&&!diagStep&&millis()-lastDiag>=300000)diagStep=1;
    if(diagStep){
      // Each diagnostics stage is bounded; leave room for the whole stage before
      // printing. This is nonblocking, preserving the native heartbeat.
      if(console.active()&&mqtt&&mqtt->responseSpaces()<7)return;
      serviceDiag();if(!diagStep&&console.active())console.finish();return;
    }
    if(telemetry&&millis()-lastPrint>=serialIntervalMs){lastPrint=millis();report();}
  }
private:
  const char* firmwareVersion=OTAConfig::VERSION;uint32_t firmwareBuild=OTAConfig::BUILD;
  AwgLanService* lan=nullptr;uint32_t lastLan=0;
  AwgMqttService* mqtt=nullptr;uint32_t lastMqtt=0;
  AWGPins wirePins{};bool wireReady=false,telemetry=false;
  uint32_t wireRetry=0,shtRetry=0,lastPrint=0,lastDiag=0;uint8_t outletAddress=0;
  char diagDevice[12]{};uint8_t diagStep=0;bool diagPeriodic=false;
  SensorRegistry registry;SHT31Driver outlet;DS18B20Driver tmp;
  HX711Driver hx;ZAFRODriver zaf;ConnectivityService network;GoogleSheetsService sheets;OtaPollService ota; OtaInstaller installer;
  SdService sd; bool sdBootEnabled=false;
  bool installerReady=false,maintenance=false,requested=false,wasSheets=false,failedMaintenance=false;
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
  void printTemperatureOffsets(){for(unsigned i:{unsigned(TemperatureOffsets::EVAP),unsigned(TemperatureOffsets::HOT),unsigned(TemperatureOffsets::OUTLET)})console.printf("TEMP_OFFSET %s %+.3f C\n",TemperatureOffsets::name(i),temperatureOffsets.values[i]);}
  float corrected(const Reading& r,unsigned channel)const{return temperatureOffsets.apply(channel,r.value);}
  void sensorCommand(const char* c){
    if(!strcmp(c,"offsets")){printTemperatureOffsets();return;}
    auto z=zaf.getStatus();
    if(control.owned()||maintenance||bootPending||failedMaintenance||autoEnablePending||!recovery.ready()||!z.valid||!z.powerKnown||z.relayReported||zaf.isBusy()||(z.powerOn&&!z.inhibited)){console.println("Sensor configuration rejected: MANUAL, confirmed compressor off/inhibited required");return;}
    if(!strcmp(c,"save")){Preferences p;bool ok=false;if(p.begin(otaNs,false)){ok=p.putBytes("tempofs1",&temperatureOffsets,sizeof temperatureOffsets)==sizeof temperatureOffsets;p.end();}console.println(ok?"Temperature offsets saved":"Temperature offset save failed");return;}
    if(!strncmp(c,"offset ",7)){char role[32],v[32],extra;if(sscanf(c+7,"%31s %31s %c",role,v,&extra)!=2){console.println("sensor offset ROLE VALUE");return;}char* end;float value=strtof(v,&end);int i=TemperatureOffsets::channel(role);if((i!=TemperatureOffsets::EVAP&&i!=TemperatureOffsets::HOT&&i!=TemperatureOffsets::OUTLET)||end==v||*end||!temperatureOffsets.set(unsigned(i),value)){console.println("Sensor offset rejected: known role, finite -5..+5 C required");return;}printTemperatureOffsets();return;}
    console.println("sensor offset ROLE VALUE | sensor offsets | sensor save");
  }
  RecoveryInhibit recovery;
  bool recoveryArmed=false, nativeStatusSeen=false;
  void serviceRecovery(){
    if(maintenance||autoEnablePending||startPowerPending||stopPending)return;
    auto st=zaf.getStatus();bool valid=st.valid&&st.powerKnown;
    if(valid)nativeStatusSeen=true;
    // Owned AUTO handles temporary link loss itself; the boot/manual recovery
    // guard must not independently invalidate a running recovery sequence.
    if(control.owned())return;
    recovery.observeLoss(valid);
    auto before=recovery.state;
    auto a=recovery.tick(millis(),valid,st.powerOn,st.relayReported,st.inhibited,zaf.isBusy(),zaf.txMuted());
    if(a==RecoveryInhibit::INHIBIT){
      recoveryArmed=!zaf.isArmed();
      if((recoveryArmed&&!zaf.arm())||!zaf.inhibitCompressor()){recovery.reject();a=RecoveryInhibit::MUTE;}
    }
    if(a==RecoveryInhibit::MUTE){zaf.muteForFault();console.println("RECOVERY inhibition unconfirmed; verify physical shutdown; isolate and reset");}
    if(before!=recovery.state){
      console.printf("RECOVERY state=%s\n",RecoveryInhibit::name(recovery.state));
      if(recovery.ready()&&recoveryArmed){zaf.disarm();recoveryArmed=false;}
    }
  }
  AutoAWGPolicy::State lastControlState=AutoAWGPolicy::MANUAL;
  uint8_t lastSensorMask=0,lastSensorFaultMask=0;
  bool controlActionError=false,faultFanAttempted=false,faultRearmAttempted=false;
  AutoAWGPolicy::Action pendingControlAction=AutoAWGPolicy::NOTHING;int pendingControlFan=-1;AutoAWGPolicy::Action lastFailedAction=AutoAWGPolicy::NOTHING;
  void restoreAWGConfig(){Preferences p;if(p.begin(otaNs,true)){AutoAWGConfig c;if(p.getBytesLength("awcfg1")==sizeof c&&p.getBytes("awcfg1",&c,sizeof c)==sizeof c&&c.valid())control.cfg=c;p.end();}}
  AutoAWGPolicy::Input controlInput(){auto z=zaf.getStatus();AutoAWGPolicy::Input i{};i.rxFresh=z.valid;i.frameSeq=zaf.counters().goodFrames;i.valid=z.valid&&z.powerKnown;i.power=z.powerOn;i.relay=z.relayReported;i.inhibited=z.inhibited;i.permission=z.permission;i.lockout=z.lockout;i.armed=zaf.isArmed();i.busy=zaf.isBusy();i.mode=z.mode;i.fan=z.fanSpeed;
    i.evap=corrected(tmp.readings[0],TemperatureOffsets::EVAP);i.hot=corrected(tmp.readings[1],TemperatureOffsets::HOT);
    i.hotValid=tmp.readings[1].fresh(6000)&&isfinite(i.hot);if(i.hotValid)i.hot=fmaxf(i.hot,tmp.readings[1].value);
    if(!tmp.readings[0].fresh(6000)||!isfinite(i.evap))i.sensorBadMask|=4;
    if(!i.hotValid)i.sensorBadMask|=8;
    i.sensors=i.sensorBadMask==0;return i;}
  void printAWGConfig(){const auto& c=control.cfg;console.printf("AUTO_CONFIG frost_c=%.1f frost_s=%lu thaw_c=%.1f thaw_s=%lu max_defrost_s=%lu hot_c=%.1f min_off_s=%lu\n",c.frostC,(unsigned long)c.frostMs/1000,c.thawC,(unsigned long)c.thawMs/1000,(unsigned long)c.maxDefrostMs/1000,c.hotC,(unsigned long)c.minOffMs/1000);}
  static const char* actionName(AutoAWGPolicy::Action a){switch(a){case AutoAWGPolicy::INHIBIT:return "INHIBIT";case AutoAWGPolicy::RELEASE:return "RELEASE";case AutoAWGPolicy::CONTINUOUS:return "MODE_CONTINUOUS";case AutoAWGPolicy::SET_FAN:return "SET_FAN";case AutoAWGPolicy::MUTE:return "MUTE";case AutoAWGPolicy::REARM_NATIVE:return "REARM_NATIVE";case AutoAWGPolicy::POWER_ON:return "POWER_ON";default:return "NONE";}}
  static AutoAWGPolicy::Fault actionFault(AutoAWGPolicy::Action a){switch(a){case AutoAWGPolicy::CONTINUOUS:return AutoAWGPolicy::MODE;case AutoAWGPolicy::SET_FAN:return AutoAWGPolicy::FAN;case AutoAWGPolicy::INHIBIT:return AutoAWGPolicy::INHIBIT_TIMEOUT;case AutoAWGPolicy::POWER_ON:return AutoAWGPolicy::POWER;case AutoAWGPolicy::REARM_NATIVE:return AutoAWGPolicy::LINK;default:return AutoAWGPolicy::COMMAND;}}
  void printAWGControl(){auto now=millis();console.printf("AUTO state=%s fault=%s state_age_ms=%lu desired_fan=%d tx_muted=%d action_error=%d requested=%d qualify_ms=%lu off_verified=%d off_ms=%lu last_failed_action=%s fault_rearm_attempted=%d\n",AutoAWGPolicy::name(control.state),AutoAWGPolicy::reason(control.fault),(unsigned long)(now-control.entered),control.desiredFan,zaf.txMuted(),controlActionError,control.productionRequested(),(unsigned long)control.conditionMs(now),control.offVerified(),(unsigned long)control.offMs(now),actionName(lastFailedAction),faultRearmAttempted);console.printf("RECOVERY state=%s\n",RecoveryInhibit::name(recovery.state));console.printf("AUTO_NATIVE verify=%u verify_frames=%u verify_min_frames=%u verify_ms=%lu recovery_attempts=%u recovery_reason=%s restart_precaution=%d\n",unsigned(control.nativeVerify.kind),unsigned(control.nativeVerify.frames),unsigned(NativeVerify::minFrames),(unsigned long)NativeVerify::verifyMs,unsigned(control.recoveryAttempts),AutoAWGPolicy::reason(control.recoveryReason),control.restartPrecaution);console.printf("AUTO_SENSORS bad_mask=%u last_fault_mask=%u\n",unsigned(controlInput().sensorBadMask),unsigned(lastSensorFaultMask));console.printf("AUTO_AIRFLOW override=%d periodic=%d drain_phase=%u drain_confirmed=%d drain_elapsed_ms=%lu interval_s=%lu run_s=%lu thaw_s=%lu\n",control.fanOverride,control.periodicDrain,unsigned(control.drainage),control.drainConfirmed,(unsigned long)control.drainElapsed(now),(unsigned long)control.drainIntervalMs/1000,(unsigned long)control.runDrainMs/1000,(unsigned long)control.thawDrainMs/1000);console.printf("PRODUCTION state=%s operating_s=%lu start_power_pending=%d enable_pending=%d stop_pending=%d\n",lanproto::productionName(productionState()),(unsigned long)operatingSeconds,startPowerPending,autoEnablePending,stopPending);console.printf("STOP_POSTRUN duration_s=%lu low_confirmed=%d elapsed_ms=%lu skipped=%d\n",(unsigned long)postRun.durationMs/1000,stopPending&&postRun.confirmed,(unsigned long)(stopPending?postRun.elapsed(now):0),stopAirflowSkipped);console.printf("AUTO_DRAIN_MIN_C %.3f (nan=disabled; periodic only)\n",control.periodicDrainMinC);if(control.state==AutoAWGPolicy::DEFROST)console.printf("AUTO_DEFROST extended=%d\n",now-control.entered>=control.cfg.maxDefrostMs);printAWGConfig();}
  AutoAWGPolicy::Drain lastDrain=AutoAWGPolicy::NO_DRAIN;
  bool lastDrainConfirmed=false;
  bool autoEnablePending=false,autoEnableCancelled=false;uint32_t autoEnableAt=0;
  bool enableAutoNow(){if(!control.begin(millis(),controlInput()))return false;controlActionError=false;lastSensorMask=0;lastSensorFaultMask=0;lastFailedAction=AutoAWGPolicy::NOTHING;faultFanAttempted=false;faultRearmAttempted=false;pendingControlAction=AutoAWGPolicy::NOTHING;console.println("AUTO ENABLED; waiting for native restart permission");return true;}
  void serviceAutoEnable(){if(!autoEnablePending)return;auto i=controlInput();if(!i.valid||!i.power||zaf.txMuted()||millis()-autoEnableAt>=15000||(!i.busy&&(!i.inhibited||i.relay))){autoEnablePending=false;control.trip(AutoAWGPolicy::INHIBIT_TIMEOUT,millis());control.muted=true;zaf.muteForFault();console.println("AUTO ENABLE FAILED: inhibition unconfirmed; verify physical shutdown");return;}if(i.busy)return;autoEnablePending=false;if(autoEnableCancelled){console.println("AUTO activation cancelled; compressor inhibited");return;}if(!enableAutoNow()){control.trip(AutoAWGPolicy::SENSOR,millis());console.println("AUTO ENABLE FAILED: compressor inhibited; check sensors and status");}}
  void serviceAWG(){if(maintenance||bootPending||failedMaintenance)return;serviceAutoEnable();
    if(control.owned()){
      auto i=controlInput();uint32_t now=millis();
      if(i.sensorBadMask!=lastSensorMask){console.printf("AUTO_SENSOR bad_mask=%u uptime_ms=%lu\n",unsigned(i.sensorBadMask),(unsigned long)now);lastSensorMask=i.sensorBadMask;}
      // A single unexpected native status is not an actuator goal failure.
      // The policy's gate counts new frames, not repeated loop reads.
      if(control.hotAlarm(i))control.trip(AutoAWGPolicy::HOT,now);
      if(control.verifyNative(now,i))return;
      if(control.productionRequested()&&(!i.valid||(!i.power&&control.state!=AutoAWGPolicy::RECOVER))){
        // Drop superseded native goals, especially a release. Recovery will
        // requalify the actual equipment state before issuing new goals.
        pendingControlAction=AutoAWGPolicy::NOTHING;zaf.disarm();i=controlInput();
      }
      // The driver acknowledges individual native messages. Verify the completed
      // goal once the command queue is idle; never blindly retry a toggle.
      if(pendingControlAction!=AutoAWGPolicy::NOTHING&&!i.busy){
        bool ok=i.valid;switch(pendingControlAction){case AutoAWGPolicy::INHIBIT:ok=ok&&i.inhibited&&!i.relay;break;case AutoAWGPolicy::RELEASE:ok=ok&&!i.inhibited&&i.permission;break;case AutoAWGPolicy::CONTINUOUS:ok=ok&&i.mode==16;break;case AutoAWGPolicy::SET_FAN:ok=ok&&i.fan==pendingControlFan;break;case AutoAWGPolicy::POWER_ON:ok=ok&&(i.power||(control.state==AutoAWGPolicy::STOPPING&&!i.relay));break;default:break;}
        auto completed=pendingControlAction;pendingControlAction=AutoAWGPolicy::NOTHING;if(!ok){lastFailedAction=completed;console.printf("AUTO goal not confirmed action=%s\n",actionName(completed));controlActionError=true;if(completed==AutoAWGPolicy::SET_FAN&&control.state==AutoAWGPolicy::RUN&&i.valid&&i.power&&i.relay&&!i.inhibited&&i.mode==16&&i.fan==2&&zaf.getStatus().ageMs<1000&&i.sensors&&i.hot<control.cfg.hotC&&i.evap>=control.cfg.frostC&&zaf.arm()){control.drainage=AutoAWGPolicy::NO_DRAIN;control.drainConfirmed=false;control.periodicDrain=false;control.setOverride(2);i=controlInput();console.println("AUTO FAN RECOVERED: confirmed HIGH; periodic drainage disabled; HIGH override set");}else control.trip(actionFault(completed),now);}
      }
      if(control.state==AutoAWGPolicy::FAULT&&i.valid&&i.power&&(i.relay||!i.inhibited)&&!i.armed&&!i.busy&&!zaf.txMuted()&&lastFailedAction!=AutoAWGPolicy::INHIBIT){if(zaf.arm())i=controlInput();}
      auto o=control.tick(now,i);
      if(i.valid&&i.power&&(i.relay||!i.inhibited)&&(control.state==AutoAWGPolicy::FAULT||control.state==AutoAWGPolicy::STOPPING||control.state==AutoAWGPolicy::DEFROST||control.state==AutoAWGPolicy::WAIT||(control.state==AutoAWGPolicy::RECOVER&&!control.keepingNativeRun(i)))&&i.busy&&pendingControlAction!=AutoAWGPolicy::INHIBIT){if(zaf.prioritizeInhibit()){pendingControlAction=AutoAWGPolicy::INHIBIT;o.action=AutoAWGPolicy::NOTHING;}}
      if(control.state==AutoAWGPolicy::FAULT&&control.fault==AutoAWGPolicy::SENSOR&&lastControlState!=AutoAWGPolicy::FAULT)lastSensorFaultMask=i.sensorBadMask;
      // One fresh-state, fan-only recovery attempt after confirmed inhibition.
      // Never rearm a running/unconfirmed compressor or release from FAULT.
      if(!faultRearmAttempted&&!faultFanAttempted&&control.mayRearmFaultFan(now,i,zaf.getStatus().ageMs)){
        faultRearmAttempted=true;bool rearmed=zaf.arm();console.printf("AUTO fault fan-only rearm=%d\n",rearmed);if(rearmed){i=controlInput();o=control.tick(now,i);}
      }
      if(control.owned()){
        if(control.state==AutoAWGPolicy::FAULT&&o.action==AutoAWGPolicy::SET_FAN){if(faultFanAttempted)o.action=AutoAWGPolicy::NOTHING;else faultFanAttempted=true;}
        bool ok=true;switch(o.action){case AutoAWGPolicy::INHIBIT:ok=zaf.inhibitCompressor();break;case AutoAWGPolicy::RELEASE:ok=zaf.releaseCompressor();break;case AutoAWGPolicy::CONTINUOUS:ok=zaf.setMode(16);break;case AutoAWGPolicy::SET_FAN:ok=zaf.setFanSpeed(o.fan);break;case AutoAWGPolicy::MUTE:zaf.muteForFault();pendingControlAction=AutoAWGPolicy::NOTHING;break;case AutoAWGPolicy::POWER_ON:ok=zaf.setPower(true);break;case AutoAWGPolicy::REARM_NATIVE:ok=zaf.rearmForRecovery();if(ok){control.muted=false;if(i.power&&(i.relay||!i.inhibited)){pendingControlAction=AutoAWGPolicy::INHIBIT;pendingControlFan=2;}console.println("AUTO native link recovered; requalifying restart protection");}break;default:break;}
        if(!ok){lastFailedAction=o.action;console.printf("AUTO command rejected action=%s\n",actionName(o.action));controlActionError=true;control.trip(actionFault(o.action),now);if(o.action==AutoAWGPolicy::INHIBIT||o.action==AutoAWGPolicy::REARM_NATIVE){control.muted=true;zaf.muteForFault();}}
        else if(o.action!=AutoAWGPolicy::NOTHING&&o.action!=AutoAWGPolicy::MUTE&&o.action!=AutoAWGPolicy::REARM_NATIVE){pendingControlAction=o.action;pendingControlFan=o.fan;console.printf("AUTO request action=%s fan=%d\n",actionName(o.action),o.fan);}
      }
    }
    if(control.drainage!=lastDrain){console.printf("AUTO_DRAIN phase=%u previous=%u uptime_ms=%lu hx_g=%.3f evap_c=%.3f\n",unsigned(control.drainage),unsigned(lastDrain),(unsigned long)millis(),hx.grams.fresh(6000)?hx.grams.value:NAN,tmp.readings[0].fresh(6000)?corrected(tmp.readings[0],TemperatureOffsets::EVAP):NAN);lastDrain=control.drainage;}
    if(control.drainConfirmed&&!lastDrainConfirmed)console.printf("AUTO_DRAIN_LOW_CONFIRMED phase=%u uptime_ms=%lu hx_g=%.3f\n",unsigned(control.drainage),(unsigned long)millis(),hx.grams.fresh(6000)?hx.grams.value:NAN);
    lastDrainConfirmed=control.drainConfirmed;
    if(control.state!=lastControlState){console.printf("AUTO_TRANSITION from=%s to=%s reason=%s uptime_ms=%lu\n",AutoAWGPolicy::name(lastControlState),AutoAWGPolicy::name(control.state),AutoAWGPolicy::reason(control.fault),(unsigned long)millis());lastControlState=control.state;}
  }
  void printAWGLimits(){
    console.println("AUTO_LIMITS key range default (current in AUTO_CONFIG/AUTO_AIRFLOW)");
    console.println("frost_c -20..5 0; thaw_c 0..20 5; thaw - frost >= 0.5 C");
    console.println("hot_c 40..85 75; frost_s 10..600 120; thaw_s 10..600 60");
    console.println("min_off_s 190..900 200 (uncertain restart fallback only); max_defrost_s advisory > min_off_s and thaw_s, <=7200 1800");
    console.println("drain_interval_s 60..3600 600; drain_run_s 5..30 10; drain_thaw_s 5..120 60 (volatile)");
    console.println("stop_postrun_s 10..300 60 (volatile); LOW after confirmed inhibit");
    console.println("drain_min_c -20..20 or off; default off (volatile, periodic only)");printAWGControl();
  }
  void awgCommand(const char* c){
    if(!strcmp(c,"status")){printAWGControl();return;}if(!strcmp(c,"config")){printAWGConfig();return;}
    if(!strcmp(c,"limits")){printAWGLimits();return;}
    if(!strcmp(c,"on")){auto i=controlInput();if(autoEnablePending||control.owned()||!recovery.ready()||maintenance||bootPending||failedMaintenance||hx.busy()||!control.cfg.valid()||!i.valid||!i.power||!i.armed||i.fan<0||i.busy||!i.sensors||i.hot>=control.cfg.hotC){console.println("AUTO NOT ENABLED: check powered ON, armed, fresh sensors, known fan, idle command queue and recovery; inspect diag");return;}if(control.healthyRunning(i)){beginProduction();return;}if(i.inhibited&&!i.relay){enableAutoNow();return;}if(!zaf.inhibitCompressor()){console.println("AUTO NOT ENABLED: inhibit request rejected; verify physical shutdown");return;}autoEnableCancelled=false;autoEnablePending=true;autoEnableAt=millis();console.println("AUTO ENABLE PENDING: establishing compressor inhibition; not yet AUTO_RUN");return;}
    if(!strcmp(c,"off")){if(control.state==AutoAWGPolicy::FAULT){if(control.leaveFault(controlInput(),millis())){controlActionError=false;lastFailedAction=AutoAWGPolicy::NOTHING;faultFanAttempted=false;faultRearmAttempted=false;pendingControlAction=AutoAWGPolicy::NOTHING;console.println("AUTO fault acknowledged; manual mode, compressor remains inhibited or standby");}else console.println("AUTO fault remains: confirm inhibit/standby; if TX muted, isolate compressor and reset");}else if(control.owned()){control.stop(millis());console.println("AUTO stopping: inhibit, LOW fan, then manual");}else console.println("Already MANUAL");return;}
    if(!strncmp(c,"fan ",4)||!strcmp(c,"drain")||!strcmp(c,"defrost")||!strcmp(c,"drain on")||!strcmp(c,"drain off")){
      if(maintenance||bootPending||failedMaintenance){console.println("AUTO command rejected: maintenance");return;}
      auto i=controlInput();bool ok=false;
      if(!strcmp(c,"drain on")||!strcmp(c,"drain off")){control.periodicDrain=!strcmp(c,"drain on");ok=true;}
      else if(!strcmp(c,"drain"))ok=control.requestDrain(millis(),i);
      else if(!strcmp(c,"defrost"))ok=control.requestDefrost(millis(),i);
      else if(i.valid&&i.armed&&i.sensors&&!i.busy){int f=!strcmp(c,"fan low")?0:!strcmp(c,"fan med")?1:!strcmp(c,"fan high")?2:!strcmp(c,"fan reset")?-1:-2;ok=control.setOverride(f);}
      console.println(ok?"AUTO airflow request accepted; verify status":"AUTO airflow request rejected: need eligible AUTO state and fresh status");return;
    }
    if(control.owned()||maintenance||bootPending||failedMaintenance){console.println("AUTO configuration rejected: manual mode required");return;}
    auto z=zaf.getStatus();if(!z.valid||!z.powerKnown||z.relayReported||zaf.isBusy()||(z.powerOn&&!z.inhibited)){console.println("AUTO configuration rejected: confirm compressor off/inhibited");return;}
    if(!strcmp(c,"save")){Preferences p;bool ok=false;if(p.begin(otaNs,false)){ok=p.putBytes("awcfg1",&control.cfg,sizeof control.cfg)==sizeof control.cfg;p.end();}console.println(ok?"AUTO base configuration saved (drainage settings and enablement are volatile)":"AUTO configuration save failed");return;}
    if(!strncmp(c,"set ",4)){char key[32],value[32],extra; if(sscanf(c+4,"%31s %31s %c",key,value,&extra)!=2){console.println("AUTO set: KEY VALUE");return;}if(!strcmp(key,"drain_min_c")&&!strcmp(value,"off")){control.periodicDrainMinC=NAN;console.println("Periodic drainage temperature gate OFF (volatile)");return;}char* end;float v=strtof(value,&end);if(end==value||*end||!isfinite(v)){console.println("AUTO invalid value");return;}auto n=control.cfg;
      if(!strcmp(key,"drain_min_c")){if(v< -20||v>20){console.println("drain_min_c: -20..20 C or off");return;}control.periodicDrainMinC=v;console.println("Periodic drainage temperature gate set (volatile)");return;}
      if(!strcmp(key,"stop_postrun_s")){if(floorf(v)!=v||v<10||v>300){console.println("stop_postrun_s: integer 10..300");return;}postRun.durationMs=uint32_t(v)*1000;printAWGControl();return;}
      if(!strcmp(key,"drain_interval_s")||!strcmp(key,"drain_run_s")||!strcmp(key,"drain_thaw_s")){
        if(floorf(v)!=v||(!strcmp(key,"drain_interval_s")&&(v<60||v>3600))||(!strcmp(key,"drain_run_s")&&(v<5||v>30))||(!strcmp(key,"drain_thaw_s")&&(v<5||v>120))){console.printf("AUTO parameter rejected: %s requires integer in range; see auto limits\n",key);return;}
        if(!strcmp(key,"drain_interval_s"))control.drainIntervalMs=uint32_t(v)*1000;else if(!strcmp(key,"drain_run_s"))control.runDrainMs=uint32_t(v)*1000;else control.thawDrainMs=uint32_t(v)*1000;
        console.println("AUTO drainage timing set for this boot (not saved)");printAWGControl();return;
      }
      if(!strcmp(key,"frost_c"))n.frostC=v;else if(!strcmp(key,"thaw_c"))n.thawC=v;else if(!strcmp(key,"hot_c"))n.hotC=v;
      else if(v>=0&&v<=7200&&floorf(v)==v){uint32_t ms=uint32_t(v)*1000;if(!strcmp(key,"frost_s"))n.frostMs=ms;else if(!strcmp(key,"thaw_s"))n.thawMs=ms;else if(!strcmp(key,"max_defrost_s"))n.maxDefrostMs=ms;else if(!strcmp(key,"min_off_s"))n.minOffMs=ms;else{console.printf("AUTO parameter rejected: %s unknown or invalid integer/range; see auto limits\n",key);return;}}
      else{console.printf("AUTO parameter rejected: %s unknown or invalid integer/range; see auto limits\n",key);return;}if(const char* error=n.error()){console.printf("AUTO parameter rejected: %s\n",error);return;}control.cfg=n;printAWGConfig();return;}
    console.println("Unknown AUTO command; type help");
  }
  void sdCommand(const char* c){
    if(!strcmp(c,"status")){sd.status(sdBootEnabled,console);return;}
    if(!sd.available()){console.println("SD unavailable: pin map disabled or worker failed");return;}
    if(sd.busy()){console.println("SD busy; retry after job completes");return;}
    if(!strcmp(c,"on")||!strcmp(c,"off")){bool on=!strcmp(c,"on");if(!savePreference("sdboot",on)){console.println("SD preference save failed");return;}bool newlyEnabled=on&&!sdBootEnabled;sdBootEnabled=on;sheets.setStorageEnabled(on);if(newlyEnabled)lastCloud=millis()-60000;console.printf("SD service %s (persistent; on-demand)\n",on?"ON":"OFF");console.println(sd.request(on?SdService::MOUNT:SdService::UNMOUNT)?"SD job queued":"SD job rejected");return;}
    // Explicit diagnostic requests remain possible with automatic boot probe disabled.
    SdService::Job job;
    if(!strcmp(c,"mount"))job=SdService::MOUNT;else if(!strcmp(c,"unmount"))job=SdService::UNMOUNT;else if(!strcmp(c,"info"))job=SdService::INFO;else if(!strcmp(c,"test"))job=SdService::TEST;else if(!strcmp(c,"files"))job=SdService::FILES;else if(!strcmp(c,"stress"))job=SdService::STRESS;else{console.println("Unknown SD command");return;}
    console.println(sd.request(job)?"SD job queued":"SD job rejected");
  }
  bool persistEvent(){Preferences p;if(!p.begin(otaNs,false))return false;bool ok=p.putBytes("event",&event,sizeof event)==sizeof event;p.end();return ok;}
  void setTelemetry(bool enabled){
    if(maintenance||bootPending){telemetry=enabled;console.println("Telemetry changed for this boot only; OTA in progress, preference not saved");return;}
    telemetry=enabled;Preferences p;bool ok=false;if(p.begin(otaNs,false)){ok=p.putBool("serialprint",enabled)==1;p.end();}
    console.printf("Telemetry %s (%s)\n",enabled?"ON":"OFF",ok?"persistent":"RAM only: NVS save failed");
  }
  bool clearEvent(){CloudOtaEvent old=event;event={};if(!persistEvent()){event=old;return false;}sheets.discardEvent(old.token);eventQueued=false;eventStorageFault=false;return true;}
  bool beginEvent(uint32_t source,uint32_t target){event={};event.magic=0x4f544502;event.token=esp_random();if(!event.token)event.token=1;event.sourceBuild=source;event.targetBuild=target;if(network.clockSynced())ConnectivityService::utc(event.started,sizeof event.started);eventQueued=false;return persistEvent();}
  void finishEvent(uint8_t outcome,int error){if(!event.token)return;event.outcome=outcome;event.error=error;if(network.clockSynced())ConnectivityService::utc(event.finished,sizeof event.finished);if(!persistEvent()){eventStorageFault=true;console.println("OTA event persistence failed");}}
  void serviceEvent(){if(maintenance||bootPending||!event.token||!event.outcome||eventStorageFault)return;if(sheets.eventAck()==event.token){if(clearEvent())console.println("OTA_EVENT uploaded");else eventStorageFault=true;return;}if(!eventQueued&&sheets.configured())eventQueued=sheets.enqueueEvent(event);}
  void serviceBootHealth(){if(!bootPending)return;auto z=zaf.getStatus();bool healthy=!z.valid||(z.powerKnown&&!z.relayReported&&(!z.powerOn||z.inhibited)&&outlet.temperature.fresh(6000)&&outlet.humidity.fresh(6000));for(int i=0;i<2;++i)healthy=healthy&&tmp.readings[i].fresh(6000);healthy=healthy&&hx.health.valid&&millis()-hx.health.lastGood<=3000;
    if(healthy){bootPending=false;finishEvent(1,0);if(eventStorageFault||!saveOta(2)){failedMaintenance=true;saveOta(3);finishEvent(3,-232);console.println("OTA_BOOT_FAIL journal");return;}console.println("OTA_EVENT OTA_BOOT_PASS");}
    else if(millis()-bootStart>=OTAConfig::BOOT_HEALTH_MS){bootPending=false;failedMaintenance=true;if(!saveOta(3))eventStorageFault=true;finishEvent(3,-231);console.println("OTA_EVENT OTA_BOOT_FAIL diagnostics; compressor not released");}}
  // An explicit OTA request is not gated by the Zafro, control mode,
  // sensor readings, SD/Sheets queue or a previous OTA event.
  void requestOta(bool install){
    if(otaRequestPending||ota.oncePending()||maintenance){
      console.println("OTA request already active");return;
    }
    if(!ota.requestOnce()){otaResult="UNAVAILABLE";console.println("OTA worker unavailable");return;}
    HttpsTransport::setOtaPriority(true);
    otaRequestPending=true;otaInstallRequested=install;otaRequestAt=millis();
    otaResult=install?"UPDATE_REQUESTED":"CHECK_REQUESTED";
    console.printf("OTA %s\n",otaResult);
  }
  void serviceOtaRequest(){
    if(!otaRequestPending)return;
    if(millis()-otaRequestAt>=60000){
      ota.cancelOnce();otaRequestPending=false;
      HttpsTransport::setOtaPriority(false);
      otaResult="TIMEOUT";console.println("OTA request timed out; no install");return;
    }
    if(ota.oncePending())return;
    otaRequestPending=false;
    OtaManifest m;
    if(!ota.newer(m)){
      HttpsTransport::setOtaPriority(false);
      otaResult=ota.stateCode()==5?"CHECK_FAILED":"NO_NEWER_BUILD";return;
    }
    if(!otaInstallRequested){HttpsTransport::setOtaPriority(false);otaResult="UPDATE_AVAILABLE";return;}
    updateCandidate=m;
    startOta();
  }

  uint8_t systemCode()const{return maintenance?1:failedMaintenance?2:bootPending?3:uint8_t(control.state);}
  const char* systemName()const{return maintenance?"OTA_MAINTENANCE":failedMaintenance?"OTA_FAILED":bootPending?"OTA_BOOT_VALIDATION":AutoAWGPolicy::name(control.state);}
  AwgWaterAccounting water{};
  AwgPump pump;
  bool waterDirty=false,powerLast=false,hxWasBusy=false;
  uint32_t lastWaterPersist=0,lastWaterSample=0,powerRemainder=0,sessionWaterMl=0;
  struct RateWindow {
    uint32_t started=0,atMl=0;
    float mlh=NAN;
    void update(uint32_t now,uint32_t total,uint32_t interval){
      if(!started){started=now;atMl=total;return;}
      if(uint32_t(now-started)<interval)return;
      mlh=float(total-atMl)*3600000.0f/float(now-started);
      started=now;atMl=total;
    }
  } rate5m,rate1h,rate24h;
  void restoreWater(){
    Preferences p;
    if(p.begin(otaNs,true)){
      AwgWaterAccounting restored{};
      if(p.getBytesLength("water")==sizeof restored&&p.getBytes("water",&restored,sizeof restored)==sizeof restored&&restored.valid())water=restored;
      p.end();
    }
    water.pendingGrams=INT32_MIN;water.pendingAt=0;
    lastWaterPersist=millis();
  }
  bool saveWater(){
    Preferences p;if(!p.begin(otaNs,false))return false;
    // Pending sampling state is reset on restore; only confirmed accounting is used.
    auto stable=water;stable.pendingGrams=INT32_MIN;stable.pendingAt=0;
    bool ok=p.putBytes("water",&stable,sizeof stable)==sizeof stable;
    p.end();if(ok){waterDirty=false;lastWaterPersist=millis();}
    return ok;
  }
  void serviceWaterAccounting(){
    // Tare/calibration changes are measurement baselines, not water movements.
    if(hx.busy()){hxWasBusy=true;return;}
    if(hxWasBusy){
      hxWasBusy=false;water.baselineGrams=INT32_MIN;water.pendingGrams=INT32_MIN;
      water.pendingAt=0;waterDirty=true;
    }
    uint32_t now=millis();
    if(!pump.holdAccounting()&&hx.calibrated()&&hx.grams.fresh(6000)&&uint32_t(now-lastWaterSample)>=10000){
      lastWaterSample=now;
      float grams=hx.grams.value;
      if(isfinite(grams)&&grams>=-1000000&&grams<=1000000){
        uint32_t produced=0,transferred=0;
        if(water.observe(int32_t(lroundf(grams)),now,produced,transferred)){
          waterDirty=true;sessionWaterMl+=produced;
          if(transferred){if(!saveWater())console.println("WATER persistence failed");}
        }
      }
    }
    rate5m.update(now,water.producedMl,300000);
    rate1h.update(now,water.producedMl,3600000);
    rate24h.update(now,water.producedMl,86400000);
    if(waterDirty&&uint32_t(now-lastWaterPersist)>=300000&&!saveWater())console.println("WATER persistence failed");
  }
  void waterCommand(const char* c){
    if(!strcmp(c,"status")){
      console.printf("WATER reservoir=%.3f L produced=%.3f L transferred=%.3f L session=%.3f L\n",
        hx.calibrated()&&hx.grams.fresh(6000)?fmaxf(0.0f,hx.grams.value)/1000.0f:NAN,
        water.producedMl/1000.0f,water.transferredMl/1000.0f,sessionWaterMl/1000.0f);
      return;
    }
    if(!strncmp(c,"seed ",5)){
      char* end=nullptr;unsigned long amount=strtoul(c+5,&end,10);
      if(end==c+5||*end||amount>4000000000UL||!standbyIdle()||control.owned()){
        console.println("WATER seed rejected: need manual standby and integer milliliters");return;
      }
      auto old=water;water.producedMl=uint32_t(amount);water.transferredMl=uint32_t(amount);
      if(saveWater()){
        rate5m=RateWindow{};rate1h=RateWindow{};rate24h=RateWindow{};sessionWaterMl=0;
        console.printf("WATER historical produced/transferred set to %lu mL (per-device)\n",amount);
      }
      else{water=old;console.println("WATER seed persistence failed");}
      return;
    }
    console.println("Usage: water status | water seed MILLILITERS (historical collected + emptied)");
  }
  uint32_t lastCloud=0,lastLoop=0,maxLoop=0,commandCount=0,overflowCount=0;
  SerialCommandBuffer serialInput;
  uint32_t serialIntervalMs=10000, serialInvalidLines=0;
  bool saveOta(uint8_t phase){journal.phase=phase;Preferences p;if(!p.begin(otaNs,false))return false;bool ok=p.putBytes("journal",&journal,sizeof journal)==sizeof journal;p.end();return ok;}
  void restoreOta(const char* id){snprintf(otaNs,sizeof otaNs,"ota_%s",id);Preferences p;if(p.begin(otaNs,true)){if(p.getBytesLength("journal")==sizeof journal)p.getBytes("journal",&journal,sizeof journal);telemetry=p.getBool("serialprint",false);if(p.getBytesLength("event")==sizeof event)p.getBytes("event",&event,sizeof event);p.end();}
    if(event.magic!=0x4f544502||!memchr(event.started,0,sizeof event.started)||!memchr(event.finished,0,sizeof event.finished))event={};
    if(journal.magic!=0x4f544101){if(event.token&&!event.outcome){failedMaintenance=true;journal={0x4f544101,event.targetBuild,0,0,0,3};if(!saveOta(3))eventStorageFault=true;finishEvent(2,-230);}return;}
    if(journal.phase==3){if(event.token&&!event.outcome)finishEvent(2,-230);if(journal.sheetsOn&&sheets.enable())lastCloud=millis()-60000;failedMaintenance=true;console.println("OTA_EVENT OTA_FAILED_LATCH_RESTORED");return;}
    if(journal.phase!=1){if(event.token&&!event.outcome){failedMaintenance=true;journal={0x4f544101,event.targetBuild,0,0,0,3};if(!saveOta(3))eventStorageFault=true;finishEvent(2,-230);}return;}
    if(!event.token||event.targetBuild!=journal.build){if(!beginEvent(0,journal.build))eventStorageFault=true;}
    bool installed=journal.build==firmwareBuild;
    console.printf("OTA_EVENT %s target_build=%lu; compressor control remains disarmed\n",installed?"OTA_BOOTED":"OTA_INTERRUPTED",(unsigned long)journal.build);
    if(journal.sheetsOn&&sheets.enable())lastCloud=millis()-60000;
    failedMaintenance=!installed; // interrupted update requires explicit acknowledgement
    if(installed){bootPending=true;bootStart=millis();}
    else{if(!saveOta(3))eventStorageFault=true;finishEvent(2,-230);}
  }
  bool safeOta(){auto st=zaf.getStatus();return !st.valid||(st.powerKnown&&!st.relayReported&&!zaf.isBusy()&&(!st.powerOn||st.inhibited));}
  void failOta(const char* why){installer.permit(false);maintenance=false;HttpsTransport::setOtaPriority(false);sheets.resume();failedMaintenance=true;if(!saveOta(3))eventStorageFault=true;finishEvent(2,installer.lastError()?installer.lastError():-230);otaResult="INSTALL_FAILED";if(wasSheets)sheets.enable();console.printf("OTA_EVENT OTA_FAILED %s; compressor not released\n",why);}
  void startOta(){
    // The user has already requested a newer, validated manifest.
    // Do not wait for equipment-off confirmation or an empty telemetry queue.
    wasSheets=sheets.enabled();
    maintenance=true;requested=false;maintenanceStart=millis();
    sheets.disable();otaResult="INSTALLING";
    console.println("OTA accepted; telemetry paused, preparing download");
  }
  void serviceOta(){
    if(!maintenance)return;
    if(!requested){
      if(!installerReady){failOta("installer worker unavailable");return;}
      // Only serialize access to the existing storage/HTTPS worker. A pending
      // RAM queue never vetoes an explicit update; it may be lost on reboot.
      if(!sheets.quiesceForOta())return;
      installer.clear(); // Allow a new attempt after an earlier failed download.
      // Record the transition when NVS is available; do not require storage
      // health to install a user-requested firmware repair.
      journal={0x4f544101,updateCandidate.build,0,0,uint8_t(wasSheets),0};
      if(!saveOta(1)){
        console.println("OTA journal unavailable; continuing without boot journal");
      }else if(!beginEvent(firmwareBuild,updateCandidate.build)){
        console.println("OTA event unavailable; proceeding with download");
      }
      installer.permit(true); // Installer/flash verification remains unchanged.
      if(!installer.start(updateCandidate,firmwareBuild)){
        failOta("installer unavailable");return;
      }
      requested=true;
      console.println("OTA_EVENT OTA_READY; OTA_DOWNLOAD_BEGIN");return;
    }
    if(installer.state()==OtaInstaller::FAILED){
      failOta("download or verification failed");return;
    }
    if(installer.state()==OtaInstaller::VERIFIED){
      if(!installer.activate()){failOta("boot selection failed");return;}
      console.println("OTA_EVENT OTA_VERIFY_PASS; OTA_RESTART");ESP.restart();
    }
  }
  void otaStatus(){auto r=esp_ota_get_running_partition();auto n=esp_ota_get_next_update_partition(nullptr);console.printf("OTA slots running=%s next=%s\n",r?r->label:"?",n?n->label:"?");ota.printStatus(console);installer.status(console);console.printf("SYSTEM_STATE=%s journal_phase=%u target_build=%lu ota_result=%s event_pending=%d event_storage_fault=%d\n",systemName(),journal.phase,(unsigned long)journal.build,otaResult,event.token!=0,eventStorageFault);}
  // Site requests are explicit; no supervisor lease or compressor grant.
  bool startPowerPending=false,stopPending=false,stopInhibitIssued=false,stopPowerIssued=false;
  StopPostRun postRun;
  bool stopAirflowSkipped=false;
  uint32_t startPowerAt=0,stopAt=0,operatingSeconds=0,operatingRemainder=0,operatingAt=0;
  bool operatingLast=false,operatingSeen=false;
  void trackOperating(){
    auto z=zaf.getStatus();uint32_t now=millis();
    bool on=z.valid&&z.powerKnown&&z.relayReported;
    bool power=z.valid&&z.powerKnown&&z.powerOn;
    if(operatingSeen){
      uint32_t dt=now-operatingAt;
      if(dt<6000){
        if(operatingLast&&on){
          operatingRemainder+=dt;uint32_t seconds=operatingRemainder/1000;operatingRemainder%=1000;
          operatingSeconds+=seconds;water.compressorSeconds+=seconds;if(seconds)waterDirty=true;
        }
        if(powerLast&&power){
          powerRemainder+=dt;uint32_t seconds=powerRemainder/1000;powerRemainder%=1000;
          water.poweredSeconds+=seconds;if(seconds)waterDirty=true;
        }
      }
      if(!powerLast&&power)sessionWaterMl=0;
    }
    operatingAt=now;operatingLast=on;powerLast=power;operatingSeen=true;
  }
  // Manifest checks are read-only; actual installation enters maintenance.
  bool productionBlocked()const{return maintenance||bootPending||failedMaintenance||zaf.txMuted();}
  lanproto::Production productionState(){
    using P=lanproto::Production;
    auto i=controlInput();
    if(stopPending||control.state==AutoAWGPolicy::STOPPING)return P::STOPPING;
    if(!maintenance&&!bootPending&&!failedMaintenance&&control.productionRequested()&&(control.state==AutoAWGPolicy::RECOVER||control.verifyingNative()))return P::STARTING;
    if(productionBlocked()||control.state==AutoAWGPolicy::FAULT||!i.valid||!recovery.ready())return P::UNAVAILABLE;
    if(startPowerPending||autoEnablePending||control.state==AutoAWGPolicy::WAIT||control.state==AutoAWGPolicy::STARTING)return P::STARTING;
    if(control.state==AutoAWGPolicy::RUN||control.state==AutoAWGPolicy::DEFROST||i.relay)return P::ON;
    if(!i.sensors||i.hot>=control.cfg.hotC||!control.cfg.valid()||hx.busy())return P::UNAVAILABLE;
    if(i.busy)return P::STANDBY;
    return P::READY;
  }
  bool beginProduction(){
    auto i=controlInput();
    if(control.healthyRunning(i)&&!i.busy){
      control.deferStart(millis(),true);
      controlActionError=false;lastSensorMask=0;lastSensorFaultMask=0;lastFailedAction=AutoAWGPolicy::NOTHING;faultFanAttempted=false;faultRearmAttempted=false;pendingControlAction=AutoAWGPolicy::NOTHING;
      console.println("AUTO adopting healthy native compressor run; no artificial inhibit/dwell");
      return true;
    }
    if(i.inhibited&&!i.relay&&!i.busy){if(enableAutoNow())return true;control.trip(AutoAWGPolicy::SENSOR,millis());return false;}
    if(!zaf.prioritizeInhibit()){control.trip(AutoAWGPolicy::INHIBIT_TIMEOUT,millis());return false;}
    autoEnableCancelled=false;autoEnablePending=true;autoEnableAt=millis();return true;
  }
  bool requestStart(const char* source="USB"){
    console.printf("PRODUCTION_REQUEST source=%s action=start uptime_ms=%lu\n",source,(unsigned long)millis());
    if(control.state==AutoAWGPolicy::RECOVER&&!stopPending){console.println("START already requested; local recovery in progress");return true;}
    if(productionBlocked()||stopPending||control.state==AutoAWGPolicy::FAULT||control.state==AutoAWGPolicy::STOPPING){console.println("START unavailable");return false;}
    if(startPowerPending||autoEnablePending||control.productionRequested()){console.println("START already requested");return true;}
    auto i=controlInput();
    if(!recovery.ready()||!i.valid||i.busy||hx.busy()||!i.sensors||i.hot>=control.cfg.hotC||!control.cfg.valid()||(i.power&&i.fan<0)){console.println("START unavailable: native status or local sensor qualification");return false;}
    if(!i.armed&&!zaf.arm()){console.println("START unavailable: native arm rejected");return false;}
    if(i.power){bool ok=beginProduction();console.println(ok?"START accepted; using native state":"START rejected; inspect native status");return ok;}
    if(!i.inhibited||!i.permission||i.lockout){
      control.deferStart(millis());
      controlActionError=false;lastSensorMask=0;lastSensorFaultMask=0;lastFailedAction=AutoAWGPolicy::NOTHING;faultFanAttempted=false;faultRearmAttempted=false;pendingControlAction=AutoAWGPolicy::NOTHING;
      console.println("START accepted; waiting for native restart permission");
      return true;
    }
    // Native protocol accepts inhibit only after ON. Factory protection remains active.
    if(!zaf.setPower(true)){console.println("START unavailable: native power request rejected");return false;}
    startPowerPending=true;startPowerAt=millis();console.println("START accepted; waiting for native power and inhibition");return true;
  }
  bool stopFromSup=false;
  bool requestStop(const char* source="USB"){
    console.printf("PRODUCTION_REQUEST source=%s action=stop uptime_ms=%lu\n",source,(unsigned long)millis());
    bool fromSup=!strcmp(source,"SUP1");
    // Availability-driven SUP stop must not acknowledge real local faults.
    if(fromSup&&control.state==AutoAWGPolicy::FAULT){console.println("STOP fault retained; local protection owns actuators");return true;}
    if(control.state==AutoAWGPolicy::RECOVER&&(!controlInput().valid||zaf.txMuted())){
      control.trip(AutoAWGPolicy::LINK,millis());control.muted=true;zaf.muteForFault();
      pendingControlAction=AutoAWGPolicy::NOTHING;
      console.println("STOP accepted; recovery cancelled, native shutdown unconfirmed");
      return true;
    }
    if(maintenance||bootPending||zaf.txMuted()){console.println("STOP unavailable; verify equipment or isolate");return false;}
    if(stopPending){console.println("STOP already requested");return true;}
    auto i=controlInput();
    if(!i.valid){console.println("STOP unavailable: native status unknown");return false;}
    if(!i.power&&!i.busy&&!startPowerPending&&!autoEnablePending&&!control.owned()){zaf.disarm();console.println("STOP already in standby");return true;}
    stopPending=true;stopFromSup=fromSup;stopAt=millis();stopInhibitIssued=stopPowerIssued=stopAirflowSkipped=false;postRun.reset();
    if(autoEnablePending)autoEnableCancelled=true;
    if(control.owned())control.stop(millis());
    console.println("STOP accepted; inhibit, LOW post-run, then native standby");return true;
  }
  void serviceProduction(){
    if(maintenance||bootPending)return;
    auto i=controlInput();uint32_t now=millis();
    if(startPowerPending){
      if(!i.valid||zaf.txMuted()||now-startPowerAt>=15000||(!i.busy&&!i.power)){
        startPowerPending=false;control.trip(!i.valid?AutoAWGPolicy::LINK:AutoAWGPolicy::START_TIMEOUT,now);console.println("START failed; native state not confirmed");
      }else if(i.power&&!i.busy){
        startPowerPending=false;
        if(!stopPending){if(!beginProduction())console.println("START initialization failed");}
      }else return;
    }
    if(!stopPending||autoEnablePending)return;
    if(!i.valid||zaf.txMuted()||now-stopAt>=45000+postRun.durationMs){stopPending=false;control.trip(!i.valid?AutoAWGPolicy::LINK:AutoAWGPolicy::INHIBIT_TIMEOUT,now);console.println("STOP unconfirmed; verify physical shutdown");return;}
    if(control.owned()){
      if(control.state==AutoAWGPolicy::FAULT){
        if(stopFromSup){stopPending=false;console.println("STOP fault retained; local protection owns actuators");return;}
        if(!control.leaveFault(i,now)){return;}
      }
      else{control.stop(now);return;}
    }
    if(!i.power&&!i.relay&&!i.busy){stopPending=false;zaf.disarm();console.println(stopAirflowSkipped?"STOP confirmed: native standby; LOW post-run incomplete":"STOP confirmed: native standby");return;}
    if(stopPowerIssued){if(!i.busy){stopPending=false;control.trip(AutoAWGPolicy::POWER,now);console.println("STOP native standby unconfirmed");}return;}
    if(i.power&&(!i.inhibited||i.relay)){
      postRun.reset();
      if(!stopInhibitIssued){stopInhibitIssued=zaf.prioritizeInhibit();if(!stopInhibitIssued){stopPending=false;control.trip(AutoAWGPolicy::INHIBIT_TIMEOUT,now);}}
      else if(!i.busy){stopPending=false;control.trip(AutoAWGPolicy::INHIBIT_TIMEOUT,now);}
      return;
    }
    if(i.busy){postRun.tick(now,true,true,i.fan,false);return;}
    // Inhibition is confirmed before LOW or any standby request.
    if(!stopAirflowSkipped){
      bool wasConfirmed=postRun.confirmed;
      auto a=postRun.tick(now,i.power&&i.inhibited&&!i.relay,false,i.fan,i.fan>=0&&now-stopAt<45000);
      if(postRun.confirmed&&!wasConfirmed)console.printf("STOP LOW post-run started duration_s=%lu\n",(unsigned long)postRun.durationMs/1000);
      if(a==StopPostRun::SET_LOW_FAN){
        if((i.armed||zaf.arm())&&zaf.setFanSpeed(0))return;
        a=StopPostRun::SKIPPED;
      }
      if(a==StopPostRun::WAIT)return;
      if(a==StopPostRun::SKIPPED){stopAirflowSkipped=true;console.println("STOP LOW post-run unconfirmed; keeping inhibition and requesting standby");}
    }
    if((i.armed||zaf.arm())&&zaf.requestStandby())stopPowerIssued=true;
    else{stopPending=false;control.trip(AutoAWGPolicy::POWER,now);}
  }
  bool calibrationAllowed(){return pump.safeForTare()&&!startPowerPending&&!stopPending&&!control.owned()&&!autoEnablePending&&!maintenance&&!bootPending&&standbyIdle();}
  bool requestReboot(bool isolated=false){
    // Explicit reboot is independent of telemetry, weighing and manifest checks.
    if(maintenance||bootPending){console.println("REBOOT rejected: OTA installation or boot validation active");return false;}
    if(startPowerPending||stopPending||autoEnablePending){console.println("REBOOT rejected: production transition active");return false;}
    // Fault recovery requires fresh confirmed native shutdown, even with TX muted.
    // Normal reboot retains the existing manual/bench and native-state checks.
    const bool safe=isolated?benchProvisionAllowed():
      control.state==AutoAWGPolicy::FAULT?control.faultRebootSafe(controlInput()):
      !control.owned()&&safeOta();
    if(!safe){console.println("REBOOT rejected: stop production and confirm native standby/inhibit; fault requires fresh status");return false;}
    console.println("REBOOT accepted; unsaved RAM telemetry may be lost");
    ESP.restart();return true;
  }
  bool standbyIdle(){auto s=zaf.getStatus();return s.valid&&s.powerKnown&&!s.powerOn&&!s.relayReported&&!zaf.isBusy();}
  // Explicit local bench provisioning only; never infer physical isolation from stale status.
  bool benchProvisionAllowed(){auto st=zaf.getStatus();return !startPowerPending&&!stopPending&&!nativeStatusSeen&&!st.valid&&recovery.state==RecoveryInhibit::WAIT_STATUS&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!hx.busy()&&!zaf.isArmed()&&!zaf.isBusy()&&!zaf.txMuted();}
  void serviceMqttCommand(){
    if(!mqtt)return;
    mqtt->suspend(maintenance||bootPending);
    AwgMqttService::Request r{};
    if(mqtt->take(r,maintenance||bootPending)){
      console.capture(!strcmp(r.command,"diag")||!strcmp(r.command,"diag on"));
      command(r.command);
      if(!diagStep)console.finish();
      mqtt->finish(r,true);
    }
  }
  static const char* readable(float value,char* out,size_t cap,unsigned precision=2){
    if(!isfinite(value))return "N/A";
    snprintf(out,cap,"%.*f",int(precision),double(value));return out;
  }
  void formatStatus(char* out,size_t cap){
    auto z=zaf.getStatus();bool known=z.valid&&z.powerKnown;
    const char* state=!known?"UNKNOWN":control.state==AutoAWGPolicy::FAULT?"FAULT":control.state==AutoAWGPolicy::DEFROST?"DEFROST":z.relayReported?"RUNNING":z.powerOn?"STANDBY":"OFF";
    const char* fan=!known?"N/A":!z.powerOn?"OFF":z.fanSpeed==0?"LOW":z.fanSpeed==1?"MEDIUM":z.fanSpeed==2?"HIGH":"N/A";
    char exhaust[20],humidity[20],evap[20],hot[20],reservoir[20],r5[20],r1[20],r24[20],water24[20];
    float stored=hx.calibrated()&&hx.grams.fresh(6000)?fmaxf(0.0f,hx.grams.value)/1000.0f:NAN;
    snprintf(out,cap,
      "%s | Firmware %s (build %lu)\n"
      "OPERATION\nState: %s | Compressor: %s | Fan: %s | Fault: %s\n"
      "ENVIRONMENT\nExhaust: %s C | RH: %s %%\nEvaporator: %s C | Compressor outlet: %s C\n"
      "WATER\nReservoir: %s L | Session: %.3f L\nProduced: %.3f L | Transferred: %.3f L\nLast completed 24h: %s L\n"
      "PRODUCTION RATE (last completed interval)\n5 min: %s L/h | 1 hour: %s L/h | 24 hours: %s L/h\n"
      "OPERATING TIME\nPowered: %.2f h | Compressor: %.2f h | This boot: %.2f h\n",
      diagDevice,firmwareVersion,(unsigned long)firmwareBuild,state,
      !known?"N/A":z.relayReported?"ON":"OFF",fan,AutoAWGPolicy::reason(control.fault),
      readable(outlet.temperature.fresh(6000)?corrected(outlet.temperature,TemperatureOffsets::OUTLET):NAN,exhaust,sizeof exhaust),
      readable(outlet.humidity.fresh(6000)?outlet.humidity.value:NAN,humidity,sizeof humidity),
      readable(tmp.readings[0].fresh(6000)?corrected(tmp.readings[0],TemperatureOffsets::EVAP):NAN,evap,sizeof evap),
      readable(tmp.readings[1].fresh(6000)?corrected(tmp.readings[1],TemperatureOffsets::HOT):NAN,hot,sizeof hot),
      readable(stored,reservoir,sizeof reservoir,3),sessionWaterMl/1000.0f,
      water.producedMl/1000.0f,water.transferredMl/1000.0f,
      readable(isfinite(rate24h.mlh)?rate24h.mlh*24.0f/1000.0f:NAN,water24,sizeof water24,3),
      readable(rate5m.mlh/1000.0f,r5,sizeof r5,3),
      readable(rate1h.mlh/1000.0f,r1,sizeof r1,3),
      readable(rate24h.mlh/1000.0f,r24,sizeof r24,3),
      double(water.poweredSeconds)/3600.0,double(water.compressorSeconds)/3600.0,double(operatingSeconds)/3600.0);
  }
  void publishMqtt(){
    if(!mqtt||!mqtt->active()||millis()-lastMqtt<500)return;
    lastMqtt=millis();AwgMqttService::Snapshot sample{};sample.at=lastMqtt;
    sample.valid=true;sample.blocked=maintenance||bootPending;
    formatStatus(sample.text,sizeof sample.text);
    mqtt->publish(sample);
  }
  void mqttCommand(const char* c){
    if(!strcmp(c,"status")){if(mqtt)mqtt->status(console);else console.println("MQTT unavailable");return;}
    if(!strcmp(c,"off")){if(mqtt)mqtt->off();console.println("MQTT disabled until reboot; equipment state unchanged");return;}
    bool safe=(standbyIdle()&&recovery.ready()&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!hx.busy())||benchProvisionAllowed();
    if(!safe){console.println("MQTT config rejected: confirmed standby or isolated AWG bench required");return;}
    bool ok=false;
    if(!strncmp(c,"configure ",10))ok=AwgMqttService::configure(diagDevice,c+10);
    else if(!strcmp(c,"clear")){ok=AwgMqttService::clear(diagDevice);if(ok&&mqtt)mqtt->off();}
    if(ok)console.println("MQTT configuration saved; reset to apply");
    else console.println("MQTT config rejected; mqtt configure USER PASSWORD | mqtt clear");
  }
  void publishLan(){
    if(!lan||millis()-lastLan<500)return;lastLan=millis();
    lanproto::Sample s{};s.at=lastLan;s.valid=true;
    auto z=zaf.getStatus();
    s.equipmentKnown=z.valid&&z.powerKnown;
    s.fault=failedMaintenance||recovery.state==RecoveryInhibit::FAILED||control.state==AutoAWGPolicy::FAULT||zaf.txMuted();
    s.production=productionState();s.operatingSeconds=operatingSeconds;
    if(z.valid&&z.powerKnown&&z.powerOn&&z.fanSpeed>=0&&z.fanSpeed<=2)s.fanSpeed=z.fanSpeed;
    if(hx.calibrated()&&hx.grams.fresh(6000))s.reservoirMl=int32_t(lroundf(fmaxf(0.0f,hx.grams.value)));
    if(water.producedMl<=INT32_MAX)s.waterTotalMl=int32_t(water.producedMl);
    if(isfinite(rate24h.mlh)&&rate24h.mlh>=0&&rate24h.mlh*24<=INT32_MAX)s.water24hMl=int32_t(lroundf(rate24h.mlh*24));
    if(water.transferredMl<=INT32_MAX)s.waterTransferredMl=int32_t(water.transferredMl);
    if(isfinite(rate5m.mlh))s.rate5mMlh=int32_t(lroundf(rate5m.mlh));
    if(isfinite(rate1h.mlh))s.rate1hMlh=int32_t(lroundf(rate1h.mlh));
    if(isfinite(rate24h.mlh))s.rate24hMlh=int32_t(lroundf(rate24h.mlh));
    s.sessionSeconds=operatingSeconds;if(water.compressorSeconds<=INT32_MAX)s.lifetimeCompSeconds=int32_t(water.compressorSeconds);
    if(control.state==AutoAWGPolicy::DEFROST)s.displayState="DEFROST";
    else if(s.production==lanproto::Production::ON)s.displayState="RUNNING";
    else if(s.production==lanproto::Production::STARTING)s.displayState="STARTING";
    else if(s.production==lanproto::Production::STOPPING)s.displayState="STOPPING";
    else if(s.production==lanproto::Production::STANDBY)s.displayState="STANDBY";
    else if(s.production==lanproto::Production::READY||s.production==lanproto::Production::OFF)s.displayState="OFF";
    else s.displayState="UNKNOWN";
    s.standby=!startPowerPending&&!stopPending&&standbyIdle()&&recovery.ready()&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!hx.busy()&&!zaf.isArmed();
    if(hx.calibrated()&&hx.grams.fresh(6000)){float g=hx.grams.value;if(isfinite(g)&&g>=-1000000&&g<=1000000)s.hxGrams=int32_t(lroundf(g));}
    auto temp=[&](const Reading& r,unsigned ch)->int32_t {if(!r.fresh(6000))return lanproto::MISSING;float v=corrected(r,ch);return isfinite(v)&&v>=-100&&v<=150?int32_t(lroundf(v*10)):lanproto::MISSING;};
    s.outlet10=temp(outlet.temperature,TemperatureOffsets::OUTLET);
    if(outlet.humidity.fresh(6000)&&isfinite(outlet.humidity.value)&&outlet.humidity.value>=0&&outlet.humidity.value<=100)s.outletRh10=int32_t(lroundf(outlet.humidity.value*10));
    s.evap10=temp(tmp.readings[0],TemperatureOffsets::EVAP);s.comp10=temp(tmp.readings[1],TemperatureOffsets::HOT);
    s.rssi=network.signalDbm();
    if(!z.valid||!z.powerKnown)s.standby=false;
    lan->publish(s);
  }
  void lanCommand(unsigned d,const char* c,bool bench=false){
    if(!lan){console.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN unavailable\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild);return;}
    if(!strcmp(c,"status")){lan->status(console);return;}
    bool safe=standbyIdle()&&recovery.ready()&&!maintenance&&!bootPending&&!failedMaintenance&&!control.owned()&&!autoEnablePending&&!hx.busy()&&!zaf.isArmed();
    bool ok=false;if(bench?benchProvisionAllowed():safe){if(!strcmp(c,"clear"))ok=lan->clear(d);else if(!strncmp(c,"peer ",5)){char ip[16],key[65],extra;if(sscanf(c+5,"%15s %64s %c",ip,key,&extra)==2)ok=lan->configure(d,ip,key);memset(key,0,sizeof key);}}
    console.printf("DEVICE=%s VERSION=%s BUILD=%lu LAN_CONFIG %s\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild,ok?"QUEUED; wait for SAVED":"REJECTED; standby or explicit isolated bench provisioning and valid syntax required");
  }
  bool cloudSample(bool test){
    CloudSample s{};s.uptime=millis();s.systemState=systemCode();s.otaState=ota.stateCode();for(auto& v:s.values)v=NAN;
    auto put=[&](int i,const Reading& r){if(r.fresh(6000))s.values[i]=r.value;};
    auto putTemp=[&](int i,const Reading& r,unsigned channel){if(r.fresh(6000))s.values[i]=corrected(r,channel);};
    putTemp(2,outlet.temperature,TemperatureOffsets::OUTLET);put(3,outlet.humidity);
    for(int i=0;i<2;++i)putTemp(5+i,tmp.readings[i],unsigned(i));
    if(hx.health.valid&&millis()-hx.health.lastGood<=3000)s.values[11]=hx.raw;
    if(hx.calibrated())put(12,hx.grams);
    auto z=zaf.getStatus();if(z.valid){if(z.powerKnown)s.values[13]=z.powerOn;s.values[14]=z.relayReported;s.values[15]=z.inhibited;s.values[16]=z.lockout;s.values[17]=z.permission;if(z.fanSpeed>=0)s.values[18]=z.fanSpeed;s.values[19]=z.ageMs;}
    // Build 81801+ AWG v5 wire rows reuse seven retired intake/earth slots.
    // Receiver v7 maps these to named water columns, leaving legacy columns blank.
    if(hx.calibrated()&&!hx.busy()&&!hxWasBusy&&hx.grams.fresh(6000)&&water.baselineGrams!=INT32_MIN){
      s.values[0]=water.producedMl/1000.0f;s.values[1]=water.transferredMl/1000.0f;
      s.values[4]=fmaxf(0.0f,hx.grams.value)/1000.0f;s.values[7]=sessionWaterMl/1000.0f;
      s.values[8]=rate5m.mlh/1000.0f;s.values[9]=rate1h.mlh/1000.0f;s.values[10]=rate24h.mlh/1000.0f;
    }
    s.values[21]=ESP.getFreeHeap();s.values[22]=ESP.getMinFreeHeap();
    return sheets.enqueue(s,test);
  }
  void memoryStatus(){
    console.printf("STACK free_bytes net=%lu cloud=%lu poll=%lu installer=%lu loop=%lu\n",(unsigned long)network.stackFree(),(unsigned long)sheets.stackFree(),(unsigned long)ota.stackFree(),(unsigned long)installer.stackFree(),(unsigned long)uxTaskGetStackHighWaterMark(nullptr));
    const auto* running=esp_ota_get_running_partition();const auto* next=esp_ota_get_next_update_partition(nullptr);
    console.printf("MEM flash=%lu sketch=%lu running_slot=%lu next_ota_slot=%lu heap=%lu min_heap=%lu largest_internal=%lu\n",(unsigned long)ESP.getFlashChipSize(),(unsigned long)ESP.getSketchSize(),(unsigned long)(running?running->size:0),(unsigned long)(next?next->size:0),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap(),(unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
  }
  void printReading(const char* name,const Reading& r){
    console.printf("%s: ",name);if(r.fresh(6000))console.printf("%.3f",r.value);else console.print("UNAVAILABLE");
    console.printf(" | OK=%lu FAIL=%lu\n",(unsigned long)r.health.ok,(unsigned long)r.health.fail);
  }
  void printTemperature(const char* name,const Reading& r,unsigned channel){
    console.printf("%s: ",name);if(r.fresh(6000))console.printf("%.3f (raw=%.3f offset=%+.3f)",corrected(r,channel),r.value,temperatureOffsets.values[channel]);else console.print("UNAVAILABLE");console.printf(" | OK=%lu FAIL=%lu\n",(unsigned long)r.health.ok,(unsigned long)r.health.fail);
  }
  void sensorReport(){
    console.printf("\n--- AWG uptime=%lu ms ---\n",(unsigned long)millis());
    printTemperature("SHT_OUTLET_C",outlet.temperature,TemperatureOffsets::OUTLET);printReading("SHT_OUTLET_RH",outlet.humidity);
    for(int i=0;i<2;i++)printTemperature(roleName(Role(i)),tmp.readings[i],unsigned(i));
    if(hx.health.valid&&millis()-hx.health.lastGood<=3000)console.printf("HX_RAW: %ld\n",hx.raw);else console.println("HX_RAW: UNAVAILABLE");
    if(hx.calibrated())printReading("HX_GRAMS",hx.grams);else console.println("HX_GRAMS: UNCALIBRATED");
    console.printf("HX_JOB: %s\n",hx.busy()?"BUSY":"IDLE");
  }
  void report(){char text[900]{};formatStatus(text,sizeof text);console.print(text);}
  void serviceDiag(){
    switch(diagStep++){
      case 1: console.printf("===== SUELO DIAGNOSTICS BEGIN =====\nDEVICE=%s VERSION=%s BUILD=%lu CORE=0.10.21 RESET=%d UPTIME_MS=%lu\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild,int(esp_reset_reason()),(unsigned long)millis());break;
      case 2: sensorReport();break;
      case 3: zaf.printStatus(console);hx.printStatus(console);break;
      case 9: printAWGControl();break;
      case 4: console.printf("DEVICE=%s VERSION=%s BUILD=%lu SD_PINS cs=%d clk=%d mosi=%d miso=%d\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild,wirePins.sdCs,wirePins.sdClk,wirePins.sdMosi,wirePins.sdMiso);sd.status(sdBootEnabled,console);break;
      case 5: sheets.printStatus(console);break;
      case 6: network.printWifi(console);network.printTime(console);break;
      case 7: otaStatus();break;
      case 8: memoryStatus();break;
      case 10: if(lan)lan->status(console);if(mqtt)mqtt->status(console);break;
      default: console.printf("SERIAL commands=%lu overflow=%lu max_loop_us=%lu\n===== SUELO DIAGNOSTICS END =====\n",(unsigned long)commandCount,(unsigned long)overflowCount,(unsigned long)maxLoop);diagStep=0;lastDiag=millis();break;
    }
  }
  void help(){console.println(
    "Commands (newline): help, status, diag [on/off], log quiet/normal/debug, inventory, telemetry on/off | telemetry interval SECONDS\n"
    "start | stop | reboot | reset | bench reboot (physically isolated only)\n"
    "water status | water seed MILLILITERS (manual cumulative production/transfer initialization)\n"
    "pump status | off | test | auto | limits START_ML STOP_ML MAX_S | configure IP ID KEY TIMER_DP (private MQTT or USB; never retain)\n"
    "auto on/off/status/config/limits/save | auto set KEY VALUE\n"
    "sensor offset ROLE VALUE | sensor offsets | sensor save\n"
    "auto fan low/med/high/reset | auto drain [on/off] | auto defrost\n"
    "bind ROLE ROM, unbind ROLE, tare, cal GRAMS\n"
    "mqtt status | configure USER PASSWORD | clear | off (local only; configure/clear in standby; reboot to apply)\n"
    "wifi status | reconnect | ssid VALUE | password VALUE | save | clear; time status | sync\n"
    "wifi save/clear: confirmed standby only; reset via USB EN to apply. No credential echo.\n"
    "AWG isolated bench ONLY: bench wifi save | bench lan peer IP KEY | bench health peer IP KEY (or clear). Physically disconnect ZAFRO and disable SUP recovery.\n"
    "sheets status | url VALUE | key VALUE | save | on | off | test\n"
    "ota status | check | update | cancel | acknowledge | event clear (explicit OTA ignores control/SD/Sheets state)\n"
    "sd status | info | mount | unmount | test | files | stress | on | off\n"
    "sync status | now (request journal replay); sheets off pauses uploads, not SD logging\n"
    "hx status | hx clear; tare/cal require confirmed standby; memory; version\n"
    "AWG LAN: health peer IP KEY | health status | health clear | lan peer IP KEY | lan status | lan clear (local standby only)\n"
    "zaf arm | disarm | status | stats | raw on | raw off\n"
    "zaf power on | off | toggle\n"
    "zaf comp inhibit | release\n"
    "zaf fan low | med | high | cycle\n"
    "zaf mode dry | basement | living | continuous | cycle\n"
    "Light and direct Auto Humidity commands intentionally omitted.");}
  static int parseRole(const char* n){for(int i=0;i<2;i++)if(!strcmp(n,roleName(Role(i))))return i;return -1;}
  static bool parseROM(const char* s,uint8_t* rom){if(strlen(s)!=23)return false;for(int i=0;i<8;i++){unsigned v;char c[3]={s[i*3],s[i*3+1],0};if(!isxdigit((unsigned char)c[0])||!isxdigit((unsigned char)c[1])||(i<7&&s[i*3+2]!='-')||sscanf(c,"%x",&v)!=1)return false;rom[i]=v;}return true;}
  void accepted(bool ok){console.println(ok?"REQUEST ACCEPTED; verify status/ACK":"REJECTED: check arming, fresh status, power and pending command");}
  void zafCommand(const char* c){
    if(!strcmp(c,"arm")){console.println(zaf.arm()?"ZAF ARMED (manual commands)":"ZAF ARM REJECTED: need fresh known status and idle command queue");return;}
    if(!strcmp(c,"disarm")){zaf.disarm();console.println("ZAF DISARMED; equipment NOT necessarily off; heartbeat continues");return;}
    if(!strcmp(c,"status")||!strcmp(c,"stats")){zaf.printStatus(console);return;}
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
    else console.println("Unknown ZAF command; type help");
  }
  void command(const char* line){
    console.printf("CMD seq=%lu uptime_ms=%lu\n",(unsigned long)++commandCount,(unsigned long)millis());
    // OTA commands precede all production-transition and maintenance gates.
    if(!strncmp(line,"pump ",5)){pump.command(line+5,console,maintenance||bootPending);return;}
    if(!strcmp(line,"ota status")){otaStatus();return;}
    if(!strcmp(line,"ota check")){requestOta(false);return;}
    if(!strcmp(line,"ota update")){requestOta(true);return;}
    if((maintenance||bootPending)&&strcmp(line,"ota status")&&strcmp(line,"memory")&&strcmp(line,"zaf status")&&strcmp(line,"zaf stats")&&strcmp(line,"serial stats")&&strcmp(line,"telemetry off")&&strcmp(line,"sd status")&&strcmp(line,"diag")){console.println("OTA maintenance: command locked; physical disconnect if needed");return;}
    if(failedMaintenance&&(!strcmp(line,"zaf comp release")||!strcmp(line,"zaf power on")||!strcmp(line,"zaf power toggle"))){console.println("OTA failure latch; inspect and acknowledge first");return;}
    if(!recovery.ready()&&(!strcmp(line,"zaf comp release")||!strcmp(line,"zaf power on")||!strcmp(line,"zaf power toggle"))){console.println("Recovery inhibition not confirmed; inspect diag before enabling compressor");return;}
    if(autoEnablePending&&!strcmp(line,"auto off")){autoEnableCancelled=true;console.println("AUTO activation cancellation requested; inhibition will complete");return;}
    if(!strcmp(line,"start")){requestStart();return;}
    if(!strcmp(line,"stop")){requestStop();return;}
    if(!strcmp(line,"reboot")||!strcmp(line,"reset")||!strcmp(line,"bench reboot")){requestReboot(!strcmp(line,"bench reboot"));return;}
    if(startPowerPending||stopPending){bool readOnly=!strcmp(line,"diag")||!strcmp(line,"status")||!strcmp(line,"version")||!strcmp(line,"auto status")||!strcmp(line,"zaf status")||!strcmp(line,"memory")||!strcmp(line,"ota status");if(!readOnly){console.println("Production transition pending; stop remains available");return;}}
    if(autoEnablePending){bool readOnly=!strcmp(line,"diag")||!strcmp(line,"diag on")||!strcmp(line,"diag off")||!strcmp(line,"auto status")||!strcmp(line,"zaf status")||!strcmp(line,"zaf stats")||!strcmp(line,"memory")||!strcmp(line,"ota status");if(!readOnly){console.println("Activation operation in progress; use physical disconnect if needed");return;}}
    // Exclusive supervisor ownership of actuator commands and sensor configuration.
    if(control.owned()&&((!strncmp(line,"zaf ",4)&&strcmp(line,"zaf status")&&strcmp(line,"zaf stats")&&strcmp(line,"zaf raw on")&&strcmp(line,"zaf raw off"))||!strncmp(line,"bind ",5)||!strncmp(line,"unbind ",7)||!strcmp(line,"tare")||!strcmp(line,"hx tare")||!strncmp(line,"cal ",4)||!strcmp(line,"hx clear"))){console.println("AUTO owns actuators and sensor configuration; auto off first");return;}
    if(!strncmp(line,"mqtt ",5))mqttCommand(line+5);
    else if(!strcmp(line,"bench wifi save"))console.println(benchProvisionAllowed()&&network.saveCredentials()?"WiFi saved; reset to apply":"Bench WiFi save rejected");
    else if(!strncmp(line,"bench lan ",10))lanCommand(1,line+10,true);
    else if(!strncmp(line,"bench health ",13))lanCommand(0,line+13,true);
    else if(!strncmp(line,"health ",7))lanCommand(0,line+7);
    else if(!strncmp(line,"lan ",4))lanCommand(1,line+4);
    else if(!strncmp(line,"auto ",5))awgCommand(line+5);
    else if(!strncmp(line,"sensor ",7))sensorCommand(line+7);
    else if(!strcmp(line,"help"))help();
    else if(!strcmp(line,"status"))report();
    else if(!strncmp(line,"water ",6))waterCommand(line+6);
    else if(!strcmp(line,"diag")){if(!diagStep)diagStep=1;}
    else if(!strcmp(line,"diag on")){diagPeriodic=true;if(!diagStep)diagStep=1;console.println("Periodic diagnostics ON");}
    else if(!strcmp(line,"diag off")){diagPeriodic=false;console.println("Periodic diagnostics OFF");}
    else if(!strcmp(line,"log quiet")){serviceLogLevel().store(0);console.println("Service log QUIET");}
    else if(!strcmp(line,"log normal")){serviceLogLevel().store(1);console.println("Service log NORMAL");}
    else if(!strcmp(line,"log debug")){serviceLogLevel().store(2);console.println("Service log DEBUG");}
    else if(!strcmp(line,"telemetry on")){setTelemetry(true);}
    else if(!strcmp(line,"telemetry off")){setTelemetry(false);}
    else if(!strncmp(line,"telemetry interval ",19)){char* end=nullptr;const char* arg=line+19;unsigned long sec=strtoul(arg,&end,10);if(end==arg||*end||sec<2||sec>3600)console.println("Telemetry interval rejected: 2..3600 seconds");else{serialIntervalMs=uint32_t(sec)*1000;console.printf("Telemetry interval %lu s (RAM only)\n",sec);}}
    else if(!strcmp(line,"serial probe 0123456789 ABC xyz"))console.println("SERIAL_PROBE PASS");
    else if(!strcmp(line,"memory"))memoryStatus();
    else if(!strcmp(line,"serial stats"))console.printf("SERIAL commands=%lu overflow=%lu max_loop_us=%lu rx_bytes=%lu invalid_bytes=%lu invalid_lines=%lu probe_matches=%lu\n",(unsigned long)commandCount,(unsigned long)overflowCount,(unsigned long)maxLoop,(unsigned long)serialInput.bytes,(unsigned long)serialInput.invalidBytes,(unsigned long)serialInvalidLines,(unsigned long)serialInput.probeMatches);
    // OTA status/check/update are handled before all command gates.
    else if(!strcmp(line,"ota event clear")){if(!maintenance&&!bootPending&&clearEvent())console.println("OTA event discarded explicitly");else console.println("OTA event clear rejected");}
    else if(!strcmp(line,"ota acknowledge")){if(!maintenance&&!bootPending&&safeOta()){if(journal.magic==0x4f544101&&!saveOta(4)){console.println("OTA acknowledge failed: journal write");return;}installer.clear();failedMaintenance=false;console.println("OTA failure acknowledged; compressor not released");}else console.println("OTA acknowledge rejected");}
    // Explicit OTA check is handled above.
    else if(!strcmp(line,"ota cancel")){if(otaRequestPending){ota.cancelOnce();otaRequestPending=false;HttpsTransport::setOtaPriority(false);otaResult="CANCELLED";}console.println("OTA pending request cancelled; in-flight check may finish without install");}
    else if(!strcmp(line,"sync status"))sheets.printSyncStatus(console);
    else if(!strcmp(line,"sync now"))console.println(sheets.syncNow()?"SYNC replay requested":"SYNC not configured or reset required");
    else if(!strcmp(line,"sheets status"))sheets.printStatus(console);
    else if(!strncmp(line,"sheets url ",11))console.println(sheets.stageUrl(line+11)?"Sheets URL staged":"Sheets URL rejected");
    else if(!strncmp(line,"sheets key ",11))console.println(sheets.stageKey(line+11)?"Sheets key staged":"Sheets key rejected");
    else if(!strcmp(line,"sheets save"))console.println(sheets.save()?"Sheets saved; reset to apply":"Rejected: Sheets off, no active sync/upload, valid URL/key and NVS required");
    else if(!strcmp(line,"sheets on")){if(sheets.enable()){if(!sdBootEnabled)lastCloud=millis()-60000;console.println(savePreference("sheetson",true)?"Sheets ON (persistent)":"Sheets ON (RAM only: NVS save failed)");}else console.println("Sheets not configured or reset required");}
    else if(!strcmp(line,"sheets off")){sheets.disable();console.println(savePreference("sheetson",false)?"Sheets OFF (persistent); SD logging continues if enabled; in-flight request may finish":"Sheets OFF (RAM only: NVS save failed)");}
    else if(!strcmp(line,"sheets test"))console.println(cloudSample(true)?"Sheets test queued":"Sheets test rejected: check config or SD enablement and queue");
    else if(!strcmp(line,"hx status"))hx.printStatus(console);
    else if(!strcmp(line,"hx clear"))console.println(pump.safeForTare()&&standbyIdle()&&hx.clear()?"HX saved calibration cleared":"Rejected: need standby, idle HX, and NVS");
    else if(!strncmp(line,"wifi ssid ",10))console.println(network.stageSSID(line+10)?"SSID staged":"SSID rejected");
    else if(!strncmp(line,"wifi password ",14))console.println(network.stagePassword(line+14)?"Password staged":"Password rejected");
    else if(!strcmp(line,"wifi save"))console.println(standbyIdle()&&!hx.busy()&&network.saveCredentials()?"WiFi saved; reset to apply":"Rejected: check standby, credentials, HX and NVS");
    else if(!strcmp(line,"wifi clear"))console.println(standbyIdle()&&!hx.busy()&&network.clearCredentials()?"WiFi override cleared; reset to use build fallback":"Rejected: check standby, HX and NVS");
    else if(!strcmp(line,"wifi status"))network.printWifi(console);
    else if(!strcmp(line,"wifi reconnect"))console.println(network.reconnect()?"WiFi reconnect requested":"WiFi unavailable; check private config");
    else if(!strcmp(line,"time status"))network.printTime(console);
    else if(!strcmp(line,"time sync"))console.println(network.sync()?"NTP sync requested":"NTP request rejected: WiFi not connected");
    else if(!strcmp(line,"version"))console.printf("DEVICE=%s VERSION=%s BUILD=%lu CORE=0.10.21 | on-demand OTA\n",diagDevice,firmwareVersion,(unsigned long)firmwareBuild);
    else if(!strncmp(line,"zaf ",4))zafCommand(line+4);
    else if(!strcmp(line,"inventory")){console.println("JTMP:");tmp.printInventory(console);}
    else if(!strcmp(line,"tare")||!strcmp(line,"hx tare"))console.println(calibrationAllowed()&&hx.tare()?"Tare started":"Rejected: confirmed standby and idle HX required");
    else if(!strncmp(line,"cal ",4)){char* end;float g=strtof(line+4,&end);console.println(end!=line+4&&*end==0&&calibrationAllowed()&&hx.calibrate(g)?"Calibration started":"Rejected");}
    else if(!strncmp(line,"sd ",3))sdCommand(line+3);
    else if(!strncmp(line,"bind ",5)){
      char role[32],romText[32],extra;uint8_t rom[8];int i=-1;
      if(sscanf(line+5,"%31s %31s %c",role,romText,&extra)==2&&(i=parseRole(role))>=0&&parseROM(romText,rom)&&tmp.observed(rom)&&registry.assign(Role(i),Bus::JTMP,rom))console.println("Saved; applies on next scan");else console.println("Rejected: verify role, ROM, bus, inventory and uniqueness");
    }
    else if(!strncmp(line,"unbind ",7)){int i=parseRole(line+7);console.println(i>=0&&registry.clear(Role(i))?"Factory aliases restored":"Rejected");}
    else console.printf("Unknown command; type help (length=%u, rx_bytes=%lu, invalid_bytes=%lu)\n",unsigned(strlen(line)),(unsigned long)serialInput.bytes,(unsigned long)serialInput.invalidBytes);
  }
  // Process at most one full line per loop so protocol servicing is not starved.
  void commands(){
    unsigned budget=100;
    while(budget--&&console.available()){
      auto result=serialInput.feed(console.read());
      if(result==SerialCommandBuffer::NONE)continue;
      if(result==SerialCommandBuffer::READY){command(serialInput.text);}
      else if(result==SerialCommandBuffer::OVERFLOW){++overflowCount;console.println("Command too long; discarded");}
      else {++serialInvalidLines;console.println("SERIAL invalid byte(s); line discarded");}
      serialInput.clear();return;
    }
  }
};
} // namespace suelo
