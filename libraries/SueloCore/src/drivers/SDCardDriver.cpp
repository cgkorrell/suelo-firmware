#include "SDCardDriver.h"
#include <string.h>
namespace suelo {
void SDCardDriver::begin(int cs,int clk,int mosi,int miso){select=cs;SPI.begin(clk,miso,mosi,cs);}
void SDCardDriver::drop(){SD.end();mounted=false;}
bool SDCardDriver::mount(){if(select<0)return false;if(!mounted)mounted=SD.begin(select,SPI,4000000);health.mark(mounted);return mounted;}
bool SDCardDriver::append(const char* path,const char* line){if(!mount())return false;File f=SD.open(path,FILE_APPEND);bool ok=f&&f.print(line)==strlen(line);if(f)f.close();health.mark(ok);if(!ok)drop();return ok;}
bool SDCardDriver::selfTest(){if(!mount())return false;char path[40];snprintf(path,sizeof path,"/suelo_%08lx.tmp",(unsigned long)millis());if(SD.exists(path))return false;const char* msg="SUELO TEST\n";File f=SD.open(path,FILE_WRITE);bool ok=f&&f.print(msg)==strlen(msg);if(f)f.close();if(ok){f=SD.open(path,FILE_READ);char b[16]={};ok=f&&f.readBytes(b,strlen(msg))==strlen(msg)&&!memcmp(b,msg,strlen(msg))&&!f.available();if(f)f.close();}if(SD.exists(path)&&!SD.remove(path))ok=false;health.mark(ok);if(!ok)drop();return ok;}
}
