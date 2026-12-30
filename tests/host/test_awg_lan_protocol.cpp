#include "../../libraries/SueloCore/src/services/LanTelemetryProtocol.h"
#include "../../apps/SUP1/SupHealth.h"
#include "../../apps/HMI1/HmiLocal.h"
#include <cassert>
#include <string>
#include <iostream>
using namespace suelo::lanproto;
int main(){
 const char* keyhex="000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
 uint8_t key[32];assert(decodeKey(keyhex,key));assert(!decodeKey("bad",key));
 const char* nonce="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",*boot="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
 char parsed[33],body[320],out[400],tag[65];std::string q=std::string("SUPH1 Q AWG2 ")+nonce;
 assert(challenge(q.data(),q.size(),"SUPH1","AWG2",parsed)&&!strcmp(parsed,nonce));
 assert(!challenge(q.data(),q.size(),"HMIT1","AWG2",parsed));assert(!challenge(q.data(),q.size(),"SUPH1","AWG1",parsed));
 q+=' ';assert(!challenge(q.data(),q.size(),"SUPH1","AWG2",parsed));q.pop_back();q.back()='G';assert(!challenge(q.data(),q.size(),"SUPH1","AWG2",parsed));
 Sample s{};s.valid=true;s.equipmentKnown=true;s.at=100;s.standby=true;s.temp10=216;s.rh10=680;
 assert(healthBody(body,sizeof body,"AWG2",nonce,boot,10,s,101));assert(sign(key,body,out,sizeof out));
 suphealth::Monitor monitor;assert(monitor.configure(1,"192.168.1.10",keyhex));auto& peer=monitor.t[1];peer.waiting=true;peer.sent=100;strcpy(peer.challenge,nonce);
 monitor.accept(out,IPAddress(192,168,1,10),101);assert(peer.accepted==1&&peer.state==suphealth::HealthState::OK&&!strcmp(peer.boot,boot));
 s.production=Production::READY;s.operatingSeconds=125;
 assert(healthBody(body,sizeof body,"AWG2",nonce,boot,11,s,102));assert(sign(key,body,out,sizeof out));
 peer.waiting=true;peer.sent=102;strcpy(peer.challenge,nonce);
 monitor.accept(out,IPAddress(192,168,1,10),103);assert(peer.accepted==2&&peer.production==suphealth::Production::READY&&peer.operatingSeconds==125);
 for(auto state:{Production::STARTING,Production::STOPPING}){
  s.production=state;assert(healthBody(body,sizeof body,"AWG2",nonce,boot,12,s,105));assert(sign(key,body,out,sizeof out));
  peer.waiting=true;peer.sent=105;strcpy(peer.challenge,nonce);monitor.accept(out,IPAddress(192,168,1,10),106);
  assert(peer.production==(state==Production::STARTING?suphealth::Production::STARTING:suphealth::Production::STOPPING));
 }
 s.production=Production::READY;
 CommandChallenge gate;gate.issue(nonce,100,11);
 snprintf(body,sizeof body,"SUPH1 C AWG2 %s %s 11 start",nonce,boot);assert(sign(key,body,out,sizeof out));
 assert(gate.consume(out,strlen(out),"AWG1",boot,key,101)==Request::NONE);
 assert(gate.consume(out,strlen(out),"AWG2",nonce,key,101)==Request::NONE);
 assert(gate.consume(out,strlen(out),"AWG2",boot,key,5100)==Request::NONE);
 out[strlen(out)-1]^=1;assert(gate.consume(out,strlen(out),"AWG2",boot,key,101)==Request::NONE);out[strlen(out)-1]^=1;
 assert(gate.consume(out,strlen(out),"AWG2",boot,key,101)==Request::START);
 assert(gate.consume(out,strlen(out),"AWG2",boot,key,102)==Request::NONE);
 gate.issue(nonce,103,11);assert(gate.consume(out,strlen(out),"AWG2",boot,key,104)==Request::NONE);
 gate.issue(nonce,105,12);assert(gate.consume(out,strlen(out),"AWG2",boot,key,106)==Request::NONE);
 gate.issue(nonce,200,13);snprintf(body,sizeof body,"SUPH1 C AWG2 %s %s 13 stop",nonce,boot);assert(sign(key,body,out,sizeof out));assert(gate.consume(out,strlen(out),"AWG2",boot,key,201)==Request::STOP);
 s.standby=false;assert(!strcmp(healthState(s,101),"BUSY"));s.standby=true;s.fault=true;assert(!strcmp(healthState(s,101),"BUSY"));s.fault=false;assert(!strcmp(healthState(s,4000),"BUSY"));assert(!fresh(s,4000));
 s.hxGrams=1250;assert(hmiBody(body,sizeof body,"AWG2",nonce,"0.6.0",60001,10,s,101));assert(strstr(body," hx_g=1250")&&!strstr(body,"water_ml_today="));assert(sign(key,body,out,sizeof out));
 assert(hmi::hmac(key,body,tag));assert(!strcmp(strrchr(out,' ')+1,tag));
 const char* data=strstr(body,"device=");hmi::Sample h;assert(hmi::parse(2,data,strlen(data),101,h));assert(h.build==60001&&h.temp10==216&&h.rh10==680&&h.waterMl==INT32_MIN&&!strcmp(h.state,"STANDBY"));
 assert(hmiBody(body,sizeof body,"AWG2",nonce,"0.6.0",60001,10,s,4000));assert(!strstr(body,"hx_g="));data=strstr(body,"device=");assert(hmi::parse(2,data,strlen(data),4000,h));assert(h.temp10==INT32_MIN&&h.rh10==INT32_MIN&&!strcmp(h.state,"UNKNOWN"));
 s.equipmentKnown=false;assert(!strcmp(healthState(s,101),"BUSY"));assert(hmiBody(body,sizeof body,"AWG2",nonce,"0.6.2",60201,10,s,101));assert(strstr(body,"state=UNKNOWN")&&strstr(body,"temp_c10=216"));
 assert(!hmiBody(body,12,"AWG2",nonce,"0.6.0",60001,10,s,101));assert(!sign(key,"abc",out,12));
 s.equipmentKnown=true;s.standby=false;s.fault=true;s.outlet10=48;s.outletRh10=906;s.dew10=33;s.evap10=34;s.comp10=41;s.earth10=34;s.rssi=-58;
 assert(hmiBody(body,sizeof body,"AWG1",nonce,"0.6.0",60001,10,s,101));data=strstr(body,"device=");assert(hmi::parse(1,data,strlen(data),101,h));assert(!strcmp(h.state,"FAULT")&&h.outletTemp10==48&&h.outletRh10==906&&h.dew10==33&&h.evap10==34&&h.comp10==41&&h.earth10==34&&h.rssi==-58&&h.waterMl==INT32_MIN);
 s.fault=false;s.supCountsValid=true;s.supResets[1]=10;s.supHealth[0]=0;s.supHealth[1]=3;s.supAge[1]=6934;
 char sup[512];assert(hmiBody(sup,sizeof sup,"SUP1",nonce,"0.6.0",60001,10,s,101));assert(!strstr(sup,"token=")&&!strstr(sup,"RESTART_SAFE"));data=strstr(sup,"device=");assert(hmi::parse(0,data,strlen(data),101,h));assert(!strcmp(h.state,"DISARMED")&&h.hb[0]==0&&h.hb[1]==3&&h.watchdog==0&&h.resets[1]==10);assert(sign(key,sup,out,sizeof out));assert(hmi::hmac(key,sup,tag)&&!strcmp(strrchr(out,' ')+1,tag));assert(!hmiBody(sup,sizeof sup,"SUP1",nonce,"0.6.0",60001,10,s,4000));
 s.supCountsValid=false;assert(hmiBody(sup,sizeof sup,"SUP1",nonce,"0.6.0",60001,10,s,101));data=strstr(sup,"device=");assert(hmi::parse(0,data,strlen(data),101,h)&&!h.resetValid[0]&&!h.resetValid[1]);
 Sample power{};power.valid=true;power.equipmentKnown=true;power.at=100;power.displayState="OK";
 power.solarW=684;power.knownSolarW=684;power.solarComplete=true;power.loadW=18;power.loadProvisional=true;
 assert(hmiBody(body,sizeof body,"PMON",nonce,"0.1.2",10201,10,power,101));data=strstr(body,"device=");
 assert(hmi::parse(3,data,strlen(data),101,h)&&h.solarW==684&&h.loadW==18&&h.soc10==INT32_MIN);
 assert(strstr(body,"solar_complete=1")&&strstr(body,"load_provisional=1"));
 power.solarW=MISSING;power.solarComplete=false;power.loadW=0;
 assert(hmiBody(body,sizeof body,"PMON",nonce,"0.1.2",10201,10,power,101));data=strstr(body,"device=");
 assert(hmi::parse(3,data,strlen(data),101,h)&&h.solarW==INT32_MIN&&h.loadW==0);
 assert(strstr(body,"known_solar_w=684")&&strstr(body,"solar_complete=0"));
 assert(hmiBody(body,sizeof body,"PMON",nonce,"0.1.2",10201,10,power,4000));data=strstr(body,"device=");
 assert(hmi::parse(3,data,strlen(data),4000,h)&&h.loadW==INT32_MIN&&h.solarW==INT32_MIN);
 std::cout<<"PASS AWG2 real protocol encoding: SUP1 authenticated parser, HMI1 parser, missing metrics, stale state, invalid queries; no RESTART_SAFE path\n";
}
