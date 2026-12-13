#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace suelo {
class SerialCommandBuffer {
public:
  enum Result { NONE, READY, INVALID, OVERFLOW };
  char text[320]{};
  size_t used=0;
  uint32_t bytes=0, invalidBytes=0, lines=0, probeMatches=0;
  bool bad=false, full=false;
  // No received text or raw byte values are logged: commands may contain secrets.
  Result feed(int v) {
    if(v<0 || v>255) return NONE;
    ++bytes;
    if(v=='\r'||v=='\n') {
      if(!used&&!bad&&!full) return NONE;
      ++lines;
      if(full) return OVERFLOW;
      if(bad) return INVALID;
      size_t a=0,b=used;
      while(a<b&&(text[a]==' '||text[a]=='\t')) ++a;
      while(b>a&&(text[b-1]==' '||text[b-1]=='\t')) --b;
      memmove(text,text+a,b-a); text[b-a]=0;
      if(!text[0]) { clear(); return NONE; }
      if(!strcmp(text,"serial probe 0123456789 ABC xyz")) ++probeMatches;
      return READY;
    }
    if(v!='\t'&&(v<32||v>126)) { ++invalidBytes; bad=true; return NONE; }
    if(used>=sizeof(text)-1) { full=true; return NONE; }
    if(!bad&&!full) text[used++]=char(v);
    return NONE;
  }
  void clear(){memset(text,0,sizeof text);used=0;bad=false;full=false;}
};
}
