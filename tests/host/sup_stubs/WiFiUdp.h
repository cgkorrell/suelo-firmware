#pragma once
#include "WiFi.h"
struct WiFiUDP {int begin(uint16_t){return 1;}void stop(){}int parsePacket(){return 0;}IPAddress remoteIP(){return {};}uint16_t remotePort(){return 42100;}int read(uint8_t*,size_t){return 0;}int beginPacket(IPAddress,uint16_t){return 1;}size_t write(const uint8_t*,size_t n){return n;}int endPacket(){return 1;}};
