#pragma once
#include <Arduino.h>
#include <esp_timer.h>
#include <math.h>
#include <cstring>

// Port of SUELO_ZAFRO_Controller_v1_2(2).ino. Bench qualification only.
// One instance per ESP32. No direct relay or factory UI connection.
namespace suelo {
class ZAFRODriver {
  int ZAFRO_TX=32, ZAFRO_RX=35;
  bool started=false,heartbeatMuted=false;
  static constexpr uint32_t HB=3830000, PAIR=39500, STALE=6000;
struct Edge {uint32_t t; uint8_t level;};
static constexpr unsigned Q=2048; volatile Edge ring[Q]; volatile unsigned wr=0,rd=0; volatile uint32_t drops=0;
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
// Keep ISR definitions out of the header to avoid Xtensa IRAM COMDAT/literal relocation issues.
static void edgeThunk(void* arg);
void edge();
bool pop(Edge &e){bool ok=false;portENTER_CRITICAL(&mux);if(rd!=wr){e.t=ring[rd].t;e.level=ring[rd].level;rd=(rd+1)%Q;ok=true;}portEXIT_CRITICAL(&mux);return ok;}
Edge frame[350]; unsigned count=0; bool overflow=false; uint32_t good=0,bad=0,last=0; bool have=false,verbose=false,armed=false;
uint8_t st[18]={};
uint32_t seenDrops=0,lastFrameStart=0,commandStart=0;
bool fresh(){return have && millis()-last<STALE;} bool on(){return st[5]==0x82;} bool standby(){return st[5]==0x40;} bool relay(){return on()&&(st[6]&4);} bool inhibit(){return st[10]&128;} bool lockout(){return st[6]&2;}
int fan(){if(st[4]==0x24&& (st[8]&0x7f)==0x21)return 0;if(st[4]==0x22&&(st[8]&0x7f)==0x22)return 1;if(st[4]==0x21&&(st[8]&0x7f)==0x24)return 2;return -1;}
const char* mode(){switch(st[7]){case 1:return "AUTO";case 2:return "DRY";case 4:return "BASEMENT";case 8:return "LIVING ROOM";case 16:return "CONTINUOUS";default:return "UNKNOWN";}}
const char* fans[3]={"LOW","MEDIUM","HIGH"};
void status(Print& out=Serial){if(!fresh()){out.println("STATUS STALE/UNKNOWN");return;}int f=fan();out.printf("STATE power=%s mode=%s fan=%s relay_reported=%d inhibit=%d lockout_flag=%d permission=%d RH=%u target=%u B07=%02X B11=%02X bucket_candidate=%d\n",on()?"ON":standby()?"OFF":"UNKNOWN",mode(),on()&&f>=0?fans[f]:"INACTIVE/UNKNOWN",relay(),inhibit(),lockout(),!!(st[10]&64),st[12],st[11],st[6],st[10],!!(st[9]&16));}
bool near(float a,float b,float tol){return fabsf(a-b)<tol;}
void finish(){if(!count)return;bool ok=!overflow&&(count==292||count==294)&&frame[0].level==0;uint8_t b[18]={};float t=0;if(ok){t=(uint32_t)(frame[1].t-frame[0].t)/18.0f;ok=t>=230&&t<=280&&near((uint32_t)(frame[2].t-frame[1].t)/t,9,1.5);}
if(ok){for(unsigned k=0;k<144;k++){unsigned j=2+2*k;float a=(uint32_t)(frame[j+1].t-frame[j].t)/t,c=(uint32_t)(frame[j+2].t-frame[j+1].t)/t;bool z=near(c,1,.55),o=near(c,3,.75);if(frame[j].level!=0||frame[j+1].level!=1||!near(a,1,.55)||(!z&&!o)){ok=false;break;}b[k/8]=(b[k/8]<<1)|o;} }
if(ok){ok=frame[290].level==0&&frame[291].level==1&&near((uint32_t)(frame[291].t-frame[290].t)/t,1,.55);if(count==294)ok=ok&&frame[292].level==0&&frame[293].level==1&&near((uint32_t)(frame[293].t-frame[292].t)/t,2,.8);uint8_t sum=0x5a;for(int i=0;i<17;i++)sum+=b[i];ok=ok&&b[0]==0x90&&sum==b[17];}
if(ok){bool change=!have;for(int i=0;i<17;i++)if((i==3?((b[i]^st[i])&~4):(b[i]^st[i]))!=0)change=true;memcpy(st,b,18);last=millis();lastFrameStart=frame[0].t;have=true;++good;if(change||verbose){Serial.printf("RX %lu ",(unsigned long)frame[0].t);for(auto v:b)Serial.printf("%02X ",v);Serial.println();status();}}else{++bad;if(verbose)Serial.printf("BAD edges=%u\n",count);}count=0;overflow=false;}
void receive(){if(drops!=seenDrops){seenDrops=drops;count=0;overflow=true;} Edge e;while(pop(e)){if(count&&e.t-frame[count-1].t>12000)finish();if(!count&&e.level!=0)continue;if(count<350)frame[count++]=e;else overflow=true;}if(count&&(uint32_t)esp_timer_get_time()-frame[count-1].t>12000)finish();}
uint64_t nextHB=0,pairAt=0;uint32_t sent=0;
void pulse(unsigned a,unsigned b){digitalWrite(ZAFRO_TX,LOW);delayMicroseconds(a);digitalWrite(ZAFRO_TX,HIGH);delayMicroseconds(b);}
void transmit(uint8_t cmd){uint64_t start=esp_timer_get_time();uint8_t b[]={0x30,cmd,(uint8_t)(0x8a+cmd)};pulse(4446,2223);for(uint8_t v:b)for(int i=7;i>=0;i--)pulse(247,(v&(1<<i))?741:247);pulse(247,300);digitalWrite(ZAFRO_TX,LOW);delayMicroseconds(494);digitalWrite(ZAFRO_TX,HIGH);++sent;if(cmd||verbose)Serial.printf("TX 30 %02X %02X\n",cmd,b[2]);if(cmd){commandStart=(uint32_t)start;pairAt=start+PAIR;}else nextHB=start+HB;}
// One native step at a time; retry only after fresh post-transmission evidence.
uint8_t queued=0,waiting=0;uint32_t issued=0,priorGood=0;int oldFan=-1;uint8_t oldMode=0;bool oldPower=false,oldInhibit=false;
unsigned retries=0; bool retryQueued=false;
uint32_t ackCount=0, timeoutCount=0, retryCount=0, recoveredCount=0, exhaustedCount=0, ackMax=0, ackTotal=0;
bool failed=false;int wantPower=-1,wantFan=-1,wantMode=-1,wantInhibit=-1; unsigned modeSteps=0,fanSteps=0;
void cancel(){queued=waiting=0;retries=0;retryQueued=false;wantPower=wantFan=wantMode=wantInhibit=-1;modeSteps=fanSteps=0;}
bool enqueue(uint8_t c){if(!armed||!fresh()||queued||waiting||pairAt)return false;queued=c;retries=0;retryQueued=false;return true;}
void serviceTX(){if(heartbeatMuted)return;uint64_t now=esp_timer_get_time();if(pairAt&&now>=pairAt){pairAt=0;transmit(0);return;}if(pairAt)return;if(queued){if(!armed||!fresh()){queued=0;return;}waiting=queued;queued=0;if(retryQueued){++retryCount;retryQueued=false;}oldFan=fan();oldMode=st[7];oldPower=on();oldInhibit=inhibit();priorGood=good;issued=millis();transmit(waiting);return;}if(now>=nextHB)transmit(0);}
void ack(){if(!waiting)return;bool yes=false;bool post=good!=priorGood&&fresh()&&int32_t(lastFrameStart-commandStart)>=0;bool known=false;
if(post){switch(waiting){case 0x69:known=on()||standby();yes=known&&on()!=oldPower;break;case 0x67:known=on()&&fan()>=0;yes=known&&fan()!=oldFan;break;case 0x68:known=on()&&(st[7]==1||st[7]==2||st[7]==4||st[7]==8||st[7]==16);yes=known&&st[7]!=oldMode;break;case 0x6c:case 0x6d:known=on();yes=known&&(waiting==0x6c?(inhibit()&&!relay()):(!inhibit()&&(st[10]&64)));break;}}
if(yes){uint32_t latency=millis()-issued;++ackCount;ackTotal+=latency;if(latency>ackMax)ackMax=latency;if(retries)++recoveredCount;Serial.printf("ACK %02X latency_ms=%lu retries=%u\n",waiting,(unsigned long)latency,retries);waiting=0;retries=0;}
else if(millis()-issued>=3500){++timeoutCount;Serial.printf("ACK TIMEOUT %02X attempt=%u fresh_post=%d\n",waiting,retries+1,post);if(retries<3&&post&&known){++retries;queued=waiting;waiting=0;retryQueued=true;Serial.printf("ZAF RETRY %02X attempt=%u\n",queued,retries+1);}else{++exhaustedCount;Serial.println("ZAF command failed: retry budget exhausted or state uncertain");failed=true;armed=false;cancel();}}}

void goals(){if(!armed||!fresh()||waiting||queued||pairAt)return;if(wantPower>=0){if((on()||standby())&&on()==(bool)wantPower)wantPower=-1;else if(on()||standby()){enqueue(0x69);return;}else{Serial.println("Power goal failed: unknown state");wantPower=-1;return;}}if(!on()){if(wantInhibit>=0||wantMode>=0||wantFan>=0){Serial.println("Goal cancelled: power not ON");cancel();}return;}if(wantInhibit>=0){if(inhibit()==(bool)wantInhibit&&(wantInhibit?!relay():!!(st[10]&64)))wantInhibit=-1;else{enqueue(wantInhibit?0x6c:0x6d);return;}}if(wantMode>=0){if(st[7]==wantMode)wantMode=-1;else{if(modeSteps>=4){Serial.println("Mode goal failed");wantMode=-1;}else if(enqueue(0x68))++modeSteps;return;}}if(wantFan>=0){if(fan()==wantFan)wantFan=-1;else if(fan()<0){Serial.println("Fan goal failed: state unknown");wantFan=-1;}else if(fan()>=0){if(fanSteps>=3){Serial.println("Fan goal failed");wantFan=-1;}else if(enqueue(0x67))++fanSteps;}}}

public:
  ZAFRODriver() = default;
  ZAFRODriver(const ZAFRODriver&) = delete;
  ZAFRODriver& operator=(const ZAFRODriver&) = delete;
  void begin(int tx=32,int rx=35){
    if(started||tx<0||rx<0)return;
    ZAFRO_TX=tx;ZAFRO_RX=rx;started=true;
    digitalWrite(ZAFRO_TX,HIGH);pinMode(ZAFRO_TX,OUTPUT);
    pinMode(ZAFRO_RX,INPUT);
    attachInterruptArg(digitalPinToInterrupt(ZAFRO_RX),edgeThunk,this,CHANGE);
    nextHB=esp_timer_get_time()+300000;
  }
  void update(){
    if(!started)return;
    // Prioritize the paired heartbeat; RX edges continue accumulating in the ISR ring.
    if(pairAt){serviceTX();return;}
    receive();
    if(armed&&!fresh()){armed=false;failed=true;cancel();Serial.println("STALE STATUS: disarmed; heartbeat continues; NOT a shutdown");}
    ack();goals();serviceTX();
  }
  bool isOnline(){return fresh();}
  bool pairPending() const {return pairAt!=0;}
  bool isStarted() const {return started;}
  bool isArmed() const {return armed;}
  bool isBusy() const {return queued||waiting||pairAt||wantPower>=0||wantFan>=0||wantMode>=0||wantInhibit>=0;}
  bool arm(){if(heartbeatMuted||!fresh()||(!on()&&!standby())||isBusy())return false;armed=true;failed=false;return true;}
  void disarm(){armed=false;cancel();}
  // Only called outside a paired heartbeat. Intentional link-loss fallback,
  // not confirmation of physical compressor shutdown; explicit reboot to recover.
  void muteForFault(){if(pairAt||heartbeatMuted)return;disarm();heartbeatMuted=true;Serial.println("ZAF TX MUTED: link-loss fallback requested; verify physical standby");}
  bool txMuted()const{return heartbeatMuted;}
  // Only the active AUTO recovery sequence calls this after fresh known status.
  // If still powered and not safely inhibited, the first native goal is inhibit,
  // ahead of the next periodic heartbeat. Never resumes after an arbitrary fault.
  bool rearmForRecovery(){
    if(!fresh()||(!on()&&!standby())||isBusy())return false;
    heartbeatMuted=false;armed=true;failed=false;
    if(on()&&(!inhibit()||relay()))wantInhibit=1;
    return true;
  }
  bool ready(){return armed&&fresh()&&!isBusy();}
  bool togglePower(){return ready()&&(on()||standby())&&enqueue(0x69);}
  bool cycleFanSpeed(){return ready()&&on()&&enqueue(0x67);}
  bool cycleMode(){return ready()&&on()&&enqueue(0x68);}
  bool setPower(bool enable){if(!ready()||(!on()&&!standby()))return false;wantPower=enable;return true;}
  bool setFanSpeed(int speed){if(!ready()||!on()||fan()<0||speed<0||speed>2)return false;wantFan=speed;fanSteps=0;return true;}
  // Native mode values: 2 dry, 4 basement, 8 living, 16 continuous.
  bool setMode(uint8_t value){if(!ready()||!on()||(value!=2&&value!=4&&value!=8&&value!=16))return false;wantMode=value;modeSteps=0;return true;}
  bool prioritizeInhibit(){if(pairAt||!fresh()||!on()||heartbeatMuted)return false;if(wantInhibit==1)return true;cancel();armed=true;failed=false;wantInhibit=1;return true;}
  struct Counters {uint32_t ack,timeouts,retries,recovered,exhausted,latencyTotal,latencyMax,goodFrames,badFrames,rxDrops,transmissions;};
  Counters counters()const{return {ackCount,timeoutCount,retryCount,recoveredCount,exhaustedCount,ackTotal,ackMax,good,bad,drops,sent};}
  bool inhibitCompressor(){if(!ready()||!on())return false;wantInhibit=1;return true;}
  bool releaseCompressor(){if(!ready()||!on())return false;wantInhibit=0;return true;}
  // This is an ordinary acknowledged standby request, not an emergency stop.
  bool requestStandby(){if(!armed||!fresh()||(!on()&&!standby()))return false;wantFan=wantMode=wantInhibit=-1;wantPower=0;queued=0;return true;}
  struct Status {bool valid,powerKnown,powerOn,relayReported,inhibited,permission,lockout,bucketCandidate,defrostIndicatorCandidate;int fanSpeed;uint8_t mode,humidity,targetHumidity;uint32_t ageMs;uint8_t raw[18];};
  Status getStatus(){Status v{};v.valid=fresh();v.powerKnown=v.valid&&(on()||standby());v.powerOn=v.valid&&on();v.relayReported=v.valid&&relay();v.inhibited=v.valid&&inhibit();v.permission=v.valid&&!!(st[10]&64);v.lockout=v.valid&&lockout();v.bucketCandidate=v.valid&&!!(st[9]&16);v.defrostIndicatorCandidate=v.valid&&!!(st[3]&4);v.fanSpeed=v.valid&&on()?fan():-1;v.mode=v.valid?st[7]:0;v.humidity=st[12];v.targetHumidity=st[11];v.ageMs=have?millis()-last:UINT32_MAX;memcpy(v.raw,st,18);return v;}
  void setRawLoggingEnabled(bool enable){verbose=enable;}
  void printStatus(Print& out=Serial){status(out);if(fresh())out.printf("status_age_ms=%lu defrost_indicator_candidate=%d\n",(unsigned long)(millis()-last),!!(st[3]&4));out.printf("good=%lu bad=%lu dropped=%lu TX=%lu armed=%d fault=%d busy=%d heartbeat_muted=%d\n",(unsigned long)good,(unsigned long)bad,(unsigned long)drops,(unsigned long)sent,armed,failed,isBusy(),heartbeatMuted);out.printf("ZAF_COMMANDS ack=%lu timeouts=%lu retries=%lu recovered=%lu exhausted=%lu ack_max_ms=%lu\n",(unsigned long)ackCount,(unsigned long)timeoutCount,(unsigned long)retryCount,(unsigned long)recoveredCount,(unsigned long)exhaustedCount,(unsigned long)ackMax);}
  // No light or direct auto-humidity command; UI removed.
};

} // namespace suelo
