#include "../../libraries/SueloCore/src/services/AwgMqttPolicy.h"
#include <cassert>
#include <cstdio>
#include <string>
using namespace suelo::awgmqtt;
static Parsed p(const std::string& s){return parse(s.data(),s.size());}
int main(){
  const std::string token="0123456789abcdef0123456789abcdef";
  Gate g;g.issue(token.c_str(),100);
  assert(p("status").cmd==STATUS&&p("diag").cmd==DIAG);
  assert(p("ota status").cmd==OTA_STATUS);
  assert(p("ota check").cmd==INVALID&&p("ota update").cmd==INVALID);
  assert(p("ota check "+token).cmd==OTA_CHECK&&p("ota update "+token).cmd==OTA_UPDATE);
  assert(p("zaf arm").cmd==INVALID);
  assert(p("zaf power toggle "+token).cmd==INVALID);
  assert(p("mqtt clear "+token).cmd==INVALID);
  assert(p("auto on "+token+" ").cmd==INVALID);
  assert(p("auto on "+token+"\n").cmd==INVALID);
  assert(p("auto on "+std::string(32,'G')).cmd==INVALID);
  assert(p(std::string("stop\0",5)+token).cmd==INVALID);
  assert(p("stop "+token).cmd==STOP);
  assert(p("start").cmd==INVALID&&p("reboot").cmd==INVALID&&p("reset").cmd==INVALID);
  assert(p("start "+token).cmd==START&&p("reboot "+token).cmd==REBOOT&&p("reset "+token).cmd==RESET);
  g.issue(token.c_str(),100);assert(g.consume(p("start "+token),101));assert(!g.consume(p("reset "+token),102));g.issue(token.c_str(),100);
  assert(!g.consume(p("status"),101));
  assert(g.consume(p("zaf arm "+token),101));
  assert(!g.consume(p("zaf arm "+token),102));
  g.issue(token.c_str(),100);assert(!g.consume(p("auto on "+token),120100));
  g.issue(token.c_str(),UINT32_MAX-10);assert(g.consume(p("auto off "+token),20));
  g.issue(token.c_str(),0);g.clear();assert(!g.consume(p("stop "+token),1));
  assert(dispatchable(100,99,3,3,true,false));
  assert(!dispatchable(2100,100,3,3,true,false));
  assert(!dispatchable(100,99,3,4,true,false));
  assert(!dispatchable(100,99,3,3,false,false));
  assert(!dispatchable(100,99,3,3,true,true));
  puts("AWG MQTT policy PASS");
}
