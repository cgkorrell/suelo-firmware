#pragma once
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <cstdio>
constexpr int LOW=0,HIGH=1,INPUT=0,OUTPUT=1;
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
inline void portENTER_CRITICAL(portMUX_TYPE*){}
inline void portEXIT_CRITICAL(portMUX_TYPE*){}
inline uint64_t clockUs=0;
inline uint32_t millis(){return uint32_t(clockUs/1000);}
inline uint32_t micros(){return uint32_t(clockUs);}
inline void delayMicroseconds(unsigned n){clockUs+=n;}
inline void pinMode(int,int){}
inline uint32_t adcWord=0;inline unsigned pulses=0;inline bool sck=false,ready=false,afterHigh=true;inline uint64_t raised=0;inline unsigned resets=0;
inline void digitalWrite(int,int value){if(value==HIGH&&!sck){raised=clockUs;sck=true;if(ready)++pulses;}else if(value==LOW&&sck){sck=false;if(clockUs-raised>=60){++resets;ready=false;pulses=0;}else if(pulses==25){ready=!afterHigh;pulses=0;}}}
inline int digitalRead(int){if(sck&&pulses>=1&&pulses<=24)return (adcWord>>(24-pulses))&1u;return ready?LOW:HIGH;}
struct Print{template<class... A>void printf(const char*,A...){} void println(const char* = ""){} };
struct MockSerial:Print{};inline MockSerial Serial;
