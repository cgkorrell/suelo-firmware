#pragma once
#include <SD.h>
#include <SPI.h>
#include "../Health.h"
namespace suelo {class SDCardDriver {public:Health health;void begin(int cs,int clk,int mosi,int miso);bool mount();bool append(const char* path,const char* line);bool selfTest();void end(){drop();}private:int select=-1;bool mounted=false;void drop();};}
