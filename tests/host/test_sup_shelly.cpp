#include "../../apps/SUP1/SupShellyPolicy.h"
#include <cassert>
int main(){
 using namespace supshelly;using A=Activity;
 assert(demand(Mode::AUTO,A::ACTIVE,A::IDLE,false));
 assert(demand(Mode::AUTO,A::IDLE,A::ACTIVE,false));
 assert(!demand(Mode::AUTO,A::IDLE,A::IDLE,true));
 assert(demand(Mode::AUTO,A::UNKNOWN,A::IDLE,true));
 assert(!demand(Mode::AUTO,A::UNKNOWN,A::IDLE,false));
 assert(demand(Mode::ON,A::IDLE,A::IDLE,false));
 assert(!demand(Mode::OFF,A::ACTIVE,A::ACTIVE,true));
}
