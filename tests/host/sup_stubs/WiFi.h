#pragma once
#include <Arduino.h>
#include <string>
struct IPAddress{uint8_t b[4]={};IPAddress()=default;IPAddress(uint8_t a,uint8_t c,uint8_t d,uint8_t e):b{a,c,d,e}{};uint8_t operator[](int i)const{return b[i];}bool operator==(const IPAddress& o)const{return memcmp(b,o.b,4)==0;}std::string toString()const{char x[16];snprintf(x,sizeof x,"%u.%u.%u.%u",b[0],b[1],b[2],b[3]);return x;}bool fromString(const char* s){unsigned a,c,d,e;char x;if(sscanf(s,"%u.%u.%u.%u%c",&a,&c,&d,&e,&x)!=4||a>255||c>255||d>255||e>255)return false;*this=IPAddress(a,c,d,e);return true;}};
constexpr int WL_CONNECTED=3;
struct WiFiMock{int state=WL_CONNECTED;int status(){return state;}};inline WiFiMock WiFi;
