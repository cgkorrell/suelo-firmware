#pragma once
// Read-only protocol helpers shared by LAN responders. No equipment command parser.
#include <stdint.h>
#include <stddef.h>
#include <cstdio>
#include <cstring>
#include <mbedtls/md.h>
namespace suelo { namespace lanproto {
inline bool hex(const char* s,size_t n){if(!s||strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;return true;}
inline void encode(const uint8_t* b,size_t n,char* out){const char* h="0123456789abcdef";for(size_t i=0;i<n;i++){out[2*i]=h[b[i]>>4];out[2*i+1]=h[b[i]&15];}out[2*n]=0;}
inline bool decodeKey(const char* s,uint8_t* out){if(!hex(s,64))return false;for(size_t i=0;i<32;i++){auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};out[i]=uint8_t(digit(s[i*2])*16+digit(s[i*2+1]));}return true;}
inline bool challenge(const char* q,size_t n,const char* protocol,const char* device,char nonce[33]){
 char prefix[40];int k=snprintf(prefix,sizeof prefix,"%s Q %s ",protocol,device);
 if(!q||k<=0||size_t(k)>=sizeof prefix||n!=size_t(k)+32||memcmp(q,prefix,k))return false;
 memcpy(nonce,q+k,32);nonce[32]=0;return hex(nonce,32);
}
inline bool sign(const uint8_t* key,const char* body,char* out,size_t cap){
 uint8_t raw[32];char tag[65];auto md=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
 if(!md||mbedtls_md_hmac(md,key,32,(const unsigned char*)body,strlen(body),raw))return false;
 encode(raw,32,tag);int n=snprintf(out,cap,"%s %s",body,tag);return n>0&&size_t(n)<cap;
}
constexpr int32_t MISSING=INT32_MIN;
struct Sample {uint32_t at=0;bool valid=false,standby=false,fault=false,equipmentKnown=false;int32_t temp10=MISSING,rh10=MISSING,hxGrams=MISSING;};
inline bool fresh(const Sample& s,uint32_t now){return s.valid&&uint32_t(now-s.at)<=3000;}
inline const char* healthState(const Sample& s,uint32_t now){return fresh(s,now)&&s.equipmentKnown&&s.standby&&!s.fault?"OK":"BUSY";}
inline bool healthBody(char* out,size_t cap,const char* id,const char* nonce,const char* boot,uint32_t up,const Sample& s,uint32_t now){
 int n=snprintf(out,cap,"SUPH1 R %s %s %s %lu %s",id,nonce,boot,(unsigned long)up,healthState(s,now));return n>0&&size_t(n)<cap;
}
inline bool hmiBody(char* out,size_t cap,const char* id,const char* nonce,const char* version,uint32_t build,uint32_t up,const Sample& s,uint32_t now){
 bool f=fresh(s,now);const char* state=!f?"UNKNOWN":s.fault?"FAULT":!s.equipmentKnown?"UNKNOWN":s.standby?"STANDBY":"BUSY";
 int n=snprintf(out,cap,"HMIT1 R %s %s device=%s version=%s build=%lu uptime_s=%lu schema=1 state=%s",id,nonce,id,version,(unsigned long)build,(unsigned long)up,state);
 if(n<0||size_t(n)>=cap)return false;
 if(f&&s.temp10>=-600&&s.temp10<=1000){int x=snprintf(out+n,cap-n," temp_c10=%ld",(long)s.temp10);if(x<0||size_t(x)>=cap-size_t(n))return false;n+=x;}
 if(f&&s.rh10>=0&&s.rh10<=1000){int x=snprintf(out+n,cap-n," rh_pct10=%ld",(long)s.rh10);if(x<0||size_t(x)>=cap-size_t(n))return false;n+=x;}
 if(f&&s.hxGrams>=-1000000&&s.hxGrams<=1000000){int x=snprintf(out+n,cap-n," hx_g=%ld",(long)s.hxGrams);if(x<0||size_t(x)>=cap-size_t(n))return false;}
 // Daily production is not measured by this source. Never send invented water_ml_today.
 return true;
}
}}
