#include "../../apps/HMI1/HmiLocal.h"
#include <cassert>
#include <iostream>
int main(){using namespace hmi;Local m;m.load();assert(!m.configured(0));assert(!m.configure(0,"bad","bad"));const char* k="000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";assert(m.configure(2,"192.168.1.122",k));assert(m.configured(2));m.service(10000);assert(m.clear(2)&&!m.configured(2));uint8_t key[32]={};char tag[65];assert(hmac(key,"test",tag)&&hex(tag,64));assert(!hex("xyz",3));std::cout<<"PASS LAN header host smoke test (mock UDP/NVS; HMAC OpenSSL)\n";}
