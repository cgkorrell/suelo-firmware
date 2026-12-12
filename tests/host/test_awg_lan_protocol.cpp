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
 monitor.accept(out,IPAddress(192,168,1,10),101);assert(peer.accepted==1&&peer.state==suphealth::HealthState::OK&&peer.requests==0&&!strcmp(peer.boot,boot));
 s.standby=false;assert(!strcmp(healthState(s,101),"BUSY"));s.standby=true;s.fault=true;assert(!strcmp(healthState(s,101),"BUSY"));s.fault=false;assert(!strcmp(healthState(s,4000),"BUSY"));assert(!fresh(s,4000));
 s.hxGrams=1250;assert(hmiBody(body,sizeof body,"AWG2",nonce,"0.6.0",60001,10,s,101));assert(strstr(body," hx_g=1250")&&!strstr(body,"water_ml_today="));assert(sign(key,body,out,sizeof out));
 assert(hmi::hmac(key,body,tag));assert(!strcmp(strrchr(out,' ')+1,tag));
 const char* data=strstr(body,"device=");hmi::Sample h;assert(hmi::parse(2,data,strlen(data),101,h));assert(h.build==60001&&h.temp10==216&&h.rh10==680&&h.waterMl==INT32_MIN&&!strcmp(h.state,"STANDBY"));
 assert(hmiBody(body,sizeof body,"AWG2",nonce,"0.6.0",60001,10,s,4000));assert(!strstr(body,"hx_g="));data=strstr(body,"device=");assert(hmi::parse(2,data,strlen(data),4000,h));assert(h.temp10==INT32_MIN&&h.rh10==INT32_MIN&&!strcmp(h.state,"UNKNOWN"));
 s.equipmentKnown=false;assert(!strcmp(healthState(s,101),"BUSY"));assert(hmiBody(body,sizeof body,"AWG2",nonce,"0.6.2",60201,10,s,101));assert(strstr(body,"state=UNKNOWN")&&strstr(body,"temp_c10=216"));
 assert(!hmiBody(body,12,"AWG2",nonce,"0.6.0",60001,10,s,101));assert(!sign(key,"abc",out,12));
 std::cout<<"PASS AWG2 real protocol encoding: SUP1 authenticated parser, HMI1 parser, missing metrics, stale state, invalid queries; no RESTART_SAFE path\n";
}
