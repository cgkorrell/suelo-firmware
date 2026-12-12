#pragma once
#include "HmiStyle.h"
// Uses the font bitmaps already supplied by LovyanGFX; no new font assets.
// Two-by-two area samples, direct RGB565 runs, no sprite or framebuffer.
namespace hmi { namespace paint {
struct Face {const lgfx::GFXfont* font;int num,den,baseline,height;};
inline Face face(int kind){switch(kind){
 case 0:return {&lgfx::fonts::FreeSans12pt7b,1,2,12,16}; // labels
 case 1:return {&lgfx::fonts::FreeSansBold12pt7b,1,2,12,16}; // status and navigation
 case 2:return {&lgfx::fonts::FreeSansBold24pt7b,1,2,18,22}; // values / headings
 case 3:return {&lgfx::fonts::FreeSansBold24pt7b,2,3,25,32}; // primary values
 case 4:return {&lgfx::fonts::FreeSerif24pt7b,2,3,25,32}; // brand mark
 default:return {&lgfx::fonts::FreeSans12pt7b,1,2,12,16};}}
inline const lgfx::GFXglyph& raw(const Face& f,char c){return f.font->glyph[(unsigned char)c-f.font->first];}
inline int advance(const Face& f,style::Glyph g){const auto& a=raw(f,g.base);int v=(a.xAdvance*f.num+f.den/2)/f.den;if(g.accent=='d')v=(v+1)/2;if(g.accent=='w')v*=2;return v>0?v:1;}
inline int width(const char* s,int kind){Face f=face(kind);int w=0;while(*s)w+=advance(f,style::glyph(style::next(s)));return w;}
inline bool glyphPixel(const Face& f,const lgfx::GFXglyph& g,int x,int y){if(x<0||y<0||x>=g.width||y>=g.height)return false;unsigned n=unsigned(y)*g.width+x;return (f.font->bitmap[g.bitmapOffset+n/8]&(0x80>>(n%8)))!=0;}
template<class D> void bitmap(D& d,const Face& f,const lgfx::GFXglyph& g,int origin,int baseline,int gx,int gy,int num,int den,int x0,int y0,int x1,int y1,uint16_t fg,uint16_t bg,bool invert=false){
 int left=origin+style::floorDiv(gx*num,den),right=origin+style::ceilDiv((gx+g.width)*num,den);int top=baseline+style::floorDiv(gy*num,den),bottom=baseline+style::ceilDiv((gy+g.height)*num,den);
 if(left<x0)left=x0;
 if(right>x1)right=x1;
 if(top<y0)top=y0;
 if(bottom>y1)bottom=y1;
 uint16_t palette[5]={bg,style::blend(fg,bg,1),style::blend(fg,bg,2),style::blend(fg,bg,3),fg};
 for(int y=top;y<bottom;y++){int run=left;unsigned prev=0;for(int x=left;x<=right;x++){unsigned a=0;if(x<right){for(int sy=1;sy<=3;sy+=2)for(int sx=1;sx<=3;sx+=2){int bx=style::floorDiv(((x-origin)*4+sx)*den,4*num)-gx,by=style::floorDiv(((y-baseline)*4+sy)*den,4*num)-gy;if(invert){bx=g.width-1-bx;by=g.height-1-by;}a+=glyphPixel(f,g,bx,by);}}if(a!=prev){if(prev)d.drawFastHLine(run,y,x-run,palette[prev]);run=x;prev=a;}}}
}
template<class D> void text(D& d,int x,int y,int w,const char* s,int kind,uint16_t fg,uint16_t bg,bool center=false){if(w<=0)return;Face f=face(kind);int end=x+w,start=x,base=y+f.baseline;if(center){int len=width(s,kind);if(len<w)start+=(w-len)/2;}for(int pen=start;*s;){auto g=style::glyph(style::next(s));int adv=advance(f,g);if(pen+adv>end)break;auto& a=raw(f,g.base);int ox=a.xOffset,oy=a.yOffset;int num=f.num,den=f.den;
 if(g.accent=='d'){den*=2;oy=-a.height*2;ox=0;} // small raised ring from the same face
 if(g.accent=='m')oy-=f.baseline*f.den/(2*f.num);
 if(g.accent=='w'){int yy=base- f.baseline/3;d.drawFastHLine(pen,yy,adv>2?adv-2:1,fg);if(kind>=2)d.drawFastHLine(pen,yy+1,adv>2?adv-2:1,fg);}
 else bitmap(d,f,a,pen,base,ox,oy,num,den,x,y,end,y+f.height,fg,bg,g.accent=='i');
 if(g.accent=='\''||g.accent=='~'||g.accent=='"'){const auto& mark=raw(f,g.accent);int ax=ox+(a.width-mark.width)/2,ay=oy-mark.height-1;bitmap(d,f,mark,pen,base,ax,ay,num,den,x,y,end,y+f.height,fg,bg);}
 pen+=adv;}}
}}
