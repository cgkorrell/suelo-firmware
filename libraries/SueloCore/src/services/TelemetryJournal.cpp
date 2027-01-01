#include "TelemetryJournal.h"
#include <Arduino.h>
#include <SD.h>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <cstdio>
#include <cstdarg>
#include <cctype>
#include <stddef.h>
namespace suelo {
namespace {
const char HEADER[]="record_id,utc,uptime_ms,sht_inlet_c,sht_inlet_rh,sht_outlet_c,sht_outlet_rh,inlet_dew_point_c,evap_inlet_c,comp_outlet_c,earth_tube_outlet_c,earth_tube_inlet_c,earth_tube_60_c,earth_tube_120_c,hx_raw,hx_grams,zaf_power,zaf_relay_reported,zaf_inhibit,zaf_lockout,zaf_permission,zaf_fan_code,zaf_status_age_ms,external_pwm_duty,free_heap_bytes,min_heap_bytes,system_state_code,ota_state_code,firmware_version,firmware_build,time_quality_code,crc32\n";
const char SUP_HEADER[]="record_id,utc,uptime_ms,plenum_c,plenum_rh,plenum_dew_point_c,earth_inlet_c,earth_60ft_c,earth_120ft_c,earth_delta_c,pressure_pa,fan_pwm_pct,awg1_state_code,awg2_state_code,schedule_mode_code,desired_awgs,selected_mask,battery_soc_pct,solar_w,load_w,power_source_code,cmd_fail_awg1,cmd_fail_awg2,pending_mask,awaiting_mask,fan_ok,reserved_system_state,reserved_ota_state,firmware_version,firmware_build,time_quality_code,crc32\n";
const char PMON_HEADER[]="record_id,utc,uptime_ms,se_online,se_pv_v,se_pv_w,se_charge_a,sw_online,sw_pv_v,sw_pv_w,sw_charge_a,bms1_v,bms1_a,bms1_soc_pct,bms1_remaining_ah,bms1_full_ah,bms2_v,bms2_a,bms2_soc_pct,bms2_remaining_ah,bms2_full_ah,bank_soc_pct,bank_current_a,bank_power_w,inverter_ac_w_provisional,solar_total_w,reserved_system_state,reserved_ota_state,firmware_version,firmware_build,time_quality_code,crc32\n";
const char* headerFor(const char* device){return !strcmp(device,"SUP1")?SUP_HEADER:!strcmp(device,"PMON")?PMON_HEADER:HEADER;}
constexpr size_t MAX_HEADER=sizeof PMON_HEADER>sizeof HEADER?(sizeof PMON_HEADER>sizeof SUP_HEADER?sizeof PMON_HEADER:sizeof SUP_HEADER):(sizeof HEADER>sizeof SUP_HEADER?sizeof HEADER:sizeof SUP_HEADER);
constexpr uint32_t MAGIC=0x4a4e4c31;
// All members are explicitly initialized; fixed-size, checksummed checkpoint format.
struct DiskCursor {uint32_t magic,generation,segment,start,end;char recordId[48];uint32_t crc;};
static_assert(sizeof(DiskCursor)==72,"checkpoint layout");
bool same(const JournalCursor& a,const JournalCursor& b){return a.generation==b.generation&&a.segment==b.segment&&a.start==b.start&&a.end==b.end&&!strcmp(a.recordId,b.recordId);}
bool samePosition(const JournalCursor& a,const JournalCursor& b){return a.segment==b.segment&&a.start==b.start&&a.end==b.end&&!strcmp(a.recordId,b.recordId);}
bool add(char*& p,size_t& left,const char* fmt,...){va_list a;va_start(a,fmt);int n=vsnprintf(p,left,fmt,a);va_end(a);if(n<0||size_t(n)>=left)return false;p+=n;left-=n;return true;}
bool safeText(const char* s,size_t cap,bool empty=false){size_t n=strnlen(s,cap);if(n==cap||(!n&&!empty))return false;for(size_t i=0;i<n;++i){unsigned char c=s[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c==':'))return false;}return true;}
bool validId(const char* s){const char* first=strchr(s,'-');if(!first||first==s||first-s>=12)return false;const char* second=strchr(first+1,'-');if(!second||second-first!=17)return false;for(const char* p=first+1;p<second;++p)if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')))return false;const char* p=second+1;size_t n=strlen(p);if(!n||n>10||*p=='0')return false;for(;*p;++p)if(*p<'0'||*p>'9')return false;return true;}
bool validUtc(const char* s){if(strlen(s)!=20||s[4]!='-'||s[7]!='-'||s[10]!='T'||s[13]!=':'||s[16]!=':'||s[19]!='Z'||s[0]!='2'||s[1]!='0')return false;for(int i=0;i<19;++i)if(i!=4&&i!=7&&i!=10&&i!=13&&i!=16&&(s[i]<'0'||s[i]>'9'))return false;return true;}
bool validRow(const CloudSample& s){if(!safeText(s.recordId,sizeof s.recordId)||!validId(s.recordId)||!safeText(s.utc,sizeof s.utc,true)||!safeText(s.firmware,sizeof s.firmware)||!isalnum((unsigned char)s.firmware[0])||!s.build||s.uptime>9007199254740991ULL||s.systemState>10||s.otaState>5||s.timeQuality>2)return false;for(const char* p=s.firmware;*p;++p)if(*p==':')return false;return s.timeQuality?validUtc(s.utc):s.utc[0]==0;}
bool parseUint(const char* s,uint64_t& n,uint64_t max){if(!*s)return false;n=0;for(;*s;++s){if(*s<'0'||*s>'9')return false;unsigned d=*s-'0';if(n>max/10||(n==max/10&&d>max%10))return false;n=n*10+d;}return true;}
char* token(char*& p){if(!p)return nullptr;char* t=p;char* comma=strchr(p,',');if(comma){*comma=0;p=comma+1;}else p=nullptr;return t;}
// 0 complete line; 1 EOF; 2 incomplete final line; negative read/corruption.
int readLine(File& f,uint32_t off,char* buf,size_t cap,uint32_t& next){
 const uint64_t size=f.size();if(off==size)return 1;if(off>size||!f.seek(off))return TelemetryJournal::IO;
 size_t want=size-off<cap-1?size_t(size-off):cap-1;
 if(f.read(reinterpret_cast<uint8_t*>(buf),want)!=want)return TelemetryJournal::IO;
 char* newline=static_cast<char*>(memchr(buf,'\n',want));if(!newline){if(want==size-off)return 2;return TelemetryJournal::CORRUPT;}
 if(memchr(buf,0,size_t(newline-buf)))return TelemetryJournal::CORRUPT;
 *newline=0;next=off+uint32_t(newline-buf)+1;return 0;
}
// A power cut can leave a prefix of the header. Never overwrite it.
int header(File& f,const char* csv){char b[MAX_HEADER];const size_t headerLen=strlen(csv);size_t n=f.size()<headerLen?size_t(f.size()):headerLen;if(!n)return 2;if(!f.seek(0)||f.read(reinterpret_cast<uint8_t*>(b),n)!=n)return TelemetryJournal::IO;if(memcmp(b,csv,n))return TelemetryJournal::CORRUPT;return n==headerLen?0:2;}
}
uint32_t TelemetryJournal::crc32(const void* v,size_t n){auto p=static_cast<const uint8_t*>(v);uint32_t c=~0U;while(n--){c^=*p++;for(int i=0;i<8;++i)c=(c>>1)^(0xedb88320U&uint32_t(0U-(c&1U)));}return ~c;}
size_t TelemetryJournal::encode(const CloudSample& s,char* out,size_t cap){
 if(!validRow(s)||!out||!cap)return 0;
 char* p=out;size_t left=cap;
 if(!add(p,left,"%s,%s,%llu",s.recordId,s.utc,(unsigned long long)s.uptime))return 0;
 for(float v:s.values){if(std::isfinite(v)){if(!add(p,left,",%.9g",double(v)))return 0;}else if(!add(p,left,","))return 0;}
 if(!add(p,left,",%u,%u,%s,%lu,%u",unsigned(s.systemState),unsigned(s.otaState),s.firmware,(unsigned long)s.build,unsigned(s.timeQuality)))return 0;
 uint32_t crc=crc32(out,size_t(p-out));if(!add(p,left,",%08lx\n",(unsigned long)crc))return 0;return size_t(p-out);
}
bool TelemetryJournal::decode(char* line,CloudSample& s){
 if(!line)return false;
 size_t len=strlen(line);if(len&&line[len-1]=='\n')line[--len]=0;
 char* comma=strrchr(line,',');if(!comma||strlen(comma+1)!=8)return false;uint32_t c=0;for(const char* q=comma+1;*q;++q){unsigned d;if(*q>='0'&&*q<='9')d=*q-'0';else if(*q>='a'&&*q<='f')d=*q-'a'+10;else return false;c=(c<<4)|d;}if(crc32(line,size_t(comma-line))!=c)return false;*comma=0;
 s={};char* p=line;auto copy=[&](char* dst,size_t n){char* t=token(p);if(!t||strlen(t)>=n)return false;strcpy(dst,t);return true;};auto number=[&](uint64_t& v,uint64_t max){char* t=token(p);return t&&parseUint(t,v,max);};
 uint64_t v=0;if(!copy(s.recordId,sizeof s.recordId)||!copy(s.utc,sizeof s.utc)||!number(s.uptime,9007199254740991ULL))return false;
 for(float& x:s.values){char* t=token(p);if(!t)return false;if(!*t){x=NAN;continue;}char* end=nullptr;errno=0;x=strtof(t,&end);if(!end||end==t||*end||!std::isfinite(x))return false;}
 if(!number(v,10))return false;
 s.systemState=uint8_t(v);if(!number(v,5))return false;
 s.otaState=uint8_t(v);
 if(!copy(s.firmware,sizeof s.firmware)||!number(v,UINT32_MAX))return false;
 s.build=uint32_t(v);if(!number(v,2))return false;
 s.timeQuality=uint8_t(v);
 return !p&&validRow(s);
}
bool TelemetryJournal::begin(const char* device){if(!device||!safeText(device,sizeof device_)||strlen(device)>=sizeof device_)return false;for(const char* p=device;*p;++p)if(!isalnum((unsigned char)*p))return false;strcpy(device_,device);simple_=!strcmp(device,"PMON");cursorCached_=false;return true;}
bool TelemetryJournal::validDevice(const CloudSample& r) const {size_t n=strlen(device_);return n&&strncmp(r.recordId,device_,n)==0&&r.recordId[n]=='-';}
void TelemetryJournal::path(char* p,size_t n,uint32_t seg)const{snprintf(p,n,"/SUELO_%s_J1_%06lu.csv",device_,(unsigned long)seg);}
void TelemetryJournal::checkpointPath(char* p,size_t n,bool b)const{snprintf(p,n,"/SUELO_%s_J1_ACK_%c.dat",device_,b?'B':'A');}
uint32_t TelemetryJournal::lastSegment()const{
 char p[48];auto exists=[&](uint32_t seg){path(p,sizeof p,seg);return SD.exists(p);};
 if(!exists(1))return 0;
 uint32_t lo=1,hi=2;while(hi<MAX_SEGMENT&&exists(hi)){lo=hi;hi=hi>MAX_SEGMENT/2?MAX_SEGMENT:hi*2;}
 if(hi==MAX_SEGMENT&&exists(hi))return hi;
 while(hi-lo>1){uint32_t mid=lo+(hi-lo)/2;if(exists(mid))lo=mid;else hi=mid;}return lo;
}
int TelemetryJournal::append(const CloudSample& row){
 const char* csv=headerFor(device_);const size_t headerLen=strlen(csv);
 if(!validDevice(row))return BAD_ID;
 char line[MAX_LINE],scratch[MAX_LINE],p[48];size_t len=encode(row,line,sizeof line);if(!len){Serial.printf("JOURNAL invalid telemetry state=%u ota=%u time_quality=%u\n",unsigned(row.systemState),unsigned(row.otaState),unsigned(row.timeQuality));return BAD_ROW;}
 uint32_t seg=lastSegment();bool fresh=!seg;if(fresh)seg=1;path(p,sizeof p,seg);
 uint32_t offset=0;
 if(!fresh){File f=SD.open(p,FILE_READ);if(!f)return IO;int h=header(f,csv);if(h<0){f.close();return h;}size_t size=f.size();if(size>UINT32_MAX){f.close();return CORRUPT;}
  bool rotate=h==2;uint32_t next=0;
  if(!rotate&&size>headerLen){
   uint8_t tail=0;if(!f.seek(uint32_t(size-1))||f.read(&tail,1)!=1){f.close();return IO;}
   if(tail!='\n'){Serial.println("JOURNAL incomplete tail preserved; rotate segment");rotate=true;}
   else {
    // Retry after an ambiguous write/verification error: do not append identical tail again.
    if(!simple_&&size>=headerLen+len&&f.seek(uint32_t(size-len))&&f.read(reinterpret_cast<uint8_t*>(scratch),len)==len&&!memcmp(scratch,line,len)){f.close();return OK;}
    int rc=readLine(f,headerLen,scratch,sizeof scratch,next);CloudSample first{};if(rc||!decode(scratch,first)||!validDevice(first)){f.close();return rc<0?rc:CORRUPT;}
    rotate=strncmp(first.utc,row.utc,10)!=0;
   }
  }
  if(size+len>MAX_FILE)rotate=true;
  f.close();if(rotate){if(seg>=MAX_SEGMENT)return FULL;++seg;fresh=true;path(p,sizeof p,seg);if(SD.exists(p)){Serial.printf("JOURNAL rotate path exists: %s\n",p);return CONFLICT;}}else offset=uint32_t(size);
 }
 // The single SD owner excludes other firmware writers. Use append mode even on
 // new files, but do not trust size() on a newly created writable handle.
 // Check existence before opening; close and reopen to refresh stat metadata.
 // No existing file is truncated. Read-back verification remains mandatory.
 if(fresh){
  if(SD.exists(p)){Serial.printf("JOURNAL fresh path exists: %s\n",p);return CONFLICT;}
  File created=SD.open(p,FILE_APPEND);if(!created)return IO;created.close();
  File check=SD.open(p,FILE_READ);if(!check)return IO;size_t createdSize=check.size();check.close();
  if(createdSize!=0){Serial.printf("JOURNAL fresh path nonempty: %s size=%llu\n",p,(unsigned long long)createdSize);return CONFLICT;}
 }
 File f=SD.open(p,FILE_APPEND);if(!f)return IO;
 if(f.size()!=offset){Serial.printf("JOURNAL append size conflict: %s expected=%lu actual=%llu\n",p,(unsigned long)offset,(unsigned long long)f.size());f.close();return CONFLICT;}
 if(fresh){if(f.write(reinterpret_cast<const uint8_t*>(csv),headerLen)!=headerLen){f.close();return IO;}offset=headerLen;}
 if(f.write(reinterpret_cast<const uint8_t*>(line),len)!=len){f.close();return IO;}
 f.flush();f.close();if(simple_)return OK;f=SD.open(p,FILE_READ);if(!f)return IO;bool ok=f.size()==uint64_t(offset)+len&&f.seek(offset)&&f.read(reinterpret_cast<uint8_t*>(scratch),len)==len&&!memcmp(line,scratch,len);f.close();return ok?OK:IO;
}
int TelemetryJournal::appendBatch(const CloudSample* rows,unsigned count,unsigned& written){
 written=0;if(!rows||!count||count>5)return BAD_ROW;
 for(;written<count;++written){int rc=append(rows[written]);if(rc)return rc;}
 return OK;
}
bool TelemetryJournal::verifyCursor(const JournalCursor& c) const{
 const char* csv=headerFor(device_);const size_t headerLen=strlen(csv);
 if(!c.generation||!c.segment||c.segment>MAX_SEGMENT||c.start<headerLen||c.end<=c.start||c.end-c.start>=MAX_LINE||!memchr(c.recordId,0,sizeof c.recordId))return false;
 char p[48],line[MAX_LINE];path(p,sizeof p,c.segment);File f=SD.open(p,FILE_READ);if(!f)return false;uint32_t next=0;int rc=header(f,csv);if(!rc)rc=readLine(f,c.start,line,sizeof line,next);f.close();CloudSample row{};return !rc&&next==c.end&&decode(line,row)&&validDevice(row)&&!strcmp(row.recordId,c.recordId);
}
bool TelemetryJournal::loadSlot(bool b,JournalCursor& c)const{
 char p[48];checkpointPath(p,sizeof p,b);if(!SD.exists(p))return false;File f=SD.open(p,FILE_READ);DiskCursor d{};bool ok=f&&f.size()==sizeof d&&f.read(reinterpret_cast<uint8_t*>(&d),sizeof d)==sizeof d;f.close();
 if(!ok||d.magic!=MAGIC||d.crc!=crc32(&d,offsetof(DiskCursor,crc))||!memchr(d.recordId,0,sizeof d.recordId)){Serial.println("JOURNAL invalid checkpoint CRC/length; replay conservatively");return false;}
 c={};c.generation=d.generation;c.segment=d.segment;c.start=d.start;c.end=d.end;strcpy(c.recordId,d.recordId);
 if(!verifyCursor(c)){Serial.println("JOURNAL checkpoint target invalid; replay conservatively");return false;}return true;
}
JournalCursor TelemetryJournal::loadCursor()const{
 if(simple_&&cursorCached_)return cachedCursor_;
 JournalCursor a{},b{},selected{};bool va=loadSlot(false,a),vb=loadSlot(true,b);
 if(va&&vb){if(a.generation==b.generation&&!same(a,b)){Serial.println("JOURNAL checkpoint generation conflict; replay from beginning");}else selected=a.generation>=b.generation?a:b;}
 else if(va)selected=a;else if(vb)selected=b;
 // PMON keeps one acknowledged cursor in RAM; read both legacy slots at boot.
 if(simple_){cachedCursor_=selected;cursorCached_=true;}
 return selected;
}
int TelemetryJournal::writeSlot(bool b,const JournalCursor& c)const{
 DiskCursor d{};d.magic=MAGIC;d.generation=c.generation;d.segment=c.segment;d.start=c.start;d.end=c.end;strcpy(d.recordId,c.recordId);d.crc=crc32(&d,offsetof(DiskCursor,crc));char p[48];checkpointPath(p,sizeof p,b);File f=SD.open(p,FILE_WRITE);if(!f)return IO;bool ok=f.write(reinterpret_cast<const uint8_t*>(&d),sizeof d)==sizeof d;f.flush();f.close();if(!ok)return IO;
 if(simple_)return OK;
 JournalCursor verify{};return loadSlot(b,verify)&&same(c,verify)?OK:CHECKPOINT;
}
int TelemetryJournal::readBatch(JournalBatch& b){
 const char* csv=headerFor(device_);const size_t headerLen=strlen(csv);
 b.count=0;b.partialTails=0;b.before=loadCursor();b.after=b.before;uint32_t seg=b.before.segment?b.before.segment:1,off=b.before.end;char p[48],line[MAX_LINE];
 // Bound work per call even if many partially written segments follow a power failure.
 for(unsigned inspected=0;inspected<32&&seg<=MAX_SEGMENT;++inspected,++seg,off=0){
  path(p,sizeof p,seg);if(!SD.exists(p)){if(seg==b.before.segment)return CORRUPT;return OK;}
  File f=SD.open(p,FILE_READ);if(!f)return b.count?OK:IO;int h=header(f,csv);
  if(h<0){f.close();return b.count?OK:h;}
  if(h==2){if(f.size())++b.partialTails;f.close();continue;}
  if(!off)off=headerLen;
  for(;;){uint32_t next=0;int rc=readLine(f,off,line,sizeof line,next);if(rc==1||rc==2){if(rc==2)++b.partialTails;break;}if(rc<0){f.close();return b.count?OK:rc;}
   CloudSample& row=b.rows[b.count];if(!decode(line,row)||!validDevice(row)){f.close();return b.count?OK:CORRUPT;}
   b.after.segment=seg;b.after.start=off;b.after.end=next;strcpy(b.after.recordId,row.recordId);off=next;++b.count;
   if(b.count==5){f.close();return OK;}
  }f.close();
 }
 // If no records were found within the bounded traversal, report rather than loop silently.
 return b.count?OK:CORRUPT;
}
int TelemetryJournal::acknowledge(const JournalBatch& b){
 if(!b.count||b.count>5||strcmp(b.after.recordId,b.rows[b.count-1].recordId))return CHECKPOINT;
 JournalCursor current=loadCursor(),next=b.after;
 if(samePosition(current,next))return OK; // previous checkpoint write may have succeeded
 if(!same(current,b.before)||current.generation==UINT32_MAX)return CONFLICT;
 next.generation=current.generation+1;
 if(simple_){
  // One checkpoint (A), leave any legacy B untouched as conservative recovery.
  int rc=writeSlot(false,next);if(!rc){cachedCursor_=next;cursorCached_=true;}else cursorCached_=false;
  return rc;
 }
 if(!verifyCursor(next))return CHECKPOINT;
 return writeSlot((next.generation&1U)==0,next);
}
}
