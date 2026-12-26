#pragma once
#include <SPI.h>
#include <map>
#include <vector>
#include <string>
#include <algorithm>
#include <cstring>
constexpr uint8_t CARD_NONE=0,CARD_SDHC=3;
#define FILE_WRITE "w"
#define FILE_READ "r"
#define FILE_APPEND "a"
inline bool shortWrite=false,shortRead=false,corruptRead=false,failRemove=false,staleNewAppendSize=false;
struct File {
 std::vector<uint8_t>* data=nullptr;size_t pos=0;bool dir=false;bool staleSize=false;
 explicit operator bool() const{return data||dir;}
 size_t size() const{return staleSize?123456:data?data->size():0;}
 bool seek(uint32_t offset){if(!data||offset>data->size())return false;pos=offset;return true;}
 size_t write(const uint8_t* b,size_t n){if(!data||shortWrite)return 0;data->insert(data->end(),b,b+n);return n;}
 size_t read(uint8_t* b,size_t n){if(!data||shortRead)return 0;n=std::min(n,data->size()-pos);memcpy(b,data->data()+pos,n);pos+=n;if(corruptRead&&n)b[0]^=1;return n;}
 void flush(){}void close(){data=nullptr;dir=false;}
 bool isDirectory()const{return dir;}const char* name()const{return "mock";}File openNextFile(){return {};}
};
struct MockSD {
 bool failMount=false,noCard=false,mounted=false;unsigned maxFiles=0;bool format=false;uint32_t hz=0;std::map<std::string,std::vector<uint8_t>> files;
 bool begin(uint8_t,SPIClass&,uint32_t f,const char*,uint8_t m,bool fmt){maxFiles=m;format=fmt;hz=f;return mounted=!failMount;}
 void end(){mounted=false;}
 uint8_t cardType(){return mounted&&!noCard?CARD_SDHC:CARD_NONE;}
 uint64_t totalBytes(){return 29810ULL*1048576;}uint64_t usedBytes(){return 1048576;}uint64_t cardSize(){return 29818ULL*1048576;}
 bool exists(const char* p){return files.count(p);}
 File open(const char* p,const char* mode="r"){if(!mounted)return {};if(!strcmp(p,"/"))return {nullptr,0,true};if(!strcmp(mode,"w")){files[p].clear();return {&files[p]};}if(!strcmp(mode,"a")){bool fresh=!files.count(p);auto& b=files[p];return {&b,b.size(),false,fresh&&staleNewAppendSize};}auto i=files.find(p);if(i==files.end())return {};return {&i->second};}
 bool remove(const char* p){return !failRemove&&files.erase(p);}
};inline MockSD SD;
