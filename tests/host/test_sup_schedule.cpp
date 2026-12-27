#include "../../apps/SUP1/SupSchedule.h"
#include <cassert>
int main(){using namespace supsite;
 assert(select(0,3,3,10,20)==0);assert(select(1,3,0,20,10)==2);assert(select(1,3,2,0,100)==2);
 assert(select(2,3,1,0,0)==3);assert(select(1,1,2,0,0)==1);assert(select(2,0,3,0,0)==0);
 // Losing a selected device does not request STOP, including pending START.
 assert(updatePending(2,2,0,0,1,1)==0);
 assert(updatePending(0,2,1,1,1,1)==1);
 assert(updatePending(0,3,1,3,2,1)==2);
 assert(updatePending(0,0,0,0,1,0)==3);
 assert(updatePending(3,0,2,2,1,1)==3);
 assert(demand(false,25,80,90,2000,15,60,30,60,500,1000)==0);
 assert(demand(true,25,80,50,2000,15,60,30,60,500,1000)==1);
 assert(demand(true,25,80,90,2000,15,60,30,60,500,1000)==2);
 assert(demand(true,25,40,90,2000,15,60,30,60,500,1000)==0);
 assert(startDue(false,0,0));assert(!startDue(true,9999,0));assert(startDue(true,10000,0));
 assert(commandRetryAllowed(1,0,0));assert(commandRetryAllowed(2,20000,0));assert(!commandRetryAllowed(3,20000,0));
 assert(!commandRetryAllowed(2,23000,0));assert(!commandAckTimedOut(31999,0));assert(commandAckTimedOut(32000,0));
 assert(commandRetryAllowed(2,5,UINT32_MAX-20));assert(!commandAckTimedOut(5,UINT32_MAX-20));
}
