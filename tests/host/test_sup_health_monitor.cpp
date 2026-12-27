#include "../../apps/SUP1/SupHealth.h"
#include <cassert>
#include <string>
#include <iostream>
using namespace suphealth;
int main(){Monitor m;const char* key="000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";assert(m.configure(1,"192.168.1.10",key));auto& a=m.t[1];const IPAddress peer(192,168,1,10), wrong(192,168,1,11);
 auto issue=[&](uint32_t now){a.waiting=true;a.sent=now;memset(a.challenge,'a',32);a.challenge[32]=0;};
 auto make=[&](const char* boot,unsigned uptime,const char* state){std::string body=std::string("SUPH1 R AWG2 ")+a.challenge+" "+boot+" "+std::to_string(uptime)+" "+state;char tag[65];assert(mac(a.key,body.c_str(),tag));return body+" "+tag;};
 auto accept=[&](std::string s,const IPAddress& ip,uint32_t now){m.accept(s.data(),ip,now);};
 const char* boot1="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", *boot2="cccccccccccccccccccccccccccccccc";
 issue(100);auto r=make(boot1,100,"OK");auto bad=r;bad.back()=bad.back()=='a'?'b':'a';accept(bad,peer,101);assert(!a.seen&&a.rejected==1);accept(r,wrong,102);assert(!a.seen);accept(r,peer,103);assert(a.seen&&a.accepted==1&&m.fresh(1,103));accept(r,peer,104);assert(a.accepted==1);assert(!m.fresh(1,25103));
 issue(1000);accept(make(boot1,99,"OK"),peer,1001);assert(a.accepted==1);accept(make(boot1,101,"RESTART_SAFE"),peer,1002);assert(a.state==HealthState::RESTART_SAFE);
 issue(11000);accept(make(boot1,111,"RESTART_SAFE"),peer,11001);assert(a.state==HealthState::RESTART_SAFE);issue(12000);accept(make(boot1,112,"BUSY"),peer,12001);assert(a.state==HealthState::BUSY);
 m.beforePulse(1,12002);assert(!strcmp(a.before,boot1));m.afterPulse(1,true,13003);assert(a.result==BootResult::PENDING&&a.verifyAccepted==a.accepted);issue(14000);accept(make(boot2,1,"OK"),peer,14001);assert(a.accepted!=a.verifyAccepted&&strcmp(a.before,a.boot)!=0);
 issue(15000);accept(make(boot2,2,"OK"),peer,20000);assert(a.uptime==1);
 issue(21000);accept(make(boot2,8,"BUSY ON 12345"),peer,21001);assert(a.production==Production::ON&&a.operatingSeconds==12345);
 issue(22000);accept(make(boot2,9,"OK"),peer,22001);assert(a.production==Production::LEGACY);
 m.disconnect();assert(!a.seen&&!a.waiting);
 std::cout<<"PASS production heartbeat parser: HMAC, IP, replay, freshness, uptime, new boot, timeout\n";
}
