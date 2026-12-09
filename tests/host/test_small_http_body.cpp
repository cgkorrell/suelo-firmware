#include "services/SmallHttpBody.h"
#include <cassert>
#include <cstring>
#include <iostream>
using B=suelo::SmallHttpBody;
void feed(B& b,const char* s){while(*s)b.feed(static_cast<uint8_t>(*s++));}
int main(){
 {B b(B::LENGTH,5,5);feed(b,"hello");assert(b.result()==B::DONE&&b.size()==5&&!strcmp(b.data(),"hello"));}
 {B b(B::LENGTH,4,5);assert(b.result()==B::TOO_LARGE);}
 {B b(B::LENGTH,5,5);feed(b,"hel");assert(b.eof()==B::TRUNCATED);}
 {B b(B::LENGTH,5,0);assert(b.result()==B::DONE);}
 {B b(B::CLOSE,5);feed(b,"hello");assert(b.eof()==B::DONE);}
 {B b(B::CLOSE,4);feed(b,"hello");assert(b.result()==B::TOO_LARGE);}
 {B b(B::CHUNKED,20);feed(b,"3\r\nabc\r\n2;foo=bar\r\nde\r\n0\r\nX-Test: yes\r\n\r\n");assert(b.result()==B::DONE&&!strcmp(b.data(),"abcde"));}
 {B b(B::CHUNKED,20);feed(b,"0\r\n\r\n");assert(b.result()==B::DONE&&b.size()==0);}
 {B b(B::CHUNKED,20);feed(b,"3\r\nab");assert(b.eof()==B::TRUNCATED);}
 {B b(B::CHUNKED,20);feed(b,"1\r\na\r\n0\r\n");assert(b.eof()==B::TRUNCATED);}
 {B b(B::CHUNKED,20);feed(b,"g\r\n");assert(b.result()==B::INVALID);}
 {B b(B::CHUNKED,20);feed(b,"1\r\naX");assert(b.result()==B::INVALID);}
 {B b(B::CHUNKED,4);feed(b,"5\r\n");assert(b.result()==B::TOO_LARGE);}
 {B b(B::CHUNKED,1024);feed(b,"ffffffffffffffff\r\n");assert(b.result()==B::TOO_LARGE);}
 {B b(B::CHUNKED,10);feed(b,"1;" );for(int i=0;i<300;i++)b.feed('x');assert(b.result()==B::INVALID);}
 {B b(B::CHUNKED,1024);feed(b,"400\r\n");for(int i=0;i<1024;i++)b.feed('x');feed(b,"\r\n0\r\n\r\n");assert(b.result()==B::DONE&&b.size()==1024);}
 {B b(B::LENGTH,10,1);b.feed(0);assert(b.result()==B::INVALID);}
 {B b(B::CHUNKED,10);feed(b,"A\r\n0123456789\r\n0\r\n\r\n");assert(b.result()==B::DONE&&b.size()==10);}
 std::cout<<"Small HTTP body: 18 cases passed\n";
}
