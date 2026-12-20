#pragma once
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <cstdio>
#include <vector>
#define IRAM_ATTR
constexpr int LOW=0,HIGH=1,INPUT=0,OUTPUT=1,CHANGE=2;
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
inline void portENTER_CRITICAL_ISR(portMUX_TYPE*){}
inline void portEXIT_CRITICAL_ISR(portMUX_TYPE*){}
inline void portENTER_CRITICAL(portMUX_TYPE*){}
inline void portEXIT_CRITICAL(portMUX_TYPE*){}
struct MockEdge{uint64_t time;int level;};
inline uint64_t mockTime=0;
inline int mockRx=HIGH,mockTx=HIGH;
inline void (*mockISR)(void*)=nullptr;
inline void* mockArg=nullptr;
inline std::vector<MockEdge> txEdges;
inline uint32_t millis(){return uint32_t(mockTime/1000);}
inline void delayMicroseconds(unsigned n){mockTime+=n;}
inline void pinMode(int,int){}
inline int digitalRead(int){return mockRx;}
inline void digitalWrite(int,int v){if(v!=mockTx){mockTx=v;txEdges.push_back({mockTime,v});}}
inline int digitalPinToInterrupt(int p){return p;}
inline void attachInterruptArg(int,void(*f)(void*),void* a,int){mockISR=f;mockArg=a;}
struct Print{template<class... A>void printf(const char*,A...){} void println(const char* = ""){} };
struct MockSerial:Print{};
inline MockSerial Serial;
