#include <SueloCore.h>
#include <telemetry/PowerTelemetry.h>
#include "PinConfig.h"
suelo::PowerTelemetry telemetry;
void setup(){Serial.begin(115200);Serial.println("PowerMonitor scaffold: pin map and protocols unverified; no hardware enabled");}
void loop(){delay(100);}
