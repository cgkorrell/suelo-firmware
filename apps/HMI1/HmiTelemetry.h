#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <limits.h>
namespace hmi {
constexpr int DEVICES=4;
constexpr const char* names[]={"SUP1","AWG1","AWG2","PMON"};
constexpr const char* topics[]={"sup1","awg1","awg2","pmon"};
constexpr uint32_t FRESH_MS=45000;
struct Sample { bool valid=false; uint32_t uptime=0,build=0,received=0; char version[40]={},state[20]={}; int fault=-1,armed=-1,mask=-1,remote=-1; uint32_t resets[2]={0,0}; bool resetValid[2]={false,false}; int hb[2]={-1,-1},watchdog=-1; int32_t outletTemp10=INT32_MIN,outletRh10=INT32_MIN,dew10=INT32_MIN,evap10=INT32_MIN,comp10=INT32_MIN,earth10=INT32_MIN,hxGrams=INT32_MIN,rssi=INT32_MIN; int32_t temp10=INT32_MIN,rh10=INT32_MIN,waterMl=INT32_MIN,soc10=INT32_MIN,solarW=INT32_MIN,loadW=INT32_MIN; };
inline bool field(const char* b,const char* key,char* out,size_t cap){size_t k=strlen(key);const char* p=b;while(*p){while(*p==' ')++p;const char* e=strchr(p,' ');if(!e)e=p+strlen(p);if(size_t(e-p)>k+1&&!strncmp(p,key,k)&&p[k]=='='){size_t n=e-p-k-1;if(n>=cap)return false;memcpy(out,p+k+1,n);out[n]=0;return true;}p=e;}return false;}
inline bool u32(const char* s,uint32_t& v){if(!*s||strlen(s)>10)return false;uint64_t x=0;for(;*s;s++){if(*s<'0'||*s>'9')return false;x=x*10+(*s-'0');if(x>UINT32_MAX)return false;}v=uint32_t(x);return true;}
inline bool number(const char* p,const char* key,uint32_t& v){char b[16];return field(p,key,b,sizeof b)&&u32(b,v);}
inline int bounded(const char* p,const char* key,int max){uint32_t n;return number(p,key,n)&&n<=uint32_t(max)?int(n):-1;}
inline int32_t metric(const char* p,const char* key,int lo,int hi){char b[16];uint32_t n; if(!field(p,key,b,sizeof b))return INT32_MIN;bool neg=b[0]=='-';if(!u32(b+neg,n)||n>INT32_MAX)return INT32_MIN;int v=neg?-int(n):int(n);return v>=lo&&v<=hi?v:INT32_MIN;}
inline bool safeWord(const char* p){if(!*p)return false;for(;*p;p++)if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||*p=='.'||*p=='-'||*p=='_'))return false;return true;}
// SUP1 uses existing key=value messages. Other sources use proposed HMI schema v1.
// Only allowlisted fields retained: never store raw token, last=, credentials, or arbitrary text.
inline bool parse(int d,const char* p,size_t len,uint32_t now,Sample& out){if(d<0||d>=DEVICES||!p||!len||len>850||memchr(p,0,len))return false;char b[851];memcpy(b,p,len);b[len]=0;for(size_t i=0;i<len;i++)if(b[i]<32||b[i]>126)return false;
 char id[12];Sample s;if(!field(b,"device",id,sizeof id)||strcmp(id,names[d])||!field(b,"version",s.version,sizeof s.version)||!safeWord(s.version)||!number(b,"build",s.build)||!s.build||!number(b,"uptime_s",s.uptime))return false;
 if(d==0){s.fault=bounded(b,"fault",1);s.armed=bounded(b,"armed",1);s.mask=bounded(b,"mask",3);s.remote=bounded(b,"remote",1);if(s.fault<0||s.armed<0||s.mask<0||s.remote<0)return false;strcpy(s.state,s.fault?"FAULT":s.armed?"ARMED":"DISARMED");s.resetValid[0]=number(b,"lifetime_awg1",s.resets[0]);s.resetValid[1]=number(b,"lifetime_awg2",s.resets[1]);s.hb[0]=bounded(b,"hb1",4);s.hb[1]=bounded(b,"hb2",4);s.watchdog=bounded(b,"watchdog",1);}
 else {if(bounded(b,"schema",1)!=1)return false;char state[20];if(field(b,"state",state,sizeof state)&&(!strcmp(state,"OK")||!strcmp(state,"BUSY")||!strcmp(state,"STANDBY")||!strcmp(state,"PRODUCING")||!strcmp(state,"FAULT")||!strcmp(state,"CHARGING")||!strcmp(state,"DISCHARGING")))strcpy(s.state,state);else strcpy(s.state,"UNKNOWN");s.temp10=metric(b,"temp_c10",-600,1000);s.rh10=metric(b,"rh_pct10",0,1000);s.waterMl=metric(b,"water_ml_today",0,100000000);s.soc10=metric(b,"soc_pct10",0,1000);s.solarW=metric(b,"solar_w",0,1000000);s.loadW=metric(b,"load_w",0,1000000);s.outletTemp10=metric(b,"outlet_c10",-600,1000);s.outletRh10=metric(b,"outlet_rh_pct10",0,1000);s.dew10=metric(b,"dew_c10",-1000,1000);s.evap10=metric(b,"evap_c10",-1000,1500);s.comp10=metric(b,"comp_c10",-1000,1500);s.earth10=metric(b,"earth_c10",-1000,1500);s.hxGrams=metric(b,"hx_g",-1000000,1000000);s.rssi=metric(b,"rssi_dbm",-127,0);}
 s.received=now;s.valid=true;out=s;return true;}
struct Feed {Sample sample{};bool confirmed=false,offline=false;void clear(){confirmed=false;offline=false;sample=Sample{};}void ingest(const Sample& next,bool authenticated){confirmed=authenticated||(!offline&&sample.valid&&uint32_t(next.received-sample.received)<=FRESH_MS&&next.uptime>sample.uptime);offline=false;sample=next;}bool fresh(uint32_t now)const{return confirmed&&!offline&&sample.valid&&uint32_t(now-sample.received)<=FRESH_MS;}};
inline const Sample* select(const Feed& local,const Feed& cloud,uint32_t now){return local.fresh(now)?&local.sample:cloud.fresh(now)?&cloud.sample:nullptr;}
}
