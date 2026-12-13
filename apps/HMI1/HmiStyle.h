#pragma once
#include <stdint.h>
#include <stddef.h>
namespace hmi {
namespace style {
constexpr uint16_t rgb(unsigned r,unsigned g,unsigned b){return uint16_t(((r&248)<<8)|((g&252)<<3)|(b>>3));}
constexpr uint16_t BG=rgb(244,246,243), PANEL=rgb(255,255,255), INK=rgb(22,48,45), MUTED=rgb(99,113,108), DEEP=rgb(16,42,41), GOOD=rgb(28,112,94), WARN=rgb(138,94,39), BAD=rgb(167,63,62), STROKE=rgb(220,228,223), NAV=rgb(234,240,235), LIGHT_INK=rgb(215,231,220), LIGHT_GOOD=rgb(169,222,199), AMBER_BG=rgb(255,240,212), GREEN_BG=rgb(224,241,230), RED_BG=rgb(252,233,231);
inline unsigned bars(bool connected,int rssi){return !connected?0:rssi>=-50?4:rssi>=-65?3:rssi>=-75?2:1;}
inline uint16_t blend(uint16_t fg,uint16_t bg,unsigned a){ // coverage: 0..4
 return uint16_t(((((fg>>11)*a+(bg>>11)*(4-a)+2)/4)<<11)|(((((fg>>5)&63)*a+((bg>>5)&63)*(4-a)+2)/4)<<5)|(((fg&31)*a+(bg&31)*(4-a)+2)/4));
}
// Bounded UTF-8 decoder. Unsupported characters render as '?'.
inline uint16_t next(const char*& p){unsigned c=(unsigned char)*p++;if(c<128)return c;if(c>=0xc2&&c<=0xdf&&((unsigned char)*p&0xc0)==0x80){return uint16_t(((c&31)<<6)|((unsigned char)*p++&63));}if(c>=0xe0&&c<=0xef&&p[0]&&p[1]&&((unsigned char)p[0]&0xc0)==0x80&&((unsigned char)p[1]&0xc0)==0x80){uint16_t v=((c&15)<<12)|(((unsigned char)p[0]&63)<<6)|((unsigned char)p[1]&63);p+=2;return v;}return '?';}
struct Glyph {char base;char accent;};
inline Glyph glyph(uint16_t u){switch(u){
 case 0x00e1:return {'a','\''};case 0x00e9:return {'e','\''};case 0x00ed:return {'i','\''};case 0x00f3:return {'o','\''};case 0x00fa:return {'u','\''};
 case 0x00c1:return {'A','\''};case 0x00c9:return {'E','\''};case 0x00cd:return {'I','\''};case 0x00d3:return {'O','\''};case 0x00da:return {'U','\''};
 case 0x00f1:return {'n','~'};case 0x00d1:return {'N','~'};case 0x00fc:return {'u','"'};case 0x00dc:return {'U','"'};
 case 0x00b0:return {'o','d'};case 0x2014:case 0x2013:case 0x2212:return {'-','w'};case 0x00b7:return {'.','m'};case 0x203a:return {'>',0};case 0x00bf:return {'?','i'};case 0x00a1:return {'!','i'};
 default:return {u>=32&&u<=126?char(u):'?',0};}}
inline int floorDiv(int n,int d){return n>=0?n/d:-((-n+d-1)/d);}
inline int ceilDiv(int n,int d){return -floorDiv(-n,d);}
}
}
