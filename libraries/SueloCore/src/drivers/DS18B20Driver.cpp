#include "DS18B20Driver.h"
#include <string.h>
namespace suelo {
void DS18B20Driver::begin(int pin,Bus b,SensorRegistry& registry){wire.begin(pin);bus=b;reg=&registry;when=millis()-2000;}
void DS18B20Driver::scan(){count=0;clean=true;wire.reset_search();uint8_t r[8];while(wire.search(r)){if(count>=16){clean=false;break;}if(r[0]!=0x28||OneWire::crc8(r,7)!=r[7]){clean=false;continue;}auto &p=probes[count++];memcpy(p.rom,r,8);p.role=reg->resolve(bus,r);p.temp=NAN;p.powered=false;if(wire.reset()){wire.select(r);wire.write(0xB4);p.powered=wire.read_bit();}if(!p.powered)clean=false;}wire.reset_search();}
void DS18B20Driver::readProbe(Probe& p){
  p.temp=NAN;
  if(!p.powered||!wire.reset())return;
  wire.select(p.rom);wire.write(0xBE);uint8_t d[9];bool all0=true,allF=true;
  for(auto &b:d){b=wire.read();all0&=b==0;allF&=b==255;}
  if(all0||allF||OneWire::crc8(d,8)!=d[8])return;
  int bits=9+((d[4]>>5)&3);uint16_t raw=(uint16_t(d[1])<<8)|d[0];
  raw&=uint16_t(0xFFFFu<<(12-bits));float v=int16_t(raw)/16.f;
  if(v>=-55&&v<=125&&v!=85)p.temp=v;
}
void DS18B20Driver::publish(){
  float vals[6];unsigned matches[6]={};for(auto &v:vals)v=NAN;
  for(unsigned i=0;i<count;i++){auto &p=probes[i];if(p.role>=0&&p.role<6){++matches[p.role];vals[p.role]=p.temp;}}
  for(unsigned i=0;i<6;i++)if((i<3)==(bus==Bus::JTMP))readings[i].set(matches[i]==1?vals[i]:NAN);
  converting=false;single=-1;when=millis();
}
void DS18B20Driver::finish(){
  bool done=converting&&wire.read_bit();
  for(unsigned i=0;i<count;i++){if(done)readProbe(probes[i]);else probes[i].temp=NAN;}
  publish();
}
bool DS18B20Driver::startNext(){
  // Mixed or imperfect earth-tube bus: address only confirmed externally powered probes.
  // Never broadcast conversion to an unsupported parasite-powered probe.
  while(++single<int(count)){
    auto &p=probes[single];if(!p.powered||!wire.reset())continue;
    wire.select(p.rom);wire.write(0x44,0);converting=true;when=millis();return true;
  }
  return false;
}
void DS18B20Driver::update(){
  if(!reg)return;
  if(converting){
    if(uint32_t(millis()-when)<800)return;
    if(single<0){finish();return;}
    if(wire.read_bit())readProbe(probes[single]);
    if(!startNext())publish();
    return;
  }
  if(uint32_t(millis()-when)<(bus==Bus::JTMP?200u:2000u))return;
  scan();
  if(clean&&count&&wire.reset()){wire.skip();wire.write(0x44,0);converting=true;when=millis();}
  else if(bus==Bus::JFAN&&count&&startNext())return;
  else finish();
}
bool DS18B20Driver::observed(const uint8_t* rom)const{for(unsigned i=0;i<count;i++)if(!memcmp(rom,probes[i].rom,8))return true;return false;}
void DS18B20Driver::printInventory(Stream& out)const{for(unsigned i=0;i<count;i++){auto &p=probes[i];for(int j=0;j<8;j++)out.printf("%s%02X",j?"-":"",p.rom[j]);out.printf(" %s ",p.role>=0?roleName(Role(p.role)):"UNASSIGNED");if(converting)out.print("conversion pending");else if(isfinite(p.temp))out.printf("%.4f C",p.temp);else out.print("UNAVAILABLE");out.printf(" %s\n",p.powered?"external power":"unsupported power");}}
}
