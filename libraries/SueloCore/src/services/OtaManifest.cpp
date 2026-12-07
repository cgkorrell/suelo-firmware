#include "OtaManifest.h"
#include <cstring>
#include <cstdint>
namespace suelo {
namespace {
bool token(const char* s,size_t n){if(!n)return false;for(size_t i=0;i<n;i++){char c=s[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return false;}return true;}
bool copyToken(char* d,size_t cap,const char* s,size_t n){if(n>=cap||!token(s,n))return false;memcpy(d,s,n);d[n]=0;return true;}
bool number(const char* s,size_t n,uint32_t& v){if(!n||n>10)return false;uint64_t a=0;for(size_t i=0;i<n;i++){if(s[i]<'0'||s[i]>'9')return false;a=a*10+unsigned(s[i]-'0');if(a>UINT32_MAX)return false;}v=uint32_t(a);return true;}
}
bool parseOtaManifest(const char* text,size_t len,const char* target,uint32_t slot,OtaManifest& out){
  out=OtaManifest{};if(!text||!target||!len||len>1024||!slot||memchr(text,0,len))return false;
  OtaManifest m;unsigned seen=0;size_t pos=0;
  while(pos<len){size_t start=pos;while(pos<len&&text[pos]!='\n')++pos;size_t end=pos;if(pos<len)++pos;if(end>start&&text[end-1]=='\r')--end;if(end==start)continue;
    const char* s=text+start;size_t n=end-start;const char* eq=(const char*)memchr(s,'=',n);if(!eq)return false;size_t k=eq-s;const char* v=eq+1;size_t z=n-k-1;unsigned bit=0;bool ok=false;
    #define KEY(x) (k==sizeof(x)-1&&!memcmp(s,x,k))
    if(KEY("schema")){bit=1;ok=z==1&&v[0]=='1';}
    else if(KEY("target")){bit=2;ok=copyToken(m.target,sizeof m.target,v,z);}
    else if(KEY("version")){bit=4;ok=copyToken(m.version,sizeof m.version,v,z);}
    else if(KEY("build")){bit=8;ok=number(v,z,m.build)&&m.build>0;}
    else if(KEY("file")){bit=16;ok=copyToken(m.file,sizeof m.file,v,z)&&z>4&&!memcmp(v+z-4,".bin",4)&&!strstr(m.file,"..")&&m.file[0]!='.';}
    else if(KEY("size")){bit=32;ok=number(v,z,m.size)&&m.size>0&&m.size<=slot;}
    else if(KEY("sha256")){bit=64;ok=z==64;if(ok){for(size_t i=0;i<z;i++)if(!((v[i]>='0'&&v[i]<='9')||(v[i]>='a'&&v[i]<='f')))ok=false;if(ok){memcpy(m.sha256,v,z);m.sha256[z]=0;}}}
    #undef KEY
    if(!ok||!bit||(seen&bit))return false;
    seen|=bit;
  }
  if(seen!=127||strcmp(m.target,target))return false;
  size_t t=strlen(target);if(strncmp(m.file,target,t)||m.file[t]!='_')return false;
  out=m;return true;
}
}
