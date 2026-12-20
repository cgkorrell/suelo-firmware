#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <string>
using String=std::string;
constexpr int OUTPUT=1,HIGH=1;
inline uint32_t fakeMillis=0;
inline uint32_t millis(){return fakeMillis;}
inline void pinMode(int,int){}
inline void digitalWrite(int,int){}
struct MockESP{uint32_t getFreeHeap(){return 100000;}};inline MockESP ESP;
struct Print{template<class... A>void printf(const char*,A...){}void println(const char*){}};
struct MockSerial:Print{};inline MockSerial Serial;
