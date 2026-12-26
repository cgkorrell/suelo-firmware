#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <SueloCore.h>
#include <services/OtaPollService.h>
#include <services/OtaInstaller.h>
#include <services/HttpsTransport.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <time.h>
#include <math.h>
#include <atomic>
#include "HmiHardware.h"
#include "HmiVersion.h"
#include "HmiTelemetry.h"
#include "HmiLocal.h"
#include "HmiUi.h"
#include "HmiPaint.h"
#include "broker_ca.h"
using namespace hmi;
Display lcd; Local lan; Feed cloud[DEVICES]; suelo::ConnectivityService net; suelo::OtaPollService otaPoll; suelo::OtaInstaller installer;
constexpr char SELF[]="suelo/rancho/hmi1/";
constexpr char CMD[]="suelo/rancho/hmi1/cmd", HMI_TOPIC_STATUS[]="suelo/rancho/hmi1/status", EVENT[]="suelo/rancho/hmi1/event", AVAIL[]="suelo/rancho/hmi1/availability", DIAG[]="suelo/rancho/hmi1/diag";
struct Broker {uint32_t magic=0x484d4931;char host[128]={},user[96]={},password[128]={};};Broker broker,staged;
struct UiSettings {uint32_t magic=0x484d5531;uint8_t brightness=100,spanish=0;uint16_t sleep=120;};UiSettings ui;
uint8_t rotation=ROTATION;
const char* touchCalKey(){return rotation==1?"cal_v1":"cal_r3";}
struct HmiRxMessage {Sample sample;bool offline=false;uint32_t epoch=0;};
struct Event {uint32_t at;time_t wallTime;char text[64];};
QueueHandle_t inbox[DEVICES]={},events=nullptr,commands=nullptr,tx=nullptr; TaskHandle_t mqttTask=nullptr;
struct Tx {uint8_t kind;char text[320];}; // only HMI1-owned topics
std::atomic<bool> mqttOnline{false},pauseMqtt{false},mqttPaused{false},mqttEnabled{true};std::atomic<uint32_t> epoch{0},mqttReject{0},mqttDrops{0};
WiFiClientSecure tls;PubSubClient mqtt(tls);
uint32_t seenEpoch=0,bootAt=0,lastTouch=0,lastDraw=0,lastStatus=0,otaTarget=0,requestAt=0,checkBefore=0,lastAuto=0;bool displayOK=false,calibrated=false,netOK=false,otaReady=false,otaAuto=false,otaStorage=true,bootPending=false,latched=false,installing=false,requested=false,preparing=false,asleep=false,pressed=false,dirty=true,configDirty=false;
suelo::OtaManifest candidateImage;uint32_t prepareAt=0;bool previousPolling=true;
uint16_t cal[8];int page=0;Event history[8]{};unsigned histNext=0,histCount=0;char serialLine[300];size_t lineLen=0;bool lineOverflow=false;char lastOtaEvent[64]="NONE";
void prefix(){Serial.printf("DEVICE=HMI1 VERSION=%s BUILD=%u ",VERSION,BUILD);}void say(const char* s){prefix();Serial.println(s);}
uint32_t largest(){return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);}
bool online(){return net.connected();}bool clockOK(){return net.clockSynced();}
void txText(uint8_t kind,const char* s){if(!tx||!mqttOnline.load())return;Tx m{};m.kind=kind;snprintf(m.text,sizeof m.text,"DEVICE=HMI1 VERSION=%s BUILD=%u %s",VERSION,BUILD,s);xQueueSend(tx,&m,0);}
void record(const char* s,uint32_t at){Event e{};e.at=at;time_t stamp=time(nullptr);if(stamp>1700000000)e.wallTime=stamp-(millis()-at)/1000;snprintf(e.text,sizeof e.text,"%s",s);history[histNext]=e;histNext=(histNext+1)%8;if(histCount<8)histCount++;dirty=true;}
void event(const char* s){if(!strncmp(s,"OTA_",4))snprintf(lastOtaEvent,sizeof lastOtaEvent,"%s",s);say(s);record(s,millis());txText(1,s);}
const char* tr(const char* en,const char* es){return ui.spanish?es:en;}
void loadConfig(){Preferences p;if(p.begin("hmi1cfg",true)){Broker b;if(p.getBytesLength("broker")==sizeof b&&p.getBytes("broker",&b,sizeof b)==sizeof b&&b.magic==broker.magic&&memchr(b.host,0,sizeof b.host)&&memchr(b.user,0,sizeof b.user)&&memchr(b.password,0,sizeof b.password))broker=b;UiSettings u;if(p.getBytesLength("ui")==sizeof u&&p.getBytes("ui",&u,sizeof u)==sizeof u&&u.magic==ui.magic&&u.brightness>=10&&u.brightness<=100&&u.spanish<=1&&u.sleep<=3600)ui=u;uint8_t r=p.getUChar("rotation",ROTATION);if(r==1||r==3)rotation=r;mqttEnabled.store(p.getBool("mqtt_on",broker.host[0]&&broker.user[0]));p.end();}else mqttEnabled=false;staged=broker;}
bool saveUi(){Preferences p;if(!p.begin("hmi1cfg",false))return false;bool ok=p.putBytes("ui",&ui,sizeof ui)==sizeof ui;p.end();return ok;}
bool saveBroker(){Preferences p;if(!p.begin("hmi1cfg",false))return false;bool ok=p.putBytes("broker",&staged,sizeof staged)==sizeof staged;p.end();return ok;}
bool journal(uint32_t target){Preferences p;if(!p.begin("ota_HMI1",false)){otaStorage=false;return false;}bool ok=p.putUInt("target",target)==4;p.end();if(ok)otaTarget=target;else otaStorage=false;return ok;}
bool saveAuto(bool on){Preferences p;if(!p.begin("ota_HMI1",false)){otaStorage=false;return false;}bool ok=p.putBool("auto",on)==1;p.end();if(ok)otaAuto=on;else otaStorage=false;return ok;}
void restoreOta(){Preferences p;if(!p.begin("ota_HMI1",false)){otaStorage=false;return;}otaTarget=p.getUInt("target",0);otaAuto=p.getBool("auto",false);p.end();bootPending=otaTarget==BUILD;latched=otaTarget&&!bootPending;}
const char* otaState(){return !otaStorage?"STORAGE_FAULT":latched?"FAILED_LATCHED":bootPending?"BOOT_PENDING":installing?"INSTALLING":preparing?"PREPARING":requested?"CHECK_REQUESTED":!otaReady?"UNAVAILABLE":"IDLE";}
void otaStatus(){auto r=esp_ota_get_running_partition(),n=esp_ota_get_next_update_partition(nullptr);char b[300];snprintf(b,sizeof b,"OTA state=%s auto=%d poll=%d manifest=%u candidate=%lu http=%d target=%lu phase=%d error=%d bytes=%lu running=%s next=%s slot=%lu",otaState(),otaAuto,otaPoll.enabled(),unsigned(otaPoll.stateCode()),(unsigned long)otaPoll.candidateBuild(),otaPoll.lastHttp(),(unsigned long)otaTarget,int(installer.state()),installer.lastError(),(unsigned long)installer.bytesWritten(),r?r->label:"NONE",n?n->label:"NONE",(unsigned long)(n?n->size:0));say(b);txText(2,b);}
void mqttCallback(char* topic,byte* data,unsigned len){if(!len||len>850||memchr(data,0,len)){mqttReject++;return;}char b[851];memcpy(b,data,len);b[len]=0;if(!strcmp(topic,CMD)){uint8_t c=!strcmp(b,"diag")?1:!strcmp(b,"ota update")?2:!strcmp(b,"ota status")?3:!strcmp(b,"ota check")?4:0;if(c)xQueueSend(commands,&c,0);else mqttReject++;return;}
 for(int d=0;d<DEVICES;d++){char path[64];snprintf(path,sizeof path,"suelo/rancho/%s/status",topics[d]);if(!strcmp(path,topic)){HmiRxMessage w{};w.epoch=epoch.load();if(parse(d,b,len,millis(),w.sample))xQueueOverwrite(inbox[d],&w);else mqttReject++;return;}snprintf(path,sizeof path,"suelo/rancho/%s/availability",topics[d]);if(!strcmp(path,topic)){if(!strcmp(b,"offline")){HmiRxMessage w{};w.epoch=epoch.load();w.offline=true;xQueueOverwrite(inbox[d],&w);}return;}}
 // Classify known SUP events, never retain or print arbitrary message payloads.
 if(!strcmp(topic,"suelo/rancho/sup1/event")){const char* label=strstr(b,"CONTACT_FAULT")?"SUP1 contact fault":strstr(b,"RESET_PULSE_COMPLETE")?"SUP1 reset pulse completed":strstr(b,"REMOTE_FAULT_CLEAR")?"SUP1 fault cleared":strstr(b,"REMOTE_POLICY_OFF")?"SUP1 policy off":strstr(b,"TARGET_BOOT")?"SUP1 target boot event":strstr(b,"OTA_BOOT_PASS")?"SUP1 OTA boot passed":nullptr;if(label){Event e{};e.at=millis();snprintf(e.text,sizeof e.text,"%s",label);xQueueSend(events,&e,0);}}
}
void mqttWorker(void*){if(!mqtt.setBufferSize(1200)){mqttReject++;for(;;){mqttPaused.store(pauseMqtt.load());vTaskDelay(pdMS_TO_TICKS(100));}}mqtt.setServer(broker.host,8883);mqtt.setCallback(mqttCallback);mqtt.setKeepAlive(30);mqtt.setSocketTimeout(4);tls.setCACert(BROKER_CA);tls.setHandshakeTimeout(8);char client[40];snprintf(client,sizeof client,"HMI1-%08lx",(unsigned long)ESP.getEfuseMac());uint32_t lastTry=0;bool tried=false;
 for(;;){if(pauseMqtt.load()||!mqttEnabled.load()||!online()||!clockOK()){if(mqtt.connected()){mqtt.publish(AVAIL,"offline",true);mqtt.disconnect();}tls.stop();if(mqttOnline.exchange(false)){epoch++;mqttDrops++;xQueueReset(tx);xQueueReset(commands);}mqttPaused.store(pauseMqtt.load());vTaskDelay(pdMS_TO_TICKS(100));continue;}mqttPaused=false;
  if(!mqtt.connected()){if(mqttOnline.exchange(false)){epoch++;mqttDrops++;xQueueReset(tx);xQueueReset(commands);}if(broker.host[0]&&broker.user[0]&&(!tried||millis()-lastTry>=15000)&&suelo::HttpsTransport::tryAcquire()){tried=true;lastTry=millis();tls.stop();bool ok=mqtt.connect(client,broker.user,broker.password,AVAIL,1,true,"offline",true);suelo::HttpsTransport::release();if(ok){epoch++;bool sub=mqtt.subscribe(CMD,1);for(int d=0;d<DEVICES;d++){char p[64];snprintf(p,sizeof p,"suelo/rancho/%s/status",topics[d]);sub=mqtt.subscribe(p,1)&&sub;snprintf(p,sizeof p,"suelo/rancho/%s/availability",topics[d]);sub=mqtt.subscribe(p,1)&&sub;}sub=mqtt.subscribe("suelo/rancho/sup1/event",1)&&sub;if(sub&&mqtt.publish(AVAIL,"online",true))mqttOnline=true;else{mqtt.disconnect();tls.stop();}}}vTaskDelay(pdMS_TO_TICKS(100));continue;}
  mqtt.loop();Tx m;for(int i=0;i<3&&xQueueReceive(tx,&m,0)==pdPASS;i++)mqtt.publish(m.kind==0?HMI_TOPIC_STATUS:m.kind==1?EVENT:DIAG,m.text,m.kind==0);vTaskDelay(pdMS_TO_TICKS(25));
 }
}
void drain(){uint32_t e=epoch.load();if(e!=seenEpoch){seenEpoch=e;for(auto& f:cloud)f.clear();dirty=true;}for(int i=0;i<DEVICES;i++){HmiRxMessage w;if(xQueueReceive(inbox[i],&w,0)==pdPASS&&w.epoch==seenEpoch){if(w.offline){cloud[i].clear();cloud[i].offline=true;}else cloud[i].ingest(w.sample,false);}}Event v;while(xQueueReceive(events,&v,0)==pdPASS)record(v.text,v.at);}
void memory(){char b[260];snprintf(b,sizeof b,"MEM heap=%u min_heap=%u largest_internal=%lu internal_free=%u psram=%u app_bytes=%u flash=%u",ESP.getFreeHeap(),ESP.getMinFreeHeap(),(unsigned long)largest(),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),ESP.getPsramSize(),ESP.getSketchSize(),ESP.getFlashChipSize());say(b);txText(2,b);}
void diag(){char b[260];snprintf(b,sizeof b,"DIAG display=%d touch_cal=%d w=%d h=%d rotation=%d brightness=%u sleep_s=%u wifi=%d ip=%s rssi=%ld mqtt=%d mqtt_enabled=%d mqtt_drops=%lu rejected=%lu time=%d read_only=1",displayOK,calibrated,lcd.width(),lcd.height(),rotation,ui.brightness,ui.sleep,online(),WiFi.localIP().toString().c_str(),(long)WiFi.RSSI(),mqttOnline.load(),mqttEnabled.load(),(unsigned long)mqttDrops.load(),(unsigned long)mqttReject.load(),clockOK());say(b);txText(2,b);memory();otaStatus();say(lastOtaEvent);txText(2,lastOtaEvent);for(int d=0;d<DEVICES;d++){auto now=millis();auto s=select(lan.feed[d],cloud[d],now);snprintf(b,sizeof b,"SOURCE target=%s selected=%s cloud_fresh=%d lan_fresh=%d lan_configured=%d lan_accepted=%lu lan_rejected=%lu age_ms=%lu version=%s build=%lu",names[d],lan.feed[d].fresh(now)?(strstr(lan.feed[d].sample.version,"-sim")?"SIM":"LAN"):cloud[d].fresh(now)?"MQTT":"NONE",cloud[d].fresh(now),lan.feed[d].fresh(now),lan.configured(d),(unsigned long)lan.accepted(d),(unsigned long)lan.rejected(d),(unsigned long)(s?now-s->received:UINT32_MAX),s?s->version:"NONE",(unsigned long)(s?s->build:0));say(b);txText(2,b);}}
using namespace hmi::style;
void textAt(int x,int y,const char* s,uint16_t color=INK,int kind=0,int w=0,uint16_t bg=BG,bool center=false);
void textAt(int x,int y,const char* s,uint16_t color,int kind,int w,uint16_t bg,bool center){paint::text(lcd,x,y,w?w:480-x,s,kind,color,bg,center);}
struct DrawCell {int x=0,y=0,w=0,kind=0;uint16_t col=0,bg=0;char text[80]={};bool valid=false;};DrawCell drawCache[48];
void lineValue(int x,int y,int w,const char* s,uint16_t col=INK,int kind=0,uint16_t bg=PANEL);
void lineValue(int x,int y,int w,const char* s,uint16_t col,int kind,uint16_t bg){
 int fit=kind;while(fit>0&&paint::width(s,fit)>w) --fit;
 // Never truncate numerical values; label overflow is clipped at a glyph boundary.
 if(kind>=2&&paint::width(s,fit)>w)s="—";
 DrawCell* c=nullptr;for(auto& a:drawCache){if(a.valid&&a.x==x&&a.y==y){c=&a;break;}if(!a.valid&&!c)c=&a;}
 if(c&&c->valid&&c->w==w&&c->kind==kind&&c->col==col&&c->bg==bg&&!strcmp(c->text,s))return;
 lcd.fillRect(x,y,w,paint::face(kind).height,bg);textAt(x,y,s,col,fit,w,bg);
 if(c){c->x=x;c->y=y;c->w=w;c->kind=kind;c->col=col;c->bg=bg;c->valid=true;snprintf(c->text,sizeof c->text,"%s",s);}}
void card(int x,int y,int w,int h,uint16_t bg=PANEL);
void card(int x,int y,int w,int h,uint16_t bg){lcd.fillRoundRect(x,y,w,h,8,bg);if(bg==PANEL)lcd.drawRoundRect(x,y,w,h,8,STROKE);}
void brightness(){if(displayOK)lcd.setBrightness(asleep?0:uint8_t((unsigned(ui.brightness)*255+50)/100));}
const char* pageName(int p){switch(p){case 0:return tr("Home","Inicio");case 1:return tr("Water","Agua");case 2:return tr("Power","Energía");case 3:return tr("Events","Eventos");default:return tr("System","Sistema");}}
void base(uint32_t now);
void fmtMetric(char* b,size_t n,int32_t v,int div,const char* unit){if(v==INT32_MIN)snprintf(b,n,"— %s",unit);else if(div==1)snprintf(b,n,"%ld %s",(long)v,unit);else snprintf(b,n,"%.1f %s",double(v)/div,unit);}
const char* source(int d,uint32_t now){return lan.feed[d].fresh(now)?(strstr(lan.feed[d].sample.version,"-sim")?"SIM":"LAN"):cloud[d].fresh(now)?"MQTT":"--";}
const char* linkName(Link l){switch(l){case Link::UNCONFIGURED:return tr("Not configured","Sin configurar");case Link::WAITING:return tr("Waiting","Esperando");case Link::FRESH:return tr("Online","En línea");case Link::STALE:return tr("Stale","Vencido");default:return tr("Offline","Sin conexión");}}
uint16_t linkColor(Link l){return l==Link::FRESH?GOOD:l==Link::UNCONFIGURED?MUTED:l==Link::OFFLINE?BAD:WARN;}
uint16_t stateColor(const char* s){auto t=equipmentTone(s);return t==Tone::GOOD?GOOD:t==Tone::BAD?BAD:t==Tone::NEUTRAL?MUTED:t==Tone::CYCLE?uint16_t(0x34BF):WARN;}
const char* stateName(const char* s){if(!strcmp(s,"PRODUCING")||!strcmp(s,"RUNNING"))return tr("RUNNING","OPERANDO");if(!strcmp(s,"DEFROST"))return tr("DEFROST / DRAIN","DESHIELO");if(!strcmp(s,"STARTING"))return tr("STARTING","INICIANDO");if(!strcmp(s,"STOPPING"))return tr("STOPPING","DETENIENDO");if(!ui.spanish)return s;if(!strcmp(s,"UNKNOWN"))return "DESCONOCIDO";if(!strcmp(s,"FAULT"))return "FALLO";if(!strcmp(s,"STANDBY"))return "EN ESPERA";if(!strcmp(s,"BUSY"))return "OCUPADO";if(!strcmp(s,"PRODUCING"))return "PRODUCIENDO";if(!strcmp(s,"ARMED"))return "ARMADO";if(!strcmp(s,"DISARMED"))return "DESARMADO";if(!strcmp(s,"CHARGING"))return "CARGANDO";if(!strcmp(s,"DISCHARGING"))return "DESCARGANDO";return s;}
struct DeviceView {bool ever=false,initialized=false;Link last=Link::UNCONFIGURED;char state[20]={};char via[8]={};};DeviceView view[DEVICES];
Link deviceLink(int d,uint32_t now){bool fresh=select(lan.feed[d],cloud[d],now)!=nullptr;bool cloudExpected=mqttEnabled.load()&&broker.host[0]&&broker.user[0];return linkState(lan.configured(d)||cloudExpected||fresh,online(),fresh,view[d].ever,cloud[d].offline&&!lan.configured(d));}
void observeDevices(){uint32_t now=millis();for(int d=0;d<DEVICES;d++){auto& v=view[d];auto s=select(lan.feed[d],cloud[d],now);if(s)v.ever=true;Link l=deviceLink(d,now);char b[64];
 if((v.initialized&&l!=v.last)||(!v.initialized&&l==Link::FRESH)){const char* label=l==Link::FRESH?(v.initialized&&(v.last==Link::STALE||v.last==Link::OFFLINE)?"RECOVERED":"CONNECTED"):l==Link::STALE?"STALE":l==Link::OFFLINE?"OFFLINE":l==Link::WAITING?"WAITING":"UNCONFIGURED";snprintf(b,sizeof b,"%s %s",names[d],label);event(b);}
 if(s){if(v.state[0]&&strcmp(v.state,s->state)){snprintf(b,sizeof b,"%s STATE %s",names[d],s->state);event(b);}if(v.via[0]&&strcmp(v.via,source(d,now))){snprintf(b,sizeof b,"%s SOURCE %s",names[d],source(d,now));event(b);}snprintf(v.state,sizeof v.state,"%s",s->state);snprintf(v.via,sizeof v.via,"%s",source(d,now));}
 else if(l==Link::UNCONFIGURED){v.ever=false;v.state[0]=0;v.via[0]=0;}
 v.last=l;v.initialized=true;}}
uint16_t cardBg(int d,uint32_t now){return (d==1||d==2)&&deviceLink(d,now)==Link::FRESH?DEEP:PANEL;}
uint16_t onCard(uint16_t bg){return bg==DEEP?PANEL:INK;}
uint16_t mutedCard(uint16_t bg){return bg==DEEP?LIGHT_INK:MUTED;}
void linkLine(int d,int x,int y,int w,uint32_t now,uint16_t bg=PANEL);
void linkLine(int d,int x,int y,int w,uint32_t now,uint16_t bg){char b[80];auto s=select(lan.feed[d],cloud[d],now);Link l=deviceLink(d,now);if(s)snprintf(b,sizeof b,"%s · %s %lus",linkName(l),source(d,now),(unsigned long)((now-s->received)/1000));else snprintf(b,sizeof b,"%s",linkName(l));lineValue(x,y,w,b,bg==DEEP?LIGHT_GOOD:linkColor(l),0,bg);}
void equipmentLine(int x,int y,int w,const Sample* s,uint16_t bg=PANEL);
void equipmentLine(int x,int y,int w,const Sample* s,uint16_t bg){lineValue(x,y,w,s?stateName(s->state):tr("State —","Estado —"),s?stateColor(s->state):MUTED,1,bg);}
void detailMetric(int x,int y,int w,const char* label,int32_t v,int div,const char* unit,uint16_t bg=PANEL);
void detailMetric(int x,int y,int w,const char* label,int32_t v,int div,const char* unit,uint16_t bg){char b[48];lineValue(x,y,w,label,mutedCard(bg),0,bg);fmtMetric(b,sizeof b,v,div,unit);lineValue(x,y+15,w,b,v==INT32_MIN?mutedCard(bg):onCard(bg),2,bg);}
const char* scheduleName(const Sample* s){if(!s)return "—";switch(s->scheduleMode){case -1:return tr("Scheduling Disabled","Programación desactivada");case 0:return "Mode 0";case 1:return "Mode 1";case 2:return "Mode 2";case 3:return tr("Automatic","Automático");default:return "—";}}
int32_t dp10(int32_t t,int32_t rh){if(t==INT32_MIN||rh<=0||rh>1000)return INT32_MIN;float c=t/10.f,g=logf(rh/1000.f)+17.62f*c/(243.12f+c);return lroundf(2431.2f*g/(17.62f-g));}
int32_t sumMetric(int32_t a,int32_t b){if(a==INT32_MIN||b==INT32_MIN||int64_t(a)+b>INT32_MAX)return INT32_MIN;return a+b;}
int32_t hours10(int32_t s){return s==INT32_MIN?s:lround(s/360.0);}
void compactMetric(int x,int y,int w,const char* label,int32_t v,int div,const char* unit){char b[48];lineValue(x,y,w,label,MUTED,0,PANEL);fmtMetric(b,sizeof b,v,div,unit);lineValue(x,y+13,w,b,v==INT32_MIN?MUTED:INK,1,PANEL);}
void waterRow(int y,const Sample& a){char b[100],x[24],z[24],w[24];fmtMetric(x,sizeof x,a.reservoirMl,1000,"L");fmtMetric(z,sizeof z,a.waterMl,1000,"L");fmtMetric(w,sizeof w,a.water24hMl,1000,"L");snprintf(b,sizeof b,"Res: %s  Today: %s  24h: %s",x,z,w);lineValue(20,y+21,440,b,INK,1,PANEL);int32_t rates[]={a.rate5m,a.rate1h,a.rate24h};char* out[]={x,z,w};for(int i=0;i<3;i++){if(rates[i]==INT32_MIN)snprintf(out[i],24,"—");else snprintf(out[i],24,"%.2f",rates[i]/1000.0);}snprintf(b,sizeof b,"5m/1h/24h: %s / %s / %s L/h",x,z,w);lineValue(20,y+42,440,b,INK,1,PANEL);}
void titleAt(const char* s){textAt(12,50,s,INK,2,456,BG);}

// Icons drawn directly with LovyanGFX primitives, no new image/font assets.
constexpr uint16_t SYS_BLUE=style::rgb(28,106,206),SYS_LIGHT=style::rgb(227,239,250);
void iconAt(int icon,int x,int y,uint16_t c,bool solid=false){
 switch(icon){
 case 0: // home
  lcd.drawLine(x-10,y,x,y-10,c);lcd.drawLine(x,y-10,x+10,y,c);lcd.drawRect(x-8,y,16,10,c);lcd.drawRect(x-2,y+3,4,7,c);break;
 case 1: // water
  lcd.drawLine(x,y-11,x-8,y+2,c);lcd.drawLine(x,y-11,x+8,y+2,c);lcd.drawLine(x-8,y+2,x-6,y+8,c);lcd.drawLine(x+8,y+2,x+6,y+8,c);lcd.drawLine(x-6,y+8,x,y+11,c);lcd.drawLine(x+6,y+8,x,y+11,c);break;
 case 2: // power
  lcd.drawLine(x+1,y-12,x-8,y+2,c);lcd.drawLine(x-8,y+2,x,y+2,c);lcd.drawLine(x,y+2,x-2,y+12,c);lcd.drawLine(x-2,y+12,x+9,y-3,c);lcd.drawLine(x+9,y-3,x+2,y-3,c);lcd.drawLine(x+2,y-3,x+1,y-12,c);break;
 case 3: // events
  lcd.drawCircle(x,y+1,8,c);lcd.fillRect(x-9,y+1,18,8,c);lcd.drawFastHLine(x-10,y+9,20,c);lcd.fillCircle(x,y+12,2,c);lcd.fillCircle(x,y-10,2,c);break;
 case 4: // system
  lcd.drawCircle(x,y,8,c);lcd.drawCircle(x,y,4,c);
  lcd.drawFastHLine(x-12,y,4,c);lcd.drawFastHLine(x+8,y,4,c);lcd.drawFastVLine(x,y-12,4,c);lcd.drawFastVLine(x,y+8,4,c);
  for(int a:{-1,1})for(int b:{-1,1})lcd.drawLine(x+a*6,y+b*6,x+a*9,y+b*9,c);break;
 case 5: { // brightness icons
  if(solid)lcd.fillCircle(x,y,6,c);else lcd.drawCircle(x,y,6,c);
  const int dx[]={0,6,9,6,0,-6,-9,-6},dy[]={-9,-6,0,6,9,6,0,-6};
  for(int i=0;i<8;i++)lcd.drawLine(x+dx[i],y+dy[i],x+dx[i]*13/9,y+dy[i]*13/9,c);
  break;
 }
 case 6: // language
  lcd.drawCircle(x,y,11,c);lcd.drawFastHLine(x-10,y,21,c);lcd.drawFastVLine(x,y-11,23,c);
  lcd.drawLine(x-6,y-8,x-4,y+8,c);lcd.drawLine(x+6,y-8,x+4,y+8,c);break;
 case 7: // download
  lcd.drawFastVLine(x,y-10,15,c);lcd.drawLine(x-6,y-1,x,y+5,c);lcd.drawLine(x,y+5,x+6,y-1,c);
  lcd.drawFastHLine(x-9,y+11,19,c);lcd.drawFastVLine(x-9,y+6,6,c);lcd.drawFastVLine(x+9,y+6,6,c);break;
 }
}
void uptimeText(char* b,size_t n,uint32_t t){
 unsigned long d=t/86400,h=t/3600%24,m=t/60%60;
 if(d)snprintf(b,n,"%lud %02luh",d,h);else snprintf(b,n,"%luh %02lum",(unsigned long)(t/3600),m);
}
const Sample* systemSample(int d,uint32_t now){return d<4?select(lan.feed[d],cloud[d],now):nullptr;}
bool systemOnline(int d,uint32_t now){return d==4?displayOK&&online():deviceLink(d,now)==Link::FRESH;}
void systemValue(int d,int f,uint32_t now,char* out,size_t n){
 auto a=systemSample(d,now);
 if(f==0){const char* state=d==4?(!displayOK?"FAULT":online()?"OK":"OFFLINE"):!a?"OFFLINE":d==0?(a->fault==1?"FAULT":a->fault==0?"OK":"UNKNOWN"):stateName(a->state);snprintf(out,n,"%s",state);}
 else if(f==1){if(d==4)snprintf(out,n,"%s (%u)",VERSION,BUILD);else if(a)snprintf(out,n,"%s (%lu)",a->version,(unsigned long)a->build);else snprintf(out,n,"—");}
 else if(f==2){if(d==4){if(online())snprintf(out,n,"%s",WiFi.localIP().toString().c_str());else snprintf(out,n,"—");}
  else if(lan.configured(d))snprintf(out,n,"%s",lan.peerAddress(d).toString().c_str());else snprintf(out,n,"—");}
 else {if(d==4)uptimeText(out,n,millis()/1000);else if(a)uptimeText(out,n,a->uptime+uint32_t(now-a->received)/1000);else snprintf(out,n,"—");}
}
const char* systemLabel(int f){switch(f){case 0:return tr("Status","Estado");case 1:return tr("Version/build","Versión/build");case 2:return tr("IP address","Dirección IP");default:return tr("Uptime","Tiempo activo");}}
void systemField(int d,int f,int x,int y,int lw,int vw,uint32_t now){
 char value[56];systemValue(d,f,now,value,sizeof value);
 lineValue(x,y,lw,systemLabel(f),MUTED,0,PANEL);
 uint16_t color=INK;
 if(f==0){
  auto a=systemSample(d,now);
  color=!systemOnline(d,now)?MUTED:d==4?(displayOK?GOOD:BAD):d==0?(a&&a->fault==1?BAD:a&&a->fault==0?GOOD:WARN):a?stateColor(a->state):WARN;
 }
 lineValue(x+lw+3,y,vw,value,color,0,PANEL);
}
void systemCard(int d,int x,int y,uint32_t now){
 bool fresh=systemOnline(d,now);uint16_t color=fresh?GOOD:d==4||deviceLink(d,now)==Link::OFFLINE?BAD:WARN;
 lcd.fillCircle(x+79,y+10,4,color);
 textAt(x+8,y+2,d==4?"HMI1":names[d],INK,1,67,SYS_LIGHT);
 textAt(x+90,y+2,fresh?tr("Online","En línea"):tr("Offline","Sin conexión"),color,0,95,SYS_LIGHT);
 textAt(x+205,y+1,">",SYS_BLUE,1,13,SYS_LIGHT,true);
 for(int f=0;f<4;f++)systemField(d,f,x+9,y+18+16*f,88,116,now);
}
void systemExtra(int d,uint32_t now){
 char b[150],v1[24],v2[24];auto a=systemSample(d,now);
 if(d==4){snprintf(b,sizeof b,"Wi-Fi: %s   MQTT: %s   RSSI: %ld dBm",online()?"ON":"OFF",!mqttEnabled.load()?"OFF":mqttOnline.load()?"ON":"—",online()?(long)WiFi.RSSI():0L);
  lineValue(22,209,435,b,INK,0,PANEL);snprintf(b,sizeof b,"OTA: %s   Candidate: %lu",otaState(),(unsigned long)otaPoll.candidateBuild());lineValue(22,230,435,b,MUTED,0,PANEL);}
 else if(d==0){snprintf(b,sizeof b,"Scheduling: %s",scheduleName(a));lineValue(22,209,435,b,INK,0,PANEL);
  snprintf(b,sizeof b,"Reset: %s   Source: %s",a?(a->armed?"ARMED":"DISARMED"):"—",source(0,now));lineValue(22,230,435,b,MUTED,0,PANEL);}
 else {fmtMetric(v1,sizeof v1,a?a->reservoirMl:INT32_MIN,1000,"L");fmtMetric(v2,sizeof v2,a?a->waterMl:INT32_MIN,1000,"L");
  snprintf(b,sizeof b,"Reservoir: %s    Water today: %s",v1,v2);lineValue(22,209,435,b,INK,0,PANEL);
  fmtMetric(v1,sizeof v1,a?a->outletTemp10:INT32_MIN,10,"°C");fmtMetric(v2,sizeof v2,a?a->comp10:INT32_MIN,10,"°C");
  snprintf(b,sizeof b,"Exhaust: %s    Compressor: %s",v1,v2);lineValue(22,230,435,b,MUTED,0,PANEL);}
}

void base(uint32_t now){
 for(auto& c:drawCache)c.valid=false;lcd.fillScreen(BG);
 if(page==SYSTEM||systemDevicePage(page)){iconAt(4,30,24,SYS_BLUE);textAt(54,10,tr("System","Sistema"),INK,2,220,BG);}
 else{lcd.fillRoundRect(10,8,34,34,7,DEEP);textAt(10,8,"S",LIGHT_INK,4,34,DEEP,true);
 textAt(52,7,"SUELO RESILIENTE",MUTED,1,270,BG);textAt(52,20,"Living Lab",INK,2,270,BG);}
 lcd.drawFastHLine(10,47,460,page==SYSTEM||systemDevicePage(page)?SYS_BLUE:STROKE);
 lcd.fillRoundRect(10,259,460,41,8,NAV);lcd.drawRoundRect(10,259,460,41,8,STROKE);
 for(int i=0;i<5;i++){int x=13+i*92;bool active=i==navPage(page);if(active){lcd.fillRoundRect(x,262,86,35,6,SYS_LIGHT);lcd.drawRoundRect(x,262,86,35,6,SYS_BLUE);}iconAt(i,x+43,279,active?SYS_BLUE:INK);}
 
 if(page==HOME){int ds[]={1,2,3,0};for(int i=0;i<4;i++){int d=ds[i],x=i%2?244:10,y=i/2?153:52;uint16_t bg=cardBg(d,now);card(x,y,226,96,bg);textAt(x+11,y+4,names[d],onCard(bg),2,180,bg);textAt(x+197,y+6,">",mutedCard(bg),1,17,bg,true);}}
 else if(page==WATER){for(int i=0;i<3;i++){int y=52+i*66;card(10,y,460,63);textAt(20,y+3,i?names[i]:tr("COMBINED","TOTAL"),INK,1,140,PANEL);}}
 else if(page==AWG1_DETAIL||page==AWG2_DETAIL){titleAt(page==AWG1_DETAIL?"AWG1":"AWG2");for(int i=0;i<15;i++)card(10+(i%3)*156,83+(i/3)*34,148,33);}
 else if(page==POWER){titleAt(tr("Power · PMON","Energía · PMON"));for(int i=0;i<3;i++)card(10+i*156,100,148,73);}
 else if(page==EVENTS){titleAt(tr("Recent events","Eventos recientes"));card(10,79,460,172);}
 else if(page==SUP_DETAIL){titleAt("SUP1");card(10,77,460,47);for(int i=0;i<9;i++)card(10+(i%3)*156,128+(i/3)*34,148,33);}
 else if(page==SYSTEM){
  for(int i=0;i<4;i++){int x=i%2?244:10,y=i/2?136:50;card(x,y,226,82);lcd.fillRect(x+1,y+1,224,17,SYS_LIGHT);}
  const int bx[4]={18,130,242,354};for(int i=0;i<4;i++){lcd.fillRoundRect(bx[i],221,106,34,7,i==3?SYS_BLUE:NAV);lcd.drawRoundRect(bx[i],221,106,34,7,STROKE);}
  iconAt(5,bx[0]+53,238,INK,true);iconAt(5,bx[1]+53,238,INK,false);
  iconAt(6,bx[2]+19,238,INK);textAt(bx[2]+35,230,"ESP/ENG",INK,1,68,NAV,true);
  iconAt(7,bx[3]+18,238,PANEL);textAt(bx[3]+34,230,"FW Update",PANEL,1,69,SYS_BLUE,true);
 }else if(systemDevicePage(page)){
  int d=systemDevice(page);textAt(15,55,d==4?"HMI1":names[d],INK,2,320,BG);
  lcd.fillRoundRect(370,53,98,37,7,NAV);textAt(380,63,tr("Back","Volver"),GOOD,1,78,NAV,true);
  card(10,95,460,97);card(10,198,460,55);
 }
 else if(page==OTA_MENU){textAt(12,53,tr("Firmware update","Actualizar firmware"),INK,2,342,BG);lcd.fillRoundRect(370,53,98,39,7,NAV);textAt(375,65,tr("Back","Volver"),GOOD,1,88,NAV,true);card(10,97,460,55);lcd.fillRoundRect(18,159,444,43,8,NAV);textAt(24,170,tr("Check updates","Buscar actualización"),GOOD,2,432,NAV,true);lcd.fillRoundRect(18,209,444,43,8,DEEP);textAt(24,220,tr("Install update","Instalar actualización"),LIGHT_INK,2,432,DEEP,true);}
}
void systemClock(){char b[32];time_t w=time(nullptr);struct tm tm{};if(clockOK()&&localtime_r(&w,&tm))strftime(b,sizeof b,"%m-%d %H:%M",&tm);else snprintf(b,sizeof b,"Time not synced");lineValue(306,17,164,b,INK,0,BG);}
void headerSignal(){static int last=-1;static bool lastOnline=false;bool connected=online();unsigned n=bars(connected,connected?WiFi.RSSI():-127);if(last==int(n)&&lastOnline==connected&&!dirty)return;last=n;lastOnline=connected;
 lcd.fillRect(330,7,140,36,BG);uint16_t bg=connected?GREEN_BG:RED_BG;uint16_t fg=connected?GOOD:BAD;lcd.fillRoundRect(330,13,140,26,7,bg);
 for(unsigned i=0;i<4;i++){int h=5+4*i;lcd.fillRoundRect(338+i*5,32-h,4,h,1,i<n?fg:STROKE);}if(!connected)lcd.drawLine(337,15,358,34,BAD);
 textAt(363,18,connected?tr("LAN connected","Red conectada"):tr("LAN offline","Sin conexión"),fg,1,102,bg,true);
}
void render(){if(!displayOK||asleep)return;uint32_t now=millis();if(!dirty&&now-lastDraw<1000)return;lastDraw=now;lcd.startWrite();bool redraw=dirty;if(redraw)base(now);if(page==SYSTEM||systemDevicePage(page))systemClock();else headerSignal();dirty=false;char b[80];
 if(page==HOME){int ds[]={1,2,3,0};for(int i=0;i<4;i++){int d=ds[i],x=i%2?244:10,y=i/2?153:52;auto s=select(lan.feed[d],cloud[d],now);uint16_t bg=cardBg(d,now);linkLine(d,x+11,y+27,204,now,bg);
  if(d==0){snprintf(b,sizeof b,"%s",s&&s->fault?"FAULT":scheduleName(s));}else fmtMetric(b,sizeof b,s?(d==3?s->soc10:s->waterMl):INT32_MIN,d==3?10:1000,d==3?"%":"L");lineValue(x+11,y+44,d==0?204:101,b,onCard(bg),d==0?1:3,bg);
  // Status badge is separate from link; no green UNKNOWN.
  uint16_t sb=s? (equipmentTone(s->state)==Tone::BAD?RED_BG:equipmentTone(s->state)==Tone::GOOD?GREEN_BG:AMBER_BG):bg;
  if(redraw&&d!=0){lcd.fillRoundRect(x+114,y+47,102,23,8,sb);const char* state=s?stateName(s->state):"OFFLINE";textAt(x+117,y+51,state,s?stateColor(s->state):MUTED,paint::width(state,1)<=96?1:0,96,sb,true);}
  const char* label=d==0?tr("Scheduling","Programación"):d==3?tr("Battery charge","Carga de batería"):tr("Water today","Agua hoy");lineValue(x+11,y+76,204,label,mutedCard(bg),0,bg);}}
 else if(page==WATER){Sample missing{},total{};auto a=select(lan.feed[1],cloud[1],now);auto c=select(lan.feed[2],cloud[2],now);if(!a)a=&missing;if(!c)c=&missing;total.reservoirMl=sumMetric(a->reservoirMl,c->reservoirMl);total.waterMl=sumMetric(a->waterMl,c->waterMl);total.water24hMl=sumMetric(a->water24hMl,c->water24hMl);total.rate5m=sumMetric(a->rate5m,c->rate5m);total.rate1h=sumMetric(a->rate1h,c->rate1h);total.rate24h=sumMetric(a->rate24h,c->rate24h);waterRow(52,total);waterRow(118,*a);waterRow(184,*c);}
 else if(page==AWG1_DETAIL||page==AWG2_DETAIL){int d=page==AWG1_DETAIL?1:2;Sample missing{};auto s=select(lan.feed[d],cloud[d],now);auto sup=select(lan.feed[0],cloud[0],now);linkLine(d,103,57,215,now,BG);equipmentLine(326,57,144,s,BG);if(!s)s=&missing;if(!sup)sup=&missing;const char* labels[]={"Inlet (SUP)","Inlet RH","Inlet DP","Outlet air","Outlet RH","Outlet DP","Evaporator","Compressor","Fan speed","Session","Comp. runtime","RSSI","Lifetime comp.","Reservoir","Water today"};int32_t v[]={sup->temp10,sup->rh10,dp10(sup->temp10,sup->rh10),s->outletTemp10,s->outletRh10,dp10(s->outletTemp10,s->outletRh10),s->evap10,s->comp10,s->fanSpeed,hours10(s->sessionSeconds),hours10(s->compressorSeconds),s->rssi,hours10(s->lifetimeCompSeconds),s->reservoirMl,s->waterMl};int div[]={10,10,10,10,10,10,10,10,1,10,10,1,10,1000,1000};const char* units[]={"°C","%","°C","°C","%","°C","°C","°C","","h","h","dBm","h","L","L"};for(int i=0;i<15;i++)compactMetric(16+(i%3)*156,85+(i/3)*34,136,labels[i],v[i],div[i],units[i]);}
 else if(page==POWER){auto s=select(lan.feed[3],cloud[3],now);linkLine(3,12,77,230,now,BG);equipmentLine(247,77,222,s,BG);detailMetric(17,110,134,tr("Battery charge","Carga de batería"),s?s->soc10:INT32_MIN,10,"%");detailMetric(173,110,134,tr("Solar","Solar"),s?s->solarW:INT32_MIN,1,"W");detailMetric(329,110,134,tr("System load","Consumo"),s?s->loadW:INT32_MIN,1,"W");lineValue(12,191,456,tr("Energy totals require PMON telemetry","Totales requieren datos PMON"),MUTED,0,BG);}
 else if(page==SUP_DETAIL){Sample missing{};auto s=select(lan.feed[0],cloud[0],now);linkLine(0,103,57,215,now,BG);equipmentLine(326,57,144,s,BG);lineValue(20,81,440,scheduleName(s),INK,2,PANEL);if(!s)s=&missing;char x[20],z[20];fmtMetric(x,sizeof x,s->desiredAwgs,1,"");fmtMetric(z,sizeof z,s->runningAwgs,1,"");snprintf(b,sizeof b,"Requested: %s Running: %s",x,z);lineValue(20,105,440,b,MUTED,0,PANEL);const char* labels[]={"Plenum air","Plenum RH","Dew point","Earth inlet","Earth 60 ft","Earth 120 ft","Fan duty","Pressure"};int32_t v[]={s->temp10,s->rh10,dp10(s->temp10,s->rh10),s->earthIn10,s->earth60_10,s->earth120_10,s->fanDuty,s->pressurePa};const char* units[]={"°C","%","°C","°C","°C","°C","%","Pa"};for(int i=0;i<8;i++)compactMetric(16+(i%3)*156,130+(i/3)*34,136,labels[i],v[i],i<6?10:1,units[i]);lineValue(328,198,136,"Reset control",MUTED,0,PANEL);lineValue(328,211,136,s->armed<0?"—":s->armed?"Enabled":"Disabled",INK,1,PANEL);snprintf(b,sizeof b,"Remote: %s Watchdog: %s",s->remote<0?"—":s->remote?"ON":"OFF",s->watchdog<0?"—":s->watchdog?"ON":"OFF");lineValue(12,237,456,b,MUTED,0,BG);}
 else if(page==EVENTS){for(unsigned i=0;i<8;i++){if(i<histCount){auto& e=history[(histNext+7-i)%8];char stamp[32];struct tm tm{};if(e.wallTime&&localtime_r(&e.wallTime,&tm))strftime(stamp,sizeof stamp,"%m-%d %H:%M:%S",&tm);else snprintf(stamp,sizeof stamp,"+%lus",(unsigned long)(e.at/1000));snprintf(b,sizeof b,"%s %.48s",stamp,e.text);}else snprintf(b,sizeof b,"—");lineValue(20,82+i*20,440,b,i<histCount?INK:MUTED,0);}}
 else if(page==SYSTEM){const int devices[4]={1,2,0,4};for(int i=0;i<4;i++)systemCard(devices[i],i%2?244:10,i/2?136:50,now);}
 else if(systemDevicePage(page)){int d=systemDevice(page);for(int f=0;f<4;f++)systemField(d,f,22,104+21*f,146,260,now);systemExtra(d,now);}
 else if(page==OTA_MENU){snprintf(b,sizeof b,"%s %s / %u    OTA %s",tr("Installed","Instalado"),VERSION,BUILD,otaState());lineValue(20,100,440,b,INK,0,PANEL);snprintf(b,sizeof b,"%s %lu   HTTP %d",tr("Candidate build","Versión disponible"),(unsigned long)otaPoll.candidateBuild(),otaPoll.lastHttp());lineValue(20,117,440,b,MUTED,0,PANEL);snprintf(b,sizeof b,"%s: %.56s",tr("Last event","Último evento"),lastOtaEvent);lineValue(20,134,440,b,MUTED,0,PANEL);}
 char stamp[40];time_t wall=time(nullptr);struct tm tm{};if(clockOK()&&localtime_r(&wall,&tm))strftime(stamp,sizeof stamp,"%Y-%m-%d %H:%M",&tm);else snprintf(stamp,sizeof stamp,"Time not synced");lineValue(305,302,164,stamp,MUTED,0,BG);lcd.endWrite();}
void requestUpdate();
void touchService(){if(!displayOK||!calibrated)return;int32_t x=0,y=0;bool down=lcd.getTouch(&x,&y);if(down){lastTouch=millis();if(!pressed){pressed=true;if(asleep){asleep=false;brightness();dirty=true;return;}int next=touchPage(page,x,y);if(next!=page){page=next;dirty=true;}else if(page==SYSTEM&&y>=221&&y<255){if(x>=18&&x<124)ui.brightness=ui.brightness>20?ui.brightness-10:10;else if(x>=130&&x<236)ui.brightness=ui.brightness<90?ui.brightness+10:100;else if(x>=242&&x<348)ui.spanish=!ui.spanish;else return;brightness();if(!saveUi())say("UI save failed");dirty=true;}else if(page==OTA_MENU&&x>=18&&x<462&&y>=159&&y<202){if(!installing&&!preparing&&!bootPending&&!requested)event(otaPoll.check()?"OTA_CHECK_REQUESTED":"OTA_CHECK_REJECT");dirty=true;}else if(page==OTA_MENU&&x>=18&&x<462&&y>=209&&y<252){requestUpdate();dirty=true;}}}else pressed=false;if(!asleep&&ui.sleep&&millis()-lastTouch>=uint32_t(ui.sleep)*1000){asleep=true;brightness();}}
void failOta(const char* why){installer.permit(false);installing=false;requested=false;preparing=false;latched=true;pauseMqtt=false;otaPoll.enable(previousPolling);event(why);}
void requestUpdate(){if(!otaReady||!otaStorage||latched||installing||bootPending||requested||preparing||configDirty||!online()||!clockOK()){event("OTA_REJECT interlock");return;}checkBefore=otaPoll.completedChecks();requestAt=millis();requested=otaPoll.check();if(requested)event("OTA_UPDATE_REQUESTED");else event("OTA_CHECK_REJECT");}
void serviceOta(){if(bootPending){if(!displayOK||lcd.width()!=480||lcd.height()!=320||!lastDraw||!otaReady||!otaStorage)return;if(millis()-bootAt<30000)return;auto r=esp_ota_get_running_partition();esp_ota_img_states_t state;if(r&&esp_ota_get_state_partition(r,&state)==ESP_OK&&state==ESP_OTA_IMG_PENDING_VERIFY&&esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK){bootPending=false;failOta("OTA_BOOT_CONFIRM_FAILED");return;}if(!journal(0)){bootPending=false;failOta("OTA_JOURNAL_FAILED");return;}bootPending=false;event("OTA_BOOT_PASS; local display startup passed");return;}
 if(installing){if(!online()||!clockOK())installer.permit(false);if(installer.state()==suelo::OtaInstaller::FAILED){failOta("OTA_FAILED; local acknowledgement required");return;}if(installer.state()==suelo::OtaInstaller::VERIFIED){if(!online()||!installer.allowed()||!installer.activate()){failOta("OTA_ACTIVATION_FAILED");return;}event("OTA_VERIFY_PASS; OTA_RESTART");Serial.flush();ESP.restart();}return;}
 if(preparing){if(!online()||!clockOK()||millis()-prepareAt>=20000){preparing=false;pauseMqtt=false;otaPoll.enable(previousPolling);event("OTA_PREPARE_CANCELLED");return;}if(mqttTask&&!mqttPaused.load())return;if(largest()<48000){failOta("OTA_REJECT low contiguous heap; acknowledge locally");return;}if(!journal(candidateImage.build)){failOta("OTA_JOURNAL_FAILED");return;}preparing=false;installing=true;installer.permit(true);if(!installer.start(candidateImage,BUILD)){failOta("OTA_START_FAILED");return;}event("OTA_DOWNLOAD_BEGIN HMI1");return;}
 if(!otaReady||!otaStorage||latched||configDirty)return;suelo::OtaManifest m;bool candidate=false;if(requested){if(millis()-requestAt>90000){requested=false;event("OTA_CHECK_TIMEOUT");return;}if(otaPoll.completedChecks()==checkBefore||otaPoll.stateCode()==1)return;requested=false;if(!otaPoll.newer(m)){event(otaPoll.stateCode()==5?"OTA_CHECK_FAILED":"OTA_NO_NEWER_BUILD");return;}candidate=true;}else if(otaAuto&&otaPoll.enabled()&&millis()-lastAuto>=5000){lastAuto=millis();candidate=otaPoll.newer(m);}if(!candidate)return;if(strcmp(m.target,"HMI1")||m.build<=BUILD||!online()||!clockOK()||!displayOK||installer.state()!=suelo::OtaInstaller::IDLE){event("OTA_REJECT candidate or interlock");return;}
 candidateImage=m;prepareAt=millis();preparing=true;previousPolling=otaPoll.enabled();otaPoll.enable(false);pauseMqtt=true;event("OTA_PREPARING; pause MQTT for download");}

void help(){say("help | version | diag | status | memory | wifi ssid VALUE | wifi password VALUE | mqtt host VALUE | mqtt user VALUE | mqtt password VALUE");say("config save | reboot | mqtt on/off | ota status/check/update/on/off/auto on/auto off/acknowledge | brightness 10-100 | sleep 0-3600 | language en/es | rotation 1/3 | rotation status");say("lan SUP1/AWG1/AWG2/PMON IP KEY | lan clear DEVICE | touch cal | touch status; no equipment commands");}
int deviceIndex(String s){s.toUpperCase();for(int i=0;i<DEVICES;i++)if(s==names[i])return i;return -1;}
bool setField(char* dst,size_t n,const String& v){if(v.length()>=n)return false;memset(dst,0,n);memcpy(dst,v.c_str(),v.length());return true;}
bool parseUInt(const String& s,uint32_t max,uint32_t& v){return u32(s.c_str(),v)&&v<=max;}
void command(String s){s.trim();if(s=="help"){help();return;}if(s=="version"){say("READ_ONLY");return;}if(s=="diag"||s=="status"){diag();return;}if(s=="memory"){memory();return;}if(s=="ota status"){otaStatus();return;}if(s=="ota check"){say(!installing&&!preparing&&!bootPending&&otaPoll.check()?"OTA_CHECK_REQUESTED":"OTA_UNAVAILABLE");return;}if(s=="ota update"){requestUpdate();return;}if(installing||bootPending||requested||preparing||pauseMqtt.load()){say("BUSY OTA");return;}
 if(s=="mqtt on"||s=="mqtt off"){bool on=s.endsWith("on");Preferences p;bool ok=p.begin("hmi1cfg",false);if(ok){ok=p.putBool("mqtt_on",on)==1;p.end();}if(ok)mqttEnabled=on;say(ok?(on?"MQTT enabled; saved":"MQTT disabled; saved"):"MQTT setting save failed");dirty=true;return;}
 if(s=="ota auto on"||s=="ota auto off"){say(saveAuto(s.endsWith("on"))?"OTA auto saved":"OTA save failed");return;}if(s=="ota on"||s=="ota off"){otaPoll.enable(s.endsWith("on"));say("OTA polling changed for this boot");return;}if(s=="ota acknowledge"){if(journal(0)){installer.clear();latched=false;otaPoll.enable(true);say("OTA failure acknowledged");}return;}
 if(s.startsWith("wifi ssid ")){configDirty|=net.stageSSID(s.substring(10).c_str());say("WiFi SSID staging requested; config save then reboot");return;}if(s.startsWith("wifi password ")){configDirty|=net.stagePassword(s.substring(14).c_str());say("WiFi password staging requested; config save then reboot");return;}
 if(s.startsWith("mqtt host ")||s.startsWith("mqtt user ")||s.startsWith("mqtt password ")){bool ok=s.startsWith("mqtt host ")?setField(staged.host,sizeof staged.host,s.substring(10)):s.startsWith("mqtt user ")?setField(staged.user,sizeof staged.user,s.substring(10)):setField(staged.password,sizeof staged.password,s.substring(14));if(ok)configDirty=true;say(ok?"MQTT staged; config save then reboot":"MQTT value too long");return;}
 if(s=="config save"){bool w=net.saveCredentials(),b=saveBroker();say(w&&b?"CONFIG saved; reboot required":b?"BROKER saved; WiFi not saved (check SSID)":"CONFIG save failed or partial");return;}if(s=="reboot"){Serial.flush();ESP.restart();return;}
 if(s=="rotation status"){Serial.printf("ROTATION=%u touch_cal=%d\n",unsigned(rotation),calibrated);return;}
 if(s.startsWith("rotation ")){if(s!="rotation 1"&&s!="rotation 3"){say("INVALID rotation; use 1 or 3");return;}uint8_t r=s.endsWith("1")?1:3;Preferences p;bool ok=p.begin("hmi1cfg",false);if(ok){ok=p.putUChar("rotation",r)==1;p.end();}if(!ok){say("ROTATION save failed");return;}say("ROTATION saved; reboot to apply, touch cal if required");return;}
 if(s.startsWith("brightness ")||s.startsWith("sleep ")){bool bright=s.startsWith("brightness ");uint32_t n;if(!parseUInt(s.substring(bright?11:6),bright?100:3600,n)||(bright&&n<10)){say("INVALID setting");return;}if(bright)ui.brightness=n;else ui.sleep=n;asleep=false;lastTouch=millis();brightness();dirty=true;say(saveUi()?"UI saved":"UI RAM only");return;}if(s=="language en"||s=="language es"){ui.spanish=s.endsWith("es");dirty=true;say(saveUi()?"UI saved":"UI RAM only");return;}
 if(s.startsWith("lan clear ")){say(lan.clear(deviceIndex(s.substring(10)))?"LAN peer cleared":"LAN clear rejected");return;}if(s.startsWith("lan ")){char id[12],ip[40],key[65],extra;bool ok=sscanf(s.c_str(),"lan %11s %39s %64s %c",id,ip,key,&extra)==3&&lan.configure(deviceIndex(String(id)),ip,key);say(ok?"LAN peer saved; key hidden":"LAN configuration rejected");return;}
 if(s=="touch status"){say(calibrated?"TOUCH calibrated":"TOUCH not calibrated");return;}if(s=="touch cal"&&displayOK){asleep=false;brightness();lcd.fillScreen(TFT_BLACK);lcd.calibrateTouch(cal,TFT_WHITE,TFT_BLACK,18);lcd.setTouchCalibrate(cal);calibrated=true;Preferences p;bool ok=p.begin("hmi1hw",false);if(ok){ok=p.putBytes(touchCalKey(),cal,sizeof cal)==sizeof cal;p.end();}say(ok?"TOUCH calibration saved":"TOUCH calibration RAM only");dirty=true;lastTouch=millis();return;}say("UNKNOWN command; HMI1 read only");}
void serviceSerial(){for(int i=0;i<128&&Serial.available();i++){char c=Serial.read();if(c=='\r')continue;if(c=='\n'){if(!lineOverflow&&lineLen){serialLine[lineLen]=0;command(String(serialLine));}else if(lineOverflow)say("LINE overflow");lineLen=0;lineOverflow=false;memset(serialLine,0,sizeof serialLine);}else if(lineLen<sizeof serialLine-1&&!lineOverflow)serialLine[lineLen++]=c;else lineOverflow=true;}}
void setup(){Serial.begin(115200);bootAt=lastTouch=millis();for(int p:{LCD_CS,TP_CS,SD_CS,EXT_CS,LED_R,LED_G,LED_B,AUDIO_EN}){digitalWrite(p,HIGH);pinMode(p,OUTPUT);digitalWrite(p,HIGH);}pinMode(TP_IRQ,INPUT);loadConfig();lan.load();restoreOta();displayOK=lcd.init();if(displayOK){lcd.setColorDepth(16);lcd.setRotation(rotation);brightness();Preferences p;if(p.begin("hmi1hw",true)){calibrated=p.getBytesLength(touchCalKey())==sizeof cal&&p.getBytes(touchCalKey(),cal,sizeof cal)==sizeof cal;p.end();}if(calibrated){bool any=false;for(auto v:cal)any|=v!=0;calibrated=any;}if(calibrated)lcd.setTouchCalibrate(cal);}
 netOK=net.begin("HMI1");setenv("TZ","PST8PDT,M3.2.0/2,M11.1.0/2",1);tzset();bool qOK=true;for(auto& q:inbox){q=xQueueCreate(1,sizeof(HmiRxMessage));qOK&=q!=nullptr;}events=xQueueCreate(8,sizeof(Event));commands=xQueueCreate(4,sizeof(uint8_t));tx=xQueueCreate(12,sizeof(Tx));qOK&=events&&commands&&tx;bool transport=suelo::HttpsTransport::begin();otaReady=netOK&&transport&&otaPoll.begin("HMI1",VERSION,BUILD,online,clockOK)&&installer.begin();if(qOK&&transport&&netOK&&xTaskCreatePinnedToCore(mqttWorker,"hmi-mqtt",8192,nullptr,1,&mqttTask,0)!=pdPASS)mqttTask=nullptr;event("BOOT HMI1 read only");if(!mqttTask)say("MQTT worker unavailable");if(!displayOK)say("DISPLAY init failed");if(!calibrated)say("TOUCH calibration required: touch cal");diag();help();}
void loop(){serviceSerial();if(events&&commands&&tx&&mqttTask){drain();uint8_t c;for(int i=0;i<2&&xQueueReceive(commands,&c,0)==pdPASS;i++){if(c==1)diag();if(c==2)requestUpdate();if(c==3)otaStatus();if(c==4&&!installing&&!preparing&&!bootPending)otaPoll.check();}}lan.service(millis());observeDevices();serviceOta();touchService();render();if(mqttOnline.load()&&millis()-lastStatus>=15000){lastStatus=millis();char b[200];snprintf(b,sizeof b,"read_only=1 uptime_s=%lu heap=%u display=%d touch_cal=%d ota=%s last_ota=%.63s",(unsigned long)(millis()/1000),ESP.getFreeHeap(),displayOK,calibrated,otaState(),lastOtaEvent);txText(0,b);}delay(4);}
