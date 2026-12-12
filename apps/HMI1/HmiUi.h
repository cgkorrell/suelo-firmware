#pragma once
#include "HmiTelemetry.h"
namespace hmi {
enum Page {HOME,WATER,POWER,EVENTS,SYSTEM,AWG1_DETAIL,AWG2_DETAIL,SUP_DETAIL};
enum class Link {UNCONFIGURED,WAITING,FRESH,STALE,OFFLINE};
enum class Tone {NEUTRAL,GOOD,WARN,BAD};
inline Link linkState(bool configured,bool wifi,bool fresh,bool ever,bool offline){
 if(fresh)return Link::FRESH;
 if(!configured)return Link::UNCONFIGURED;
 if(!wifi||offline)return Link::OFFLINE;
 return ever?Link::STALE:Link::WAITING;
}
inline Tone equipmentTone(const char* state){
 if(!strcmp(state,"FAULT"))return Tone::BAD;
 if(!strcmp(state,"OK")||!strcmp(state,"STANDBY")||!strcmp(state,"PRODUCING")||!strcmp(state,"ARMED")||!strcmp(state,"CHARGING")||!strcmp(state,"DISCHARGING"))return Tone::GOOD;
 return Tone::WARN;
}
inline int navPage(int page){return page>=AWG1_DETAIL?HOME:page;}
inline int touchPage(int page,int x,int y){
 if(x>=0&&x<480&&y>=268&&y<300)return x/96;
 if(page==HOME&&x>=8&&x<472&&((y>=36&&y<144)||(y>=150&&y<258))){
  if(y<144)return x<236?AWG1_DETAIL:x>=244?AWG2_DETAIL:page;
  return x<236?POWER:x>=244?SUP_DETAIL:page;
 }
 if(page==WATER&&x>=8&&x<472){if(y>=36&&y<144)return AWG1_DETAIL;if(y>=150&&y<258)return AWG2_DETAIL;}
 return page;
}
}
