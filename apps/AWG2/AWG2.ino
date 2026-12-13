// TEMPORARY BENCH PROBE ONLY. No actuator, sensor, OTA or control code.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <time.h>
#include <cstring>
#include "ProbeBrokerCA.h"

struct WifiRecord { uint32_t magic; char ssid[33]; char password[65]; };
struct MqttRecord { char user[96]; char pass[128]; };
WifiRecord wifi{};
MqttRecord credentials{};
WiFiClientSecure tls;
PubSubClient mqtt(tls);
constexpr char HOST[]="a6961f6a.aka.us-east-1.emqxsl.com";
constexpr char TOPIC[]="suelo/rancho/awg2/test";
bool configured=false, clockStarted=false, tried=false;
uint32_t lastTry=0,lastPublish=0,attempts=0;

template<typename T> bool readRecord(const char* ns,const char* key,T& record){
  Preferences p;
  if(!p.begin(ns,true))return false;
  bool ok=p.getBytesLength(key)==sizeof record && p.getBytes(key,&record,sizeof record)==sizeof record;
  p.end();
  return ok;
}

void setup(){
  Serial.begin(115200);
  Serial.println("AWG2 MQTT PROBE 1 — BENCH ONLY; no equipment control");
  configured=readRecord("wifi_AWG2","net",wifi) &&
    wifi.magic==0x57494601 && wifi.ssid[0] &&
    memchr(wifi.ssid,0,sizeof wifi.ssid) && memchr(wifi.password,0,sizeof wifi.password) &&
    readRecord("awgmqtt_AWG2","credentials",credentials) &&
    credentials.user[0] && credentials.pass[0] &&
    memchr(credentials.user,0,sizeof credentials.user) && memchr(credentials.pass,0,sizeof credentials.pass);
  if(!configured){Serial.println("Saved configuration unavailable; no changes made");return;}
  WiFi.persistent(false);
  WiFi.setHostname("AWG2");
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(wifi.ssid,wifi.password);
  mqtt.setServer(HOST,8883);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(5);
  mqtt.setBufferSize(1024);
}

void loop(){
  delay(2);
  if(!configured || WiFi.status()!=WL_CONNECTED)return;
  if(!clockStarted){
    clockStarted=true;
    Serial.printf("WIFI connected IP=%s RSSI=%d\n",WiFi.localIP().toString().c_str(),WiFi.RSSI());
    configTime(0,0,"pool.ntp.org","time.google.com");
  }
  if(time(nullptr)<1704067200)return;
  uint32_t now=millis();
  if(!mqtt.connected()){
    if(tried && uint32_t(now-lastTry)<15000)return;
    tried=true;lastTry=now;
    tls.stop();tls.setCACert(AWG_BROKER_CA);tls.setHandshakeTimeout(8);
    Serial.printf("MQTT attempt=%lu heap=%lu\n",(unsigned long)++attempts,(unsigned long)ESP.getFreeHeap());
    uint32_t start=millis();
    bool ok=mqtt.connect("suelo-rancho-awg2",credentials.user,credentials.pass);
    Serial.printf("MQTT connected=%d state=%d elapsed_ms=%lu heap=%lu\n",int(ok),mqtt.state(),(unsigned long)(millis()-start),(unsigned long)ESP.getFreeHeap());
    if(!ok){tls.stop();return;}
    lastPublish=millis()-5000;
  }
  if(!mqtt.loop())return;
  now=millis();
  if(uint32_t(now-lastPublish)>=5000){
    lastPublish=now;
    char msg[96];
    snprintf(msg,sizeof msg,"AWG2 MQTT PROBE uptime_s=%lu heap=%lu",(unsigned long)(now/1000),(unsigned long)ESP.getFreeHeap());
    Serial.printf("%s publish=%d\n",msg,int(mqtt.publish(TOPIC,msg,false)));
  }
}
