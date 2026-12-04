#include "SHT31Driver.h"
namespace suelo {
static uint8_t crc(const uint8_t* d){uint8_t c=255;for(int i=0;i<2;i++){c^=d[i];for(int b=0;b<8;b++)c=c&128?uint8_t((c<<1)^0x31):uint8_t(c<<1);}return c;}
void SHT31Driver::begin(TwoWire& wire,uint8_t address){w=&wire;addr=address;state=0;when=millis()-2000;}
bool SHT31Driver::command(uint16_t c){w->beginTransmission(addr);w->write(uint8_t(c>>8));w->write(uint8_t(c));return w->endTransmission()==0;}
void SHT31Driver::fail(){temperature.invalidate();humidity.invalidate();state=0;when=millis();}
void SHT31Driver::update(){if(!w)return;uint32_t elapsed=millis()-when;if(state==0){if(elapsed<2000)return;if(!temperature.health.valid){if(!command(0x30A2)){fail();return;}state=1;when=millis();return;}if(!command(0x2400)){fail();return;}state=2;when=millis();return;}if(state==1){if(elapsed<5)return;if(!command(0x2400)){fail();return;}state=2;when=millis();return;}if(elapsed<25)return;uint8_t d[6];if(w->requestFrom(addr,size_t(6))!=6||w->available()<6){while(w->available())w->read();fail();return;}for(auto &b:d)b=w->read();if(crc(d)!=d[2]||crc(d+3)!=d[5]){fail();return;}temperature.set(-45.f+175.f*((uint16_t(d[0])<<8)|d[1])/65535.f);humidity.set(100.f*((uint16_t(d[3])<<8)|d[4])/65535.f);state=0;when=millis();}
}
