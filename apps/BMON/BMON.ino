// SUELO BMON — two independently wired EP48100 read-only channels.
// Classic ESP32 DevKit; USB 115200, RS485 auto-direction 3.3 V, 9600 8N1.
// UART1 RX26 TX25, UART2 RX16 TX17. No battery writes, SD or Sheets.
#include <Arduino.h>
#include <HardwareSerial.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <atomic>
#include <esp_random.h>
#include <esp_ota_ops.h>
#include <SueloCore.h> // Arduino library discovery
#include <services/ConnectivityService.h>
#include <services/AwgMqttService.h>
#include <services/LanTelemetryProtocol.h>
#include <services/HttpsTransport.h>
#include <services/GithubRoots.h>
#include <services/OtaInstaller.h>
#include <services/OtaManifest.h>
#include <config/OTAConfig.h>
#include <drivers/EP48100Monitor.h>
#include "BmonVersion.h"

static const char BROKER_CA[] = R"PEM(
-----BEGIN CERTIFICATE-----
MIIDjjCCAnagAwIBAgIQAzrx5qcRqaC7KGSxHQn65TANBgkqhkiG9w0BAQsFADBh
MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3
d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBH
MjAeFw0xMzA4MDExMjAwMDBaFw0zODAxMTUxMjAwMDBaMGExCzAJBgNVBAYTAlVT
MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j
b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IEcyMIIBIjANBgkqhkiG
9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuzfNNNx7a8myaJCtSnX/RrohCgiN9RlUyfuI
2/Ou8jqJkTx65qsGGmvPrC3oXgkkRLpimn7Wo6h+4FR1IAWsULecYxpsMNzaHxmx
1x7e/dfgy5SDN67sH0NO3Xss0r0upS/kqbitOtSZpLYl6ZtrAGCSYP9PIUkY92eQ
q2EGnI/yuum06ZIya7XzV+hdG82MHauVBJVJ8zUtluNJbd134/tJS7SsVQepj5Wz
tCO7TG1F8PapspUwtP1MVYwnSlcUfIKdzXOS0xZKBgyMUNGPHgm+F6HmIcr9g+UQ
vIOlCsRnKPZzFBQ9RnbDhxSJITRNrw9FDKZJobq7nMWxM4MphQIDAQABo0IwQDAP
BgNVHRMBAf8EBTADAQH/MA4GA1UdDwEB/wQEAwIBhjAdBgNVHQ4EFgQUTiJUIBiV
5uNu5g/6+rkS7QYXjzkwDQYJKoZIhvcNAQELBQADggEBAGBnKJRvDkhj6zHd6mcY
1Yl9PMWLSn/pvtsrF9+wX3N3KjITOYFnQoQj8kVnNeyIv/iPsGEMNKSuIEyExtv4
NeF22d+mQrvHRAiGfzZ0JFrabA0UWTW98kndth/Jsw1HKj2ZL7tcu7XUIOGZX1NG
Fdtom/DzMNU+MeKNhJ7jitralj41E6Vf8PlwUHBHQRFXGU7Aj64GxJUTFy8bJZ91
8rGOmaFvE7FBcf6IKshPECBV1/MUReXgRPTqh5Uykw7+U0b6LJ3/iyK5S9kJRaTe
pLiaWN0bfVKfjllDiIGknibVb63dDcY3fe0Dkhvld1927jyNxF1WW6LZZm6zNTfl
MrY=
-----END CERTIFICATE-----
)PEM";


using namespace suelo;
static HardwareSerial uart1(1),uart2(2);
static ep48100::Monitor batt1(uart1,1,true),batt2(uart2,2,true);
static ep48100::Monitor* const batteries[]={&batt1,&batt2};
static ConnectivityService net;
static AwgMqttService mqtt;
static OtaInstaller installer;
static WiFiUDP udp;
static constexpr uint16_t LAN_PORT=42300;
static constexpr uint32_t FRESH_MS=15000;
static bool netReady=false,otaReady=false,otaBusy=false,otaInstall=false;
static std::atomic<bool> otaDone{false};
static std::atomic<int> otaHttp{0};
static std::atomic<unsigned> otaState{0};
static std::atomic<uint32_t> otaCandidate{0};
static uint32_t lastPublish=0,rebootAt=0,lastBind=0;
static bool rebootPending=false,lanBound=false,bindTried=false;
struct LanPeer { uint8_t ip[4]{}; uint8_t key[32]{}; };
static LanPeer peers[2];
static uint32_t lanAccepted=0,lanRejected=0;
static const char* peerName(unsigned i){return i?"sup":"pmon";}
static const char* addressKey(unsigned i){return i?"addr2":"addr1";}
static void reply(const char* s,bool diag=false){Serial.println(s);mqtt.reply(s,diag);}
class ReplyPrint:public Print {
  char buf[360]{}; size_t n=0;
public:
  using Print::write;
  size_t write(uint8_t c) override {
    if(c=='\r')return 1;
    if(c=='\n'||n==sizeof(buf)-1){if(n){buf[n]=0;reply(buf);n=0;}if(c=='\n')return 1;}
    buf[n++]=char(c);return 1;
  }
};
static void loadConfig(){
  Preferences p;
  if(!p.begin("bmon",true))return;
  for(unsigned i=0;i<2;i++){
    uint8_t a=p.getUChar(addressKey(i),i+1);
    if(a>=1&&a<=15)batteries[i]->selectAddress(a);
    if(p.getBytesLength(peerName(i))==sizeof(LanPeer))
      p.getBytes(peerName(i),&peers[i],sizeof(LanPeer));
  }
  p.end();
}
static bool saveAddress(unsigned i,uint8_t a){
  auto& b=*batteries[i];const uint8_t old=b.selectedAddress();
  if(!b.selectAddress(a))return false;
  Preferences p;bool ok=p.begin("bmon",false);
  if(ok){ok=p.putUChar(addressKey(i),a)==1;p.end();}
  if(!ok)b.selectAddress(old);
  return ok;
}
static bool configureLan(unsigned i,const char* ip,const char* key){
  IPAddress a;LanPeer peer{};
  if(!a.fromString(ip)||!a[0]||a[0]>=224||!lanproto::decodeKey(key,peer.key))return false;
  for(unsigned j=0;j<4;j++)peer.ip[j]=a[j];
  if(peers[1-i].ip[0]&&memcmp(peer.ip,peers[1-i].ip,4)==0)return false;
  Preferences p;bool ok=p.begin("bmon",false);
  if(ok){ok=p.putBytes(peerName(i),&peer,sizeof peer)==sizeof peer;p.end();}
  if(ok)peers[i]=peer;
  memset(&peer,0,sizeof peer);return ok;
}
static bool usable(const ep48100::Telemetry& t,uint32_t now){
  return t.analogFresh(now,FRESH_MS)&&t.analog.valid&&t.analog.cellCount==16;
}
static void packText(char* out,size_t cap,unsigned i,uint32_t now){
  auto& m=*batteries[i];const auto& t=m.telemetry();const auto& a=t.analog;
  if(!usable(t,now)){
    snprintf(out,cap,"BMS%u addr=%u %s SOC=N/A errors=%lu",i+1,m.selectedAddress(),ep48100::linkText(t.linkState(now)),(unsigned long)t.errors);return;
  }
  char soc[20]="N/A";if(a.fullCentiAh)snprintf(soc,sizeof soc,"%.2f",a.socPct());
  snprintf(out,cap,"BMS%u addr=%u %s V=%.3f A=%+.2f W=%+.1f SOC=%s remaining_Ah=%.2f full_Ah=%.2f cell_delta_mV=%u age_ms=%lu",i+1,m.selectedAddress(),ep48100::linkText(t.linkState(now)),a.voltageV(),a.currentA(),a.powerW(),soc,a.remainingAh(),a.fullAh(),a.imbalanceMv(),(unsigned long)(now-t.analogAtMs));
}
static void makeStatus(char* out,size_t cap){
  uint32_t now=millis();char one[220],two[220];packText(one,sizeof one,0,now);packText(two,sizeof two,1,now);
  snprintf(out,cap,"DEVICE=BMON VERSION=%s BUILD=%lu uptime_s=%lu IP=%s\n%s\n%s",VERSION,(unsigned long)BUILD,(unsigned long)(now/1000),WiFi.localIP().toString().c_str(),one,two);
}
static void bmsDetail(unsigned i,bool raw){
  auto& m=*batteries[i];const auto& t=m.telemetry();const auto& a=t.analog;uint32_t now=millis();
  char out[360];packText(out,sizeof out,i,now);reply(out,true);
  snprintf(out,sizeof out,"BMS%u scan=%s checked=0x%04x found=0x%04x analog_ok=%lu status_ok=%lu errors=%lu consecutive=%lu last=%s timeout=%d",i+1,m.scanning()?"RUNNING":"DONE",unsigned(m.scanChecked()),unsigned(m.scanFound()),(unsigned long)t.okAnalog,(unsigned long)t.okStatus,(unsigned long)t.errors,(unsigned long)t.consecutiveErrors,ep48100::errorText(t.lastError),t.lastTimedOut);reply(out,true);
  if(!raw)return;
  if(usable(t,now)){
    size_t n=snprintf(out,sizeof out,"BMS%u cells_mV:",i+1);
    for(unsigned j=0;j<a.cellCount&&n<sizeof out-12;j++)n+=snprintf(out+n,sizeof out-n," %u",a.cellMillivolts[j]);
    reply(out,true);n=snprintf(out,sizeof out,"BMS%u temps_C:",i+1);
    for(unsigned j=0;j<a.temperatureCount&&n<sizeof out-20;j++)n+=snprintf(out+n,sizeof out-n," %.1f",a.temperatureC[j]);
    reply(out,true);
  }
  if(t.statusFresh(now)&&t.status.valid){
    char hex[2*ep48100::MAX_PAYLOAD+1];lanproto::encode(t.status.raw,t.status.rawLength,hex);
    // Current validated status payload is 39 bytes; no inferred protection bits.
    snprintf(out,sizeof out,"BMS%u raw_status=%.240s charging_activity=%d alarm_decode=UNVERIFIED age_ms=%lu",i+1,hex,t.status.chargingActivity,(unsigned long)(now-t.statusAtMs));reply(out,true);
  }
}
static bool appendPack(char* body,size_t cap,unsigned i,uint32_t now){
  auto& m=*batteries[i];const auto& t=m.telemetry();const auto& a=t.analog;
  size_t n=strlen(body);if(n>=cap)return false;
  bool ok=usable(t,now);unsigned p=i+1;uint32_t age=t.everAnalog?now-t.analogAtMs:UINT32_MAX;
  int k=snprintf(body+n,cap-n," b%u_addr=%u b%u_valid=%d b%u_age_ms=%lu",p,m.selectedAddress(),p,ok,p,(unsigned long)age);
  if(k<0||size_t(k)>=cap-n)return false;n+=k;
  if(!ok)return true;
  k=snprintf(body+n,cap-n," b%u_mv=%u b%u_ca=%d b%u_remaining_cah=%u b%u_full_cah=%u b%u_cells=%u b%u_delta_mv=%u b%u_cycles=%u",p,a.packMillivolts,p,a.currentCentiamps,p,a.remainingCentiAh,p,a.fullCentiAh,p,a.cellCount,p,a.imbalanceMv(),p,a.cycles);
  return k>=0&&size_t(k)<cap-n;
}
static void serviceLan(uint32_t now){
  if(WiFi.status()!=WL_CONNECTED){if(lanBound)udp.stop();lanBound=false;bindTried=false;return;}
  if(!lanBound){if(bindTried&&now-lastBind<5000)return;bindTried=true;lastBind=now;lanBound=udp.begin(LAN_PORT)!=0;if(!lanBound)return;}
  int n=udp.parsePacket();if(n<=0)return;
  IPAddress source=udp.remoteIP();uint16_t port=udp.remotePort();
  char packet[96],nonce[33];int r=udp.read((uint8_t*)packet,sizeof packet);
  int peer=-1;for(unsigned i=0;i<2;i++)if(peers[i].ip[0]&&source==IPAddress(peers[i].ip[0],peers[i].ip[1],peers[i].ip[2],peers[i].ip[3]))peer=i;
  if(peer<0||r!=n||!lanproto::challenge(packet,size_t(r),"BMON1","BMON",nonce)){lanRejected++;return;}
  char body[550],signedPacket[620];snprintf(body,sizeof body,"BMON1 R BMON %s version=%s build=%lu uptime_s=%lu",nonce,VERSION,(unsigned long)BUILD,(unsigned long)(now/1000));
  if(!appendPack(body,sizeof body,0,now)||!appendPack(body,sizeof body,1,now)||!lanproto::sign(peers[peer].key,body,signedPacket,sizeof signedPacket)){lanRejected++;return;}
  size_t len=strlen(signedPacket);
  if(udp.beginPacket(source,port)&&udp.write((const uint8_t*)signedPacket,len)==len&&udp.endPacket())lanAccepted++;
}
static void otaStatus(){
  char out[220];snprintf(out,sizeof out,"OTA ready=%d state=%u candidate=%lu http=%d installer=%d bytes=%lu error=%d worker=%d",otaReady,otaState.load(),(unsigned long)otaCandidate.load(),otaHttp.load(),int(installer.state()),(unsigned long)installer.bytesWritten(),installer.lastError(),otaBusy);reply(out);
}
static void otaWorker(void*){
  OtaManifest manifest{};bool lease=false,valid=false;int code=-1;uint32_t start=millis();
  while(net.connected()&&uint32_t(millis()-start)<30000){
    if(HttpsTransport::tryAcquire()){lease=true;break;}
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  if(lease){
    char url[224];snprintf(url,sizeof url,"%sBMON/manifest.txt?nocache=%08lx",OTAConfig::BASE_URL,(unsigned long)esp_random());
    {String body,location;code=HttpsTransport::request(url,nullptr,body,location,GITHUB_ROOTS,1024);
    const auto* next=esp_ota_get_next_update_partition(nullptr);
    valid=code==200&&next&&parseOtaManifest(body.c_str(),body.length(),"BMON",next->size,manifest);}
    HttpsTransport::release();
  }
  otaHttp.store(code);otaCandidate.store(valid?manifest.build:0);
  otaState.store(!valid?5:manifest.build>BUILD?3:manifest.build==BUILD?2:4);
  if(valid&&manifest.build>BUILD&&otaInstall)installer.installOnce(manifest,BUILD);
  otaDone.store(true);vTaskDelete(nullptr);
}
static bool requestOta(bool install){
  if(otaBusy||!otaReady||!net.connected()||!net.clockSynced())return false;
  otaBusy=true;otaInstall=install;otaDone.store(false);otaState.store(1);otaCandidate.store(0);otaHttp.store(0);
  installer.clear();installer.permit(install);
  if(xTaskCreatePinnedToCore(otaWorker,"bmon-ota",8192,nullptr,tskIDLE_PRIORITY,nullptr,0)!=pdPASS){
    installer.permit(false);otaBusy=false;otaState.store(5);return false;
  }
  return true;
}
static bool command(const char* s,bool usb){
  if(!strcmp(s,"help")){reply("status | diag | version | bms status | bms scan [1|2] | bms address PORT ADDR | bms raw PORT | lan status | lan configure pmon|sup IP KEY | wifi status | mqtt status | ota status/check/update | reboot");if(usb)Serial.println("USB only: wifi ssid VALUE | wifi password VALUE | wifi save | mqtt configure USER PASSWORD");return true;}
  if(!strcmp(s,"status")||!strcmp(s,"version")){char out[600];makeStatus(out,sizeof out);Serial.println(out);if(strlen(out)<384)mqtt.reply(out,false);else{char head[100];snprintf(head,sizeof head,"DEVICE=BMON VERSION=%s BUILD=%lu",VERSION,(unsigned long)BUILD);mqtt.reply(head,false);for(unsigned i=0;i<2;i++){char p[220];packText(p,sizeof p,i,millis());mqtt.reply(p,false);}}return true;}
  if(!strcmp(s,"diag")||!strcmp(s,"bms status")){
    char out[200];snprintf(out,sizeof out,"DEVICE=BMON VERSION=%s BUILD=%lu uptime_s=%lu heap=%lu min_heap=%lu",VERSION,(unsigned long)BUILD,(unsigned long)(millis()/1000),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap());reply(out,true);
    bmsDetail(0,false);bmsDetail(1,false);return true;
  }
  if(!strcmp(s,"bms scan")||!strcmp(s,"bms scan 1")||!strcmp(s,"bms scan 2")){
    bool a=false,b=false;if(strcmp(s,"bms scan 2"))a=batt1.requestScan();if(strcmp(s,"bms scan 1"))b=batt2.requestScan();
    reply(a||b?"Scan started; bms status shows checked/found masks":"Scan already running");return a||b;
  }
  unsigned p=0,a=0;char extra;
  if(sscanf(s,"bms address %u %u %c",&p,&a,&extra)==2&&p>=1&&p<=2&&a>=1&&a<=15){
    bool ok=saveAddress(p-1,uint8_t(a));reply(ok?"Address saved":"Address rejected: wait for scan/transaction to finish; retry");return ok;
  }
  if(sscanf(s,"bms raw %u %c",&p,&extra)==1&&p>=1&&p<=2){bmsDetail(p-1,true);return true;}
  if(!strcmp(s,"lan status")){
    char out[200];snprintf(out,sizeof out,"LAN port=%u bound=%d accepted=%lu rejected=%lu",LAN_PORT,lanBound,(unsigned long)lanAccepted,(unsigned long)lanRejected);reply(out);
    for(unsigned i=0;i<2;i++){auto& q=peers[i];snprintf(out,sizeof out,"LAN peer=%s configured=%d IP=%u.%u.%u.%u",peerName(i),q.ip[0]!=0,q.ip[0],q.ip[1],q.ip[2],q.ip[3]);reply(out);}return true;
  }
  if(!strncmp(s,"lan configure ",14)){
    char peer[8]{},ip[16]{},key[65]{};bool ok=sscanf(s+14,"%7s %15s %64s %c",peer,ip,key,&extra)==3&&(!strcmp(peer,"pmon")||!strcmp(peer,"sup"))&&configureLan(!strcmp(peer,"sup"),ip,key);memset(key,0,sizeof key);reply(ok?"LAN peer saved":"LAN configuration rejected");return ok;
  }
  if(!strcmp(s,"wifi status")){ReplyPrint out;net.printWifi(out);return true;}
  if(!strcmp(s,"mqtt status")){ReplyPrint out;mqtt.status(out);return true;}
  if(!strcmp(s,"ota status")){otaStatus();return true;}
  if(!strcmp(s,"ota check")||!strcmp(s,"ota update")){bool ok=requestOta(!strcmp(s,"ota update"));reply(ok?"OTA requested":"OTA rejected: network/time/partition or busy");return ok;}
  if(!strcmp(s,"reboot")&&!otaBusy){reply("Reboot requested");rebootAt=millis();rebootPending=true;return true;}
  if(usb&&!otaBusy){
    bool ok=false;
    if(!strncmp(s,"wifi ssid ",10))ok=net.stageSSID(s+10);
    else if(!strncmp(s,"wifi password ",14))ok=net.stagePassword(s+14);
    else if(!strcmp(s,"wifi save"))ok=net.saveCredentials();
    else if(!strncmp(s,"mqtt configure ",15))ok=AwgMqttService::configure("BMON",s+15);
    else{Serial.println("Unknown or busy command; help");return false;}
    Serial.println(ok?"Configuration accepted; save Wi-Fi and reboot to apply":"Configuration rejected");return ok;
  }
  reply("Unsupported or busy command; help");return false;
}
static void serviceUsb(){
  static char line[320]{};static size_t n=0;static bool overflow=false;
  for(unsigned budget=0;budget<128&&Serial.available();budget++){
    int c=Serial.read();
    if(c=='\r'||c=='\n'){
      if(overflow)Serial.println("Command too long");
      else if(n){line[n]=0;command(line,true);}
      memset(line,0,sizeof line);n=0;overflow=false;
    }else if(c>=32&&c<=126&&!overflow){if(n+1<sizeof line)line[n++]=char(c);else overflow=true;}
  }
}
void setup(){
  Serial.begin(115200);loadConfig();
  uart1.setRxBufferSize(1024);uart2.setRxBufferSize(1024);
  batt1.begin(9600,26,25);batt2.begin(9600,16,17);
  netReady=net.begin("BMON");bool transport=HttpsTransport::begin();
  otaReady=netReady&&transport&&esp_ota_get_next_update_partition(nullptr)!=nullptr;
  if(netReady&&transport&&!mqtt.begin("BMON",VERSION,BUILD,net,BROKER_CA))Serial.println("MQTT initialization failed");
  Serial.println("BMON 0.1.0 / 10001: USB 115200 newline, help; two read-only RS485 channels");
}
void loop(){
  batt1.update();batt2.update();serviceUsb();
  uint32_t now=millis();serviceLan(now);
  if(!lastPublish||now-lastPublish>=1000){lastPublish=now;AwgMqttService::Snapshot snap{};snap.at=now;snap.valid=true;makeStatus(snap.text,sizeof snap.text);mqtt.publish(snap);}
  AwgMqttService::Request req{};
  if(mqtt.take(req,otaBusy||rebootPending)){bool ok=command(req.command,false);memset(req.command,0,sizeof req.command);mqtt.finish(req,ok);}
  if(otaBusy){
    if(!net.connected())installer.permit(false);
    if(otaDone.load()){
      if(otaInstall&&installer.state()==OtaInstaller::VERIFIED&&installer.activate()){Serial.println("OTA verified; rebooting");Serial.flush();ESP.restart();}
      installer.permit(false);otaBusy=false;otaStatus();
    }
  }
  if(rebootPending&&now-rebootAt>=1000){Serial.flush();ESP.restart();}
  delay(2);
}
