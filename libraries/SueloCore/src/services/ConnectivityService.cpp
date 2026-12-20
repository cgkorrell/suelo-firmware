#include "ConnectivityService.h"
#include <WiFi.h>
#include <Preferences.h>
#include <esp_sntp.h>
#include <atomic>
#include <cstring>
#if __has_include("../config/PrivateConfig.h")
#include "../config/PrivateConfig.h"
#else
namespace PrivateConfig { constexpr char WIFI_SSID[]=""; constexpr char WIFI_PASSWORD[]=""; }
#endif

namespace {
constexpr uint32_t RECONNECT=1, SYNC=2;
struct WifiRecord {uint32_t magic; char ssid[33]; char password[65];};
constexpr uint32_t WIFI_MAGIC=0x57494601;
bool validWifi(const WifiRecord& r){return r.magic==WIFI_MAGIC&&memchr(r.ssid,0,sizeof r.ssid)&&memchr(r.password,0,sizeof r.password)&&r.ssid[0]!=0;}

constexpr time_t MIN_VALID_UTC=1704067200; // 2024-01-01; reject unset RTC.
std::atomic<bool> ntpSeen{false};
std::atomic<uint32_t> lastSyncMs{0};
void onTimeSync(struct timeval*) { lastSyncMs.store(millis()); ntpSeen.store(true); }
}
namespace suelo {
bool ConnectivityService::begin(const char* device){
  if(snapshots) return true;
  if(!device || strlen(device)>=sizeof(deviceId)) return false;
  strcpy(deviceId,device);
  if(strlen(device)>10)return false;
  snprintf(ns,sizeof ns,"wifi_%s",device);
  Preferences p;WifiRecord rec{};
  if(p.begin(ns,true)){
    fromNvs=p.getBytesLength("net")==sizeof rec&&p.getBytes("net",&rec,sizeof rec)==sizeof rec&&validWifi(rec);
    p.end();
  }
  if(fromNvs){strcpy(ssid,rec.ssid);strcpy(password,rec.password);}
  else if(strlen(PrivateConfig::WIFI_SSID)<sizeof ssid&&strlen(PrivateConfig::WIFI_PASSWORD)<sizeof password){strcpy(ssid,PrivateConfig::WIFI_SSID);strcpy(password,PrivateConfig::WIFI_PASSWORD);}

  snapshots=xQueueCreate(1,sizeof(Snapshot));
  if(!snapshots) return false;
  Snapshot initial{};initial.configured=ssid[0]!=0;initial.status=-1;
  xQueueOverwrite(snapshots,&initial);
  if(!initial.configured) return true; // no radio in default CI builds
  if(xTaskCreatePinnedToCore(entry,"suelo-net",6144,this,1,&worker,0)!=pdPASS){
    worker=nullptr;vQueueDelete(snapshots);snapshots=nullptr;return false;
  }
  return true;
}
void ConnectivityService::entry(void* arg){static_cast<ConnectivityService*>(arg)->run();}
void ConnectivityService::run(){
  WiFi.persistent(false); WiFi.setHostname(deviceId); WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false); // single owner of retry schedule
  sntp_set_time_sync_notification_cb(onTimeSync);
  Snapshot s{};s.configured=true;bool wasConnected=false;
  uint32_t nextAttempt=millis();
  for(;;){
    uint32_t flags=0;
    xTaskNotifyWait(0,UINT32_MAX,&flags,pdMS_TO_TICKS(250));
    uint32_t now=millis();
    if(flags&RECONNECT){WiFi.disconnect(false,false);nextAttempt=now;}
    bool connected=WiFi.status()==WL_CONNECTED;
    if(!connected && int32_t(now-nextAttempt)>=0){
      WiFi.begin(ssid,password);
      ++s.attempts;nextAttempt=now+30000;
    }
    connected=WiFi.status()==WL_CONNECTED;
    if(connected && (!wasConnected || (flags&SYNC)))
      configTime(0,0,"pool.ntp.org","time.nist.gov");
    if(wasConnected&&!connected){++s.disconnects;nextAttempt=now;}
    wasConnected=connected;
    s.connected=connected;s.status=int(WiFi.status());s.rssi=connected?WiFi.RSSI():0;
    if(connected){auto ip=WiFi.localIP();snprintf(s.ip,sizeof(s.ip),"%u.%u.%u.%u",unsigned(ip[0]),unsigned(ip[1]),unsigned(ip[2]),unsigned(ip[3]));}else s.ip[0]=0;
    s.ntpSeen=ntpSeen.load();s.lastSyncMs=lastSyncMs.load();s.clockValid=time(nullptr)>=MIN_VALID_UTC;
    xQueueOverwrite(snapshots,&s);
  }
}
ConnectivityService::Snapshot ConnectivityService::get(){Snapshot s{};s.status=-1;if(snapshots)xQueuePeek(snapshots,&s,0);return s;}
bool ConnectivityService::reconnect(){return worker&&xTaskNotify(worker,RECONNECT,eSetBits)==pdPASS;}
bool ConnectivityService::sync(){return worker&&get().connected&&xTaskNotify(worker,SYNC,eSetBits)==pdPASS;}
bool ConnectivityService::utc(char* out,size_t length){
  if(!out||!length)return false;
  out[0]=0;time_t now=time(nullptr);struct tm tm{};
  if(now<MIN_VALID_UTC||!gmtime_r(&now,&tm))return false;
  return strftime(out,length,"%Y-%m-%dT%H:%M:%SZ",&tm)!=0;
}
bool ConnectivityService::stageSSID(const char* v){if(!v||!v[0]||strlen(v)>=sizeof stagedSSID)return false;strcpy(stagedSSID,v);stagedSsidSet=true;return true;}
bool ConnectivityService::stagePassword(const char* v){if(!v||strlen(v)>=sizeof stagedPassword)return false;strcpy(stagedPassword,v);stagedPasswordSet=true;return true;}
bool ConnectivityService::saveCredentials(){
  WifiRecord r{};r.magic=WIFI_MAGIC;
  strcpy(r.ssid,stagedSsidSet?stagedSSID:ssid);strcpy(r.password,stagedPasswordSet?stagedPassword:password);
  if(!ns[0]||!validWifi(r))return false;
  Preferences p;if(!p.begin(ns,false))return false;
  bool ok=p.putBytes("net",&r,sizeof r)==sizeof r;p.end();
  if(ok){pendingReboot=true;memset(stagedPassword,0,sizeof stagedPassword);memset(stagedSSID,0,sizeof stagedSSID);stagedSsidSet=stagedPasswordSet=false;}return ok;
}
bool ConnectivityService::clearCredentials(){
  Preferences p;if(!ns[0]||!p.begin(ns,false))return false;
  bool ok=!p.isKey("net")||p.remove("net");p.end();
  if(ok){pendingReboot=true;memset(stagedPassword,0,sizeof stagedPassword);memset(stagedSSID,0,sizeof stagedSSID);stagedSsidSet=stagedPasswordSet=false;}return ok;
}
void ConnectivityService::printWifi(Print& out){auto s=get();out.printf("WIFI configured=%d worker=%d connected=%d status=%d IP=%s RSSI=%d attempts=%lu disconnects=%lu\n",s.configured,worker!=nullptr,s.connected,s.status,s.connected?s.ip:"UNAVAILABLE",s.rssi,(unsigned long)s.attempts,(unsigned long)s.disconnects);out.printf("WIFI source=%s pending_reboot=%d\n",fromNvs?"NVS":s.configured?"BUILD":"NONE",pendingReboot);}
void ConnectivityService::printTime(Print& out){auto s=get();char stamp[25];bool valid=utc(stamp,sizeof(stamp));out.printf("TIME UTC=%s clock_valid=%d ntp_seen=%d sync_age_ms=",valid?stamp:"UNSYNCED",valid,s.ntpSeen);if(s.ntpSeen)out.printf("%lu\n",(unsigned long)(millis()-s.lastSyncMs));else out.println("UNAVAILABLE");}
}
