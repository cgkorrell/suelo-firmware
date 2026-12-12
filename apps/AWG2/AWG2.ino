#include <SueloCore.h>
#include <controllers/BenchAWG.h>
#include "PinConfig.h"
#include "AwgVersion.h"
suelo::BenchAWG app;
void setup(){Serial.setTxBufferSize(2048);Serial.begin(115200);if(!Pins::VERIFIED){Serial.println("PIN MAP UNVERIFIED; hardware disabled");return;}app.begin({Pins::SDA,Pins::SCL,Pins::JTMP,Pins::JFAN,Pins::HX_DAT,Pins::HX_CLK,Pins::FAN,Pins::TIP,Pins::SD_CS,Pins::SD_CLK,Pins::SD_MOSI,Pins::SD_MISO,Pins::ZAF_TX,Pins::ZAF_RX},"AWG2",AwgVersion::VERSION,AwgVersion::BUILD,true,false);}
void loop(){if(Pins::VERIFIED)app.update();delay(1);}
