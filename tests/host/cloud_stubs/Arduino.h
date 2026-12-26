#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <string>
#include <cmath>
#include <utility>
using std::isfinite;
class String {
 std::string data;
public:
 String()=default;String(const char* s):data(s?s:""){};
 bool reserve(size_t n){data.reserve(n);return true;}
 String& operator=(const char* s){data=s?s:"";return *this;}
 String& operator+=(const char* s){data+=s;return *this;}
 String& operator+=(char c){data+=c;return *this;}
 String& operator+=(unsigned long v){data+=std::to_string(v);return *this;}
 const char* c_str()const{return data.c_str();}size_t length()const{return data.size();}
 bool startsWith(const char* p)const{return data.rfind(p,0)==0;}
 bool operator==(const char* p)const{return data==p;}
};
constexpr int OUTPUT=1,HIGH=1;
inline uint32_t fakeMillis=0;
inline uint32_t millis(){return fakeMillis;}
inline void pinMode(int,int){}inline void digitalWrite(int,int){}
struct MockESP{uint32_t getFreeHeap(){return 100000;}uint32_t getMinFreeHeap(){return 40000;}};inline MockESP ESP;
struct Print{template<class... A>void printf(const char*,A...){}void println(const char*){}};
struct MockSerial:Print{};inline MockSerial Serial;
