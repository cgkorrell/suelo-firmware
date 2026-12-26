#pragma once
#include "HmiTelemetry.h"
namespace hmi {
enum Page {HOME,WATER,POWER,EVENTS,SYSTEM,AWG1_DETAIL,AWG2_DETAIL,SUP_DETAIL,OTA_MENU};
enum class Link {UNCONFIGURED,WAITING,FRESH,STALE,OFFLINE};
enum class Tone {NEUTRAL,GOOD,WARN,BAD,CYCLE};
inline Link linkState(bool configured,bool wifi,bool fresh,bool ever,bool offline){
 if(fresh)return Link::FRESH;
 if(!configured)return Link::UNCONFIGURED;
 if(!wifi||offline)return Link::OFFLINE;
 return ever?Link::STALE:Link::WAITING;
}
inline Tone equipmentTone(const char* state){
 if(!strcmp(state,"FAULT"))return Tone::BAD;
 if(!strcmp(state,"DEFROST"))return Tone::CYCLE;
 if(!strcmp(state,"OFF")||!strcmp(state,"OFFLINE"))return Tone::NEUTRAL;
 if(!strcmp(state,"OK")||!strcmp(state,"PRODUCING")||!strcmp(state,"RUNNING")||!strcmp(state,"ARMED")||!strcmp(state,"CHARGING")||!strcmp(state,"DISCHARGING"))return Tone::GOOD;
 return Tone::WARN;
}
inline int navPage(int page){return page==OTA_MENU?SYSTEM:page>=AWG1_DETAIL?HOME:page;}
inline int touchPage(int page,int x,int y){
 if(x>=10&&x<470&&y>=259&&y<300)return (x-10)/92;
 if(page==HOME&&x>=10&&x<470&&((y>=52&&y<148)||(y>=153&&y<249))){
  if(y<148)return x<236?AWG1_DETAIL:x>=244?AWG2_DETAIL:page;
  return x<236?POWER:x>=244?SUP_DETAIL:page;
 }
 if(page==WATER&&x>=10&&x<470){if(y>=118&&y<181)return AWG1_DETAIL;if(y>=184&&y<247)return AWG2_DETAIL;}
 if(page==SYSTEM&&x>=18&&x<462&&y>=216&&y<253)return OTA_MENU;
 if(page==OTA_MENU&&x>=370&&x<468&&y>=53&&y<92)return SYSTEM;
 return page;
}
}
