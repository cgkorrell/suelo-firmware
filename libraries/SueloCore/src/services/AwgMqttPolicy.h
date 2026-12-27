#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace suelo { namespace awgmqtt {
// MQTT accepts the same printable, newline-free command lines as USB serial.
// MQTT broker login uses existing username/password; experimental AWG TLS does not authenticate the server.
constexpr size_t COMMAND_CAPACITY=320;
inline bool parse(const char* bytes,size_t n,char* out,size_t cap){
  if(!bytes||!out||!n||!cap||n>=cap||n>=COMMAND_CAPACITY)return false;
  size_t first=0,last=n;
  while(first<last&&(bytes[first]==' '||bytes[first]=='\t'))++first;
  while(last>first&&(bytes[last-1]==' '||bytes[last-1]=='\t'))--last;
  if(first==last)return false;
  for(size_t i=first;i<last;++i){
    unsigned char c=static_cast<unsigned char>(bytes[i]);
    if(c!='\t'&&(c<32||c>126))return false;
  }
  memcpy(out,bytes+first,last-first);out[last-first]=0;return true;
}
inline bool dispatchable(uint32_t now,uint32_t received,uint32_t requestSession,uint32_t session,bool online,bool blocked){
  return online&&!blocked&&requestSession==session&&uint32_t(now-received)<2000;
}
}}
