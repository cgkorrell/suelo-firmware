#include "SensorRegistry.h"
#include <Preferences.h>
#include <OneWire.h>
#include <string.h>
namespace suelo {
const Binding factoryBindings[]={
{Role::EvapInlet,Bus::JTMP,{0x28,0x75,0xE6,0xC9,0,0,0,0x81}},
{Role::CompOutlet,Bus::JTMP,{0x28,0x2F,0x87,0xC9,0,0,0,0xBC}},
{Role::EarthOutlet,Bus::JTMP,{0x28,0x5F,0x9B,0xCB,0,0,0,0x7E}},
{Role::EvapInlet,Bus::JTMP,{0x28,0xCA,0x4B,0xD3,0,0,0,0x5E}},
{Role::CompOutlet,Bus::JTMP,{0x28,0x1F,0x29,0xD3,0,0,0,0xE3}},
{Role::EarthOutlet,Bus::JTMP,{0x28,0xF0,0xA0,0xD6,0,0,0,0x57}},
{Role::EarthInlet,Bus::JFAN,{0x28,0xA2,0xB7,0x1A,0,0,0,0x11}},
{Role::Earth60,Bus::JFAN,{0x28,0xAC,0xFC,0xD2,0,0,0,0xBE}},
{Role::Earth120,Bus::JFAN,{0x28,0x46,0x8B,0x1A,0,0,0,0x41}}};
const size_t factoryBindingCount=sizeof(factoryBindings)/sizeof(factoryBindings[0]);
const char* roleName(Role r){static const char* names[]={"EVAP_INLET","COMP_OUTLET","EARTH_TUBE_OUTLET","EARTH_TUBE_INLET","EARTH_TUBE_60","EARTH_TUBE_120"};return uint8_t(r)<6?names[uint8_t(r)]:"UNKNOWN";}
static Bus roleBus(unsigned i){return i<3?Bus::JTMP:Bus::JFAN;}
static bool valid(const uint8_t* r){return r[0]==0x28 && OneWire::crc8(r,7)==r[7];}
static void key(char* k,unsigned i){snprintf(k,8,"role%u",i);}
bool SensorRegistry::load(const char* device){memset(used,0,sizeof used);if(strlen(device)>9)return false;snprintf(ns,sizeof ns,"ds_%s",device);Preferences p;if(!p.begin(ns,false))return false;for(unsigned i=0;i<6;i++){char k[8];key(k,i);uint8_t rom[8];if(p.getBytesLength(k)==8&&p.getBytes(k,rom,8)==8&&valid(rom)){overrides[i].role=Role(i);overrides[i].bus=roleBus(i);memcpy(overrides[i].rom,rom,8);used[i]=true;}}p.end();return true;}
int SensorRegistry::resolve(Bus bus,const uint8_t* rom) const {int result=-1;for(unsigned i=0;i<6;i++)if(used[i]&&overrides[i].bus==bus&&!memcmp(rom,overrides[i].rom,8)){if(result>=0)return -1;result=i;}for(size_t j=0;j<factoryBindingCount;j++){auto &b=factoryBindings[j];unsigned i=uint8_t(b.role);if(!used[i]&&b.bus==bus&&!memcmp(rom,b.rom,8)){if(result>=0&&result!=int(i))return -1;result=i;}}return result;}
bool SensorRegistry::assign(Role role,Bus bus,const uint8_t* rom){unsigned i=uint8_t(role);if(!ns[0]||i>=6||bus!=roleBus(i)||!valid(rom))return false;for(size_t j=0;j<factoryBindingCount;j++)if(!memcmp(rom,factoryBindings[j].rom,8)&&factoryBindings[j].role!=role)return false;for(unsigned j=0;j<6;j++)if(j!=i&&used[j]&&!memcmp(rom,overrides[j].rom,8))return false;Preferences p;if(!p.begin(ns,false))return false;char k[8];key(k,i);bool ok=p.putBytes(k,rom,8)==8;p.end();if(ok){overrides[i].role=role;overrides[i].bus=bus;memcpy(overrides[i].rom,rom,8);used[i]=true;}return ok;}
bool SensorRegistry::clear(Role role){unsigned i=uint8_t(role);if(!ns[0]||i>=6)return false;Preferences p;if(!p.begin(ns,false))return false;char k[8];key(k,i);bool ok=!p.isKey(k)||p.remove(k);p.end();if(ok)used[i]=false;return ok;}
}
