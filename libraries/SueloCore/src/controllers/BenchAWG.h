#pragma once
#include <Wire.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/SHT31Driver.h"
#include "../drivers/DS18B20Driver.h"
#include "../drivers/HX711Driver.h"
#include "../drivers/FanDriver.h"
#include "../drivers/SDCardDriver.h"
#include "../drivers/TippingBucketDriver.h"
#include "../telemetry/AWGTelemetry.h"
#include "../config/SystemConfig.h"
namespace suelo {
struct AWGPins {int sda,scl,jtmp,jfan,hxDat,hxClk,fan,tip,sdCs,sdClk,sdMosi,sdMiso,zafTx,zafRx;};
class BenchAWG {public: void begin(const AWGPins& p,const char* id){pinMode(p.zafTx,INPUT);pinMode(p.zafRx,INPUT);fan.begin(p.fan);if(!registry.load(id))Serial.println("Registry persistence unavailable");wirePins=p;wireRetry=millis()-2000;tmp.begin(p.jtmp,Bus::JTMP,registry);earth.begin(p.jfan,Bus::JFAN,registry);hx.begin(p.hxDat,p.hxClk);tip.begin(p.tip);sd.begin(p.sdCs,p.sdClk,p.sdMosi,p.sdMiso);Serial.println("BENCH ONLY; outputs disabled. Commands: inventory, bind ROLE ROM, unbind ROLE, tare, cal GRAMS, sd test");}
void update(){if(!wireReady&&millis()-wireRetry>=2000){wireRetry=millis();wireReady=Wire.begin(wirePins.sda,wirePins.scl,100000);if(wireReady){Wire.setTimeOut(50);inlet.begin(Wire,0x44);outlet.begin(Wire,0x45);}}if(wireReady){inlet.update();outlet.update();}tmp.update();earth.update();hx.update();fan.update();commands();if(millis()-lastPrint>=SystemConfig::PRINT_INTERVAL_MS){lastPrint=millis();snapshot();report();}}
private: AWGPins wirePins{};bool wireReady=false;uint32_t wireRetry=0,lastPrint=0;SensorRegistry registry;SHT31Driver inlet,outlet;DS18B20Driver tmp,earth;HX711Driver hx;FanDriver fan;SDCardDriver sd;TippingBucketDriver tip;AWGTelemetry data;char line[100]={};size_t len=0;bool overflow=false;
void snapshot(){data.inletC=inlet.temperature;data.inletRH=inlet.humidity;data.outletC=outlet.temperature;data.outletRH=outlet.humidity;for(int i=0;i<6;i++)data.ds[i]=(i<3?tmp:earth).readings[i];data.weightG=hx.grams;data.tips=tip.count();}
void printReading(const char* name,const Reading& r){Serial.printf("%s: ",name);if(r.fresh(6000))Serial.printf("%.3f",r.value);else Serial.print("UNAVAILABLE");Serial.printf(" | OK=%lu FAIL=%lu\n",(unsigned long)r.health.ok,(unsigned long)r.health.fail);}
void report(){printReading("SHT_INLET_C",data.inletC);printReading("SHT_INLET_RH",data.inletRH);printReading("SHT_OUTLET_C",data.outletC);printReading("SHT_OUTLET_RH",data.outletRH);for(int i=0;i<6;i++)printReading(roleName(Role(i)),data.ds[i]);Serial.printf("HX raw=%ld valid=%d job=%d; tips=%lu\n",hx.raw,hx.health.valid,hx.busy(),(unsigned long)data.tips);printReading("HX_GRAMS",data.weightG);}
static int parseRole(const char* n){for(int i=0;i<6;i++)if(!strcmp(n,roleName(Role(i))))return i;return -1;}
static bool parseROM(const char* s,uint8_t* rom){if(strlen(s)!=23)return false;for(int i=0;i<8;i++){unsigned v;char c[3]={s[i*3],s[i*3+1],0};if(!isxdigit(c[0])||!isxdigit(c[1])||(i<7&&s[i*3+2]!='-')||sscanf(c,"%x",&v)!=1)return false;rom[i]=v;}return true;}
void command(){if(!strcmp(line,"inventory")){Serial.println("JTMP:");tmp.printInventory(Serial);Serial.println("JFAN:");earth.printInventory(Serial);}else if(!strcmp(line,"tare"))Serial.println(hx.tare()?"Tare started":"Busy");else if(!strncmp(line,"cal ",4)){char* end;float g=strtof(line+4,&end);Serial.println(*end==0&&hx.calibrate(g)?"Calibration started":"Rejected");}else if(!strcmp(line,"sd test"))Serial.println(sd.selfTest()?"SD PASS":"SD FAIL");else if(!strncmp(line,"bind ",5)){char role[32],romText[32],extra;uint8_t rom[8];int i=-1;if(sscanf(line+5,"%31s %31s %c",role,romText,&extra)==2&&(i=parseRole(role))>=0&&parseROM(romText,rom)&&(i<3?tmp:earth).observed(rom)&&registry.assign(Role(i),i<3?Bus::JTMP:Bus::JFAN,rom))Serial.println("Saved; applies on next scan");else Serial.println("Rejected: verify role, ROM, bus, inventory and uniqueness");}else if(!strncmp(line,"unbind ",7)){int i=parseRole(line+7);Serial.println(i>=0&&registry.clear(Role(i))?"Factory aliases restored":"Rejected");}else Serial.println("Unknown command");}
void commands(){while(Serial.available()){char c=Serial.read();if(c=='\r'||c=='\n'){if(len&&!overflow){line[len]=0;command();}len=0;overflow=false;}else if(len<sizeof line-1&&!overflow)line[len++]=c;else overflow=true;}}
};}
