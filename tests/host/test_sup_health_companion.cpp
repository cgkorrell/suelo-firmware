#include "../../libraries/SueloCore/src/services/SupHealthResponder.h"
#include <cassert>
#include <iostream>
int main(){suelo::SupHealthResponder r;r.begin("AWG2");assert(!r.requestRestart(true));assert(!r.configure("bad","bad"));assert(r.configure("192.168.1.224","000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));assert(!r.requestRestart(false));assert(r.requestRestart(true));r.service(false,true);r.cancel();r.service(true,false);assert(r.clear());assert(!r.requestRestart(true));std::cout<<"PASS companion header host smoke test; no real network or AWG hardware\n";}
