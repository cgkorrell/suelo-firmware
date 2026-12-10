#include "controllers/RecoveryInhibit.h"
#include <cassert>
#include <cstdio>
using R=suelo::RecoveryInhibit;
int main(){
  {R r;assert(r.tick(0,false,false,false,false,false,false)==R::NONE&&!r.ready());assert(r.tick(1,true,false,false,false,false,false)==R::NONE&&r.ready());assert(r.tick(2,true,true,true,false,false,false)==R::NONE&&r.ready()); // intentional manual operation not interrupted
   r.observeLoss(false);assert(!r.ready());assert(r.tick(10000,true,true,true,false,false,false)==R::INHIBIT);assert(r.tick(10001,true,true,true,false,true,false)==R::NONE);assert(r.tick(10002,true,true,false,true,false,false)==R::NONE&&r.ready());}
  {R r;assert(r.tick(0,true,true,false,false,false,false)==R::INHIBIT);assert(r.tick(1,true,true,false,false,false,false)==R::MUTE&&r.state==R::FAILED);assert(r.tick(5000,true,true,true,false,false,false)==R::NONE&&!r.ready());}
  {R r;assert(r.tick(0,true,true,true,false,false,false)==R::INHIBIT);assert(r.tick(10000,true,true,true,false,true,false)==R::MUTE);}
  {R r;assert(r.tick(0,true,true,true,false,false,false)==R::INHIBIT);assert(r.tick(1,false,false,false,false,true,false)==R::MUTE);}
  {R r;assert(r.tick(0,true,true,false,true,false,false)==R::NONE&&r.ready());}
  {R r;assert(r.tick(0,true,true,true,false,false,true)==R::NONE&&!r.ready());}
  std::puts("PASS recovery inhibit: boot, link recovery, no interference with manual operation, one attempt, timeout, failure latch");
}
