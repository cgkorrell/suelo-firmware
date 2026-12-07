#include "services/OtaManifest.h"
#include <cassert>
#include <string>
#include <iostream>
using namespace suelo;
int main(){
  const std::string good="schema=1\ntarget=AWG1\nversion=0.3.0-rc4a\nbuild=30401\nfile=AWG1_0.3.0-rc4a.bin\nsize=1156000\nsha256="+std::string(64,'a')+"\n";
  OtaManifest m;auto parse=[&](const std::string& s){return parseOtaManifest(s.data(),s.size(),"AWG1",1966080,m);};
  auto change=[&](std::string a,std::string b){auto s=good;auto p=s.find(a);assert(p!=std::string::npos);s.replace(p,a.size(),b);return s;};
  assert(parse(good)&&m.build==30401&&m.size==1156000);
  assert(parse(change("build=30401","build=30402"))&&m.build>30401);
  assert(parse(change("build=30401","build=30400"))&&m.build<30401);
  assert(!parse(change("target=AWG1","target=AWG2")));
  assert(!parse(change("AWG1_0.3.0-rc4a.bin","AWG2_0.3.0-rc4a.bin")));
  assert(!parse(change("AWG1_0.3.0-rc4a.bin","../AWG1_x.bin")));
  assert(!parse(change("AWG1_0.3.0-rc4a.bin","AWG1_..bin")));
  assert(!parse(change("size=1156000","size=1966081")));
  assert(parse(change("size=1156000","size=1966080")));
  assert(!parse(change("size=1156000","size=0")));
  assert(!parse(change("build=30401","build=4294967296")));
  assert(!parse(change("build=30401","build=-1")));
  assert(!parse(change("schema=1","schema=2")));
  assert(!parse(change("sha256=","sha256=g")));
  assert(!parse(good+"build=30402\n"));
  assert(!parse(good+"unexpected=1\n"));
  assert(!parse(good.substr(0,good.find("sha256="))));
  assert(!parse(good+std::string(1024,'x')));
  assert(!parse(good+std::string(1,'\0')));
  std::string crlf;for(char c:good){if(c=='\n')crlf+='\r';crlf+=c;}assert(parse(crlf));
  assert(parse(good.substr(0,good.size()-1)));
  std::cout<<"PASS: OTA manifest parser (21 cases: equal/newer/older, malformed, wrong target, size and hash validation)\n";
}
