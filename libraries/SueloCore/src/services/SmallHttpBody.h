#pragma once
#include <stddef.h>
#include <stdint.h>
namespace suelo {
// Bounded, incremental HTTP body decoder. HTTPClient has already read headers.
class SmallHttpBody {
public:
  enum Mode { LENGTH, CHUNKED, CLOSE };
  enum Result { MORE, DONE, INVALID, TOO_LARGE, TRUNCATED };
  SmallHttpBody(Mode mode, size_t limit, size_t length=0):mode_(mode),limit_(limit>1024?1024:limit),remaining_(length){
    if(mode==LENGTH){if(length>limit_)result_=TOO_LARGE;else if(!length)result_=DONE;}
  }
  Result feed(uint8_t c){
    if(result_!=MORE)return result_;
    if(mode_!=CHUNKED){if(!append(c))return result_;if(mode_==LENGTH&&!--remaining_)result_=DONE;return result_;}
    switch(state_){
      case SIZE: {
        if(++metadata_>4096||++line_>256)return fail(INVALID);
        if(c=='\r'){if(!digits_)return fail(INVALID);state_=SIZE_LF;break;}
        if(c=='\n')return fail(INVALID);
        if(extension_){if(c<32||c==127)return fail(INVALID);break;}
        if(c==';'&&digits_){extension_=true;break;}
        int h=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
        if(h<0)return fail(INVALID);
        ++digits_; if(chunk_>(1024u-unsigned(h))/16u)return fail(TOO_LARGE);
        chunk_=chunk_*16+unsigned(h);break;
      }
      case SIZE_LF:
        if(c!='\n')return fail(INVALID);
        if(chunk_>limit_-used_)return fail(TOO_LARGE);
        remaining_=chunk_;state_=chunk_?DATA:TRAILER;line_=0;break;
      case DATA:
        if(!append(c))return result_;
        if(!--remaining_)state_=DATA_CR;
        break;
      case DATA_CR: if(c!='\r')return fail(INVALID);state_=DATA_LF;break;
      case DATA_LF:
        if(c!='\n')return fail(INVALID);
        chunk_=digits_=line_=0;extension_=false;state_=SIZE;break;
      case TRAILER:
        if(++metadata_>4096)return fail(INVALID);
        if(c=='\r'){state_=TRAILER_LF;break;}
        if(c=='\n'||c==0||++line_>256)return fail(INVALID);
        break;
      case TRAILER_LF:
        if(c!='\n')return fail(INVALID);
        if(!line_)result_=DONE;else{line_=0;state_=TRAILER;}break;
    }
    return result_;
  }
  Result eof(){if(result_==MORE)result_=mode_==CLOSE?DONE:TRUNCATED;return result_;}
  Result result()const{return result_;}
  const char* data()const{return data_;}
  size_t size()const{return used_;}
private:
  Result fail(Result r){return result_=r;}
  bool append(uint8_t c){if(!c){fail(INVALID);return false;}if(used_>=limit_){fail(TOO_LARGE);return false;}data_[used_++]=char(c);data_[used_]=0;return true;}
  enum State {SIZE,SIZE_LF,DATA,DATA_CR,DATA_LF,TRAILER,TRAILER_LF};
  Mode mode_;size_t limit_,remaining_,used_=0,chunk_=0,digits_=0,line_=0,metadata_=0;
  bool extension_=false;State state_=SIZE;Result result_=MORE;char data_[1025]{};
};
}
