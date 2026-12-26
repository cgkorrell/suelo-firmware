#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace supcmd {
inline bool targetAllowed(uint32_t mask, int ch) {
  return mask <= 3 && ch >= 0 && ch < 2 && (mask & (1u << ch)) != 0;
}
inline int policyMask(const char* s) {
  if (!strcmp(s,"policy off")) return 0;
  if (!strcmp(s,"policy awg1")) return 1;
  if (!strcmp(s,"policy awg2")) return 2;
  if (!strcmp(s,"policy both")) return 3;
  return -1;
}
inline bool wordIs(const char* start,const char* end,const char* word) {
  return size_t(end-start)==strlen(word) && !strncmp(start,word,size_t(end-start));
}
inline char* lowerWord(char* p) {
  while (*p && *p!=' ') { if (*p>='A' && *p<='Z') *p=char(*p-'A'+'a'); ++p; }
  return p;
}
inline char* nextWord(char* end) {
  if (!*end) return end;
  char* p=end+1; while (*p==' ') ++p;
  if (p!=end+1) memmove(end+1,p,strlen(p)+1);
  return end+1;
}
inline void trimEnd(char* s) {
  size_t n=strlen(s); while(n && s[n-1]==' ') s[--n]=0;
}
// Only command words are case-folded. Credential values and LAN keys are
// never case-folded. Preserve the exact Wi-Fi/MQTT value after its separator.
inline void normalize(char* s) {
  char* start=s; while (*start==' ') ++start;
  if (start!=s) memmove(s,start,strlen(start)+1);
  char* first=lowerWord(s);
  if (!*first) return;
  const bool config=wordIs(s,first,"wifi") || wordIs(s,first,"mqtt");
  const bool ota=wordIs(s,first,"ota"), health=wordIs(s,first,"health");
  char* second=nextWord(first);
  char* end=lowerWord(second);
  if (config) return; // including empty or space-containing password values
  if (*end) {
    const bool third=(ota && wordIs(second,end,"auto")) || (health && wordIs(second,end,"clear"));
    char* tail=nextWord(end);
    if (third) lowerWord(tail);
  }
  trimEnd(s);
}
// Identical printable command-line limit for USB and MQTT; no per-command token.
inline bool copyMqtt(const uint8_t* payload,size_t length,char* out,size_t capacity) {
  if(!payload||!out||!length||length>=capacity)return false;
  for(size_t i=0;i<length;i++)if(payload[i]<32||payload[i]>126)return false;
  memcpy(out,payload,length);out[length]=0;
  normalize(out);
  return out[0]!=0;
}
}
