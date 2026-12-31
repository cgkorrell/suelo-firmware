// AWG1/AWG2 shared image — v0.8.17 / 81701 — 2026-12-31
#include <SueloCore.h>
#include <controllers/BenchAWG.h>
#include <Preferences.h>
#include "PinConfig.h"
#include "AwgVersion.h"
suelo::BenchAWG app;
static String identity;
static String input;
static bool running=false;
void setup(){
  Serial.setTxBufferSize(2048);Serial.begin(115200);
  Preferences p;if(p.begin("awg_identity",true)){identity=p.getString("device","");p.end();}
  if(identity!="AWG1"&&identity!="AWG2"){identity="";Serial.println("UNCONFIGURED: outputs inactive; enter identity AWG1 or identity AWG2, then reboot");return;}
  app.begin({Pins::SDA,Pins::SCL,Pins::JTMP,Pins::HX_DAT,Pins::HX_CLK,Pins::SD_CS,Pins::SD_CLK,Pins::SD_MOSI,Pins::SD_MISO,Pins::ZAF_TX,Pins::ZAF_RX},identity.c_str(),AwgVersion::VERSION,AwgVersion::BUILD,true,true);running=true;
}
void loop(){
  if(running)app.update();
  else while(Serial.available()){char c=Serial.read();if(c=='\r'||c=='\n'){if(!input.length())continue;if(input=="identity AWG1"||input=="identity AWG2"){Preferences p;String id=input.substring(9);bool ok=p.begin("awg_identity",false);if(ok){ok=p.putString("device",id)==id.length();p.end();}if(ok){Serial.println("Identity saved; rebooting");delay(100);ESP.restart();}else Serial.println("Identity save failed");}else Serial.println("Enter identity AWG1 or identity AWG2");input="";}else if(input.length()<64)input+=c;else input="";}
  delay(1);
}
