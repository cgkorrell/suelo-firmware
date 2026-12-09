#pragma once
struct SPIClass{bool started=false;int clk=-1,miso=-1,mosi=-1,cs=-1;void begin(int a,int b,int c,int d){started=true;clk=a;miso=b;mosi=c;cs=d;}void end(){started=false;}};
inline SPIClass SPI;
