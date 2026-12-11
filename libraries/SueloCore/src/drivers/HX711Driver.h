#pragma once
#include "HX711SampleGuard.h"
#include "../Health.h"
namespace suelo {
class HX711Driver {
public:
  Reading grams; Health health; long raw=0;
  void begin(int dat,int clk,const char* device);
  void update(bool allowSave);
  bool tare(); bool calibrate(float mass); bool clear(); void printStatus() const;
  bool calibrated() const {return zeroed&&isfinite(scale)&&scale!=0;}
  bool busy() const {return job!=0;}
private:
  HX711SampleGuard guard; uint8_t job=0,n=0; int64_t sum=0;
  double zero=0,scale=0,known=0; bool zeroed=false,saved=false;
  uint32_t started=0,last=0,resetAt=0,lastReadUs=0;
  uint32_t rejected=0,recoveries=0,recovered=0,fastReads=0,stuckReads=0,noEdge=0,timeouts=0;
  bool settling=true,faulted=false,haveRead=false,earlyReported=false;uint8_t goodRun=0;
  void recover(uint32_t now);void reject(uint32_t now,const char* reason);
  bool readReady(int32_t& value,bool& busyAfter); char ns[16]{}; int dataPin=-1,clockPin=-1;
  bool persist(double z,double s,bool valid);
};
}
