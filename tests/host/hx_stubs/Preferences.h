#pragma once
#include <cstddef>
#include <cstring>
#include <vector>
inline std::vector<unsigned char> calBytes;
class Preferences {public:bool begin(const char*,bool){return true;}void end(){}size_t getBytesLength(const char*){return calBytes.size();}size_t getBytes(const char*,void* p,size_t n){if(n!=calBytes.size())return 0;memcpy(p,calBytes.data(),n);return n;}size_t putBytes(const char*,const void* p,size_t n){auto b=static_cast<const unsigned char*>(p);calBytes.assign(b,b+n);return n;}};
