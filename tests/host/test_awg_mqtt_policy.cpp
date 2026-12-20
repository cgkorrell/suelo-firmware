#include "../../libraries/SueloCore/src/services/AwgMqttPolicy.h"
#include "../../libraries/SueloCore/src/controllers/AwgWaterAccounting.h"
#include <cassert>
#include <cstdio>
#include <string>
using namespace suelo::awgmqtt;
static bool p(const std::string& s){char out[COMMAND_CAPACITY]{};return parse(s.data(),s.size(),out,sizeof out);}
int main(){
  char out[COMMAND_CAPACITY]{};
  assert(parse("  stop  ",8,out,sizeof out)&&!strcmp(out,"stop"));
  assert(p("status")&&p("diag")&&p("ota status")&&p("ota check")&&p("ota update"));
  assert(p("zaf power toggle")&&p("mqtt clear")&&p("wifi ssid RANCH"));
  assert(p("tare")&&p("water seed 23697")&&p("start")&&p("reset"));
  assert(!p("")&&!p("  ")&&!p("stop\n")&&!p(std::string("stop\\0reset",10)));
  assert(!p(std::string(COMMAND_CAPACITY,'A')));
  assert(dispatchable(100,99,3,3,true,false));
  assert(!dispatchable(2100,100,3,3,true,false));
  assert(!dispatchable(100,99,3,4,true,false));
  assert(!dispatchable(100,99,3,3,false,false));
  assert(!dispatchable(100,99,3,3,true,true));
  suelo::AwgWaterAccounting w{};
  uint32_t produced=0,transferred=0;
  assert(w.observe(23656,0,produced,transferred));
  assert(!w.observe(-41,10000,produced,transferred));
  assert(w.observe(-41,16000,produced,transferred));
  assert(transferred==23697&&produced==0&&w.transferredMl==23697);
  assert(!w.observe(-10,30000,produced,transferred));
  assert(w.observe(-8,36000,produced,transferred));
  assert(produced==33&&w.producedMl==33);
  auto saved=w;saved.pendingGrams=INT32_MIN;saved.pendingAt=0;
  assert(saved.valid()&&saved.transferredMl==23697&&saved.producedMl==33);
  puts("AWG MQTT policy and water accounting PASS");
}
