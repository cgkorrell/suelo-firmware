#include "controllers/SerialCommandBuffer.h"
#include <cassert>
#include <string>
using B=suelo::SerialCommandBuffer;
B::Result send(B& b,const std::string& s){B::Result r=B::NONE;for(unsigned char c:s){auto t=b.feed(c);if(t!=B::NONE)r=t;}return r;}
int main(){B b;for(auto cmd:{"telemetry off","diag off","log quiet","version","help","wifi password a b"}){assert(send(b,std::string(cmd)+"\n")==B::READY);assert(std::string(b.text)==cmd);b.clear();}
assert(send(b," \tversion \r")==B::READY);assert(std::string(b.text)=="version");b.clear();assert(b.feed('\n')==B::NONE);
assert(send(b,"serial probe 0123456789 ABC xyz\n")==B::READY);assert(b.probeMatches==1);b.clear();
assert(send(b,std::string(319,'a')+"\n")==B::READY);b.clear();assert(send(b,std::string(320,'a')+"\n")==B::OVERFLOW);b.clear();
assert(send(b,std::string("ver\0sion\n",9))==B::INVALID);b.clear();assert(b.invalidBytes==1);assert(b.feed(-1)==B::NONE);assert(send(b,"version\n")==B::READY);b.clear();assert(send(b," \t\n")==B::NONE);}
