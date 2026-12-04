#include "FanDriver.h"
#include <esp_arduino_version.h>
namespace suelo {
void FanDriver::begin(int pin){gpio=pin;pinMode(gpio,INPUT);}
bool FanDriver::benchDuty(unsigned percent){if(gpio<0||percent>100)return false;if(!attached){
#if ESP_ARDUINO_VERSION_MAJOR >= 3
if(!ledcAttach(gpio,5000,8))return false;
#else
if(ledcSetup(0,5000,8)<=0)return false;ledcAttachPin(gpio,0);
#endif
attached=true;}
#if ESP_ARDUINO_VERSION_MAJOR >= 3
if(!ledcWrite(gpio,(percent*255+50)/100)){release();return false;}
#else
ledcWrite(0,(percent*255+50)/100);
#endif
since=millis();return true;}
void FanDriver::release(){if(!attached)return;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
ledcWrite(gpio,0);ledcDetach(gpio);
#else
ledcWrite(0,0);ledcDetachPin(gpio);
#endif
pinMode(gpio,INPUT);attached=false;}
void FanDriver::update(){if(attached&&uint32_t(millis()-since)>=30000)release();}
}
