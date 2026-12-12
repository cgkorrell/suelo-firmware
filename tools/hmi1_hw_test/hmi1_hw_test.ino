#include <Arduino.h>
#include <initializer_list>
#include <cstring>
#include <WiFi.h>
#include <SPI.h>
#include <SD.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_system.h>
#include "HmiHardware.h"
using namespace hmi;
constexpr char ID[]="DEVICE=HMI1 VERSION=0.0.1 BUILD=101";
Display lcd;
SPIClass sdBus(VSPI);
uint8_t rotation=ROTATION, brightness=100;
bool displayReady=false, calibrated=false, scanPending=false, joining=false, stress=false;
uint32_t joinAt=0, stressAt=0, frameAt=0, touchAt=0, frames=0, stressMin=0, stressLargest=0;
uint8_t touchMode=0; // 0 idle, 1 raw, 2 calibrated drawing
uint16_t cal[8]={};
char input[192];size_t inputLen=0;bool overflow=false;
void prefix(){Serial.printf("%s ",ID);}
void msg(const char* s){prefix();Serial.println(s);}
uint32_t largest(){return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);}
void memory(){
  prefix();Serial.printf("MEM flash=%lu app_bytes=%lu heap=%lu min_heap=%lu internal_free=%lu largest_internal=%lu psram_total=%lu psram_free=%lu psram_found=%d\n",(unsigned long)ESP.getFlashChipSize(),(unsigned long)ESP.getSketchSize(),(unsigned long)ESP.getFreeHeap(),(unsigned long)ESP.getMinFreeHeap(),(unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned long)largest(),(unsigned long)ESP.getPsramSize(),(unsigned long)ESP.getFreePsram(),psramFound());
  const esp_partition_t* run=esp_ota_get_running_partition();const esp_partition_t* next=esp_ota_get_next_update_partition(nullptr);
  prefix();Serial.printf("OTA_PARTITIONS running=%s next=%s next_bytes=%lu ota_install=NOT_IMPLEMENTED\n",run?run->label:"NONE",next?next->label:"NONE",(unsigned long)(next?next->size:0));
  esp_partition_iterator_t it=esp_partition_find(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_ANY,nullptr);
  while(it){auto* p=esp_partition_get(it);if(p){prefix();Serial.printf("PART label=%s offset=0x%06lx bytes=%lu subtype=0x%02x\n",p->label,(unsigned long)p->address,(unsigned long)p->size,unsigned(p->subtype));}it=esp_partition_next(it);}
}
void displayStatus(){prefix();Serial.printf("DISPLAY init=%d driver=ST7796S_CONFIGURED w=%d h=%d rotation=%u brightness=%u spi_write_hz=27000000 spi_host=SPI2\n",displayReady,lcd.width(),lcd.height(),rotation,brightness);}
void touchStatus(){prefix();Serial.printf("TOUCH driver=XPT2046_CONFIGURED irq=%d calibrated=%d mode=%u\n",digitalRead(TP_IRQ),calibrated&&rotation==ROTATION,touchMode);}
void wifiStatus(){prefix();Serial.printf("WIFI status=%d connected=%d ip=%s rssi=%ld scan_pending=%d\n",int(WiFi.status()),WiFi.status()==WL_CONNECTED,WiFi.localIP().toString().c_str(),(long)(WiFi.status()==WL_CONNECTED?WiFi.RSSI():0),scanPending);}
void diag(){prefix();Serial.printf("DIAG chip=%s revision=%u cores=%u cpu_mhz=%lu reset=%d uptime_ms=%lu\n",ESP.getChipModel(),ESP.getChipRevision(),ESP.getChipCores(),(unsigned long)ESP.getCpuFreqMHz(),int(esp_reset_reason()),(unsigned long)millis());
  memory();displayStatus();touchStatus();wifiStatus();msg("READ_ONLY_BENCH no MQTT no OTA no equipment commands");}
void help(){msg("help | version | diag | status | memory | display status | display test | display rotate 0-3 | display invert on/off");msg("touch status | touch raw | touch cal | touch test | touch stop | touch clear | brightness 0-100 | rgb test | sd test");msg("wifi status | wifi scan | wifi join SSID|PASSWORD | wifi off | stress | stress stop");}
void screenHeader(const char* title){lcd.fillScreen(TFT_BLACK);lcd.setTextColor(TFT_WHITE,TFT_BLACK);lcd.setTextSize(2);lcd.setCursor(10,8);lcd.println(title);lcd.setTextSize(1);lcd.setCursor(10,30);lcd.println("HMI1 v0.0.1 / 101 - HARDWARE TEST");}
void displayTest(){if(!displayReady){msg("DISPLAY unavailable");return;}touchMode=0;screenHeader("SUELO | HMI1");
  int w=lcd.width(),h=lcd.height();const uint16_t colors[]={TFT_RED,TFT_GREEN,TFT_BLUE,TFT_WHITE,TFT_BLACK,TFT_YELLOW,TFT_CYAN,TFT_MAGENTA};const char* names[]={"RED","GREEN","BLUE","WHITE","BLACK","YELLOW","CYAN","MAGENTA"};
  for(int i=0;i<8;i++){int x=(i%4)*w/4,y=50+(i/4)*(h-100)/2;int bw=w/4,bh=(h-100)/2;lcd.fillRect(x,y,bw,bh,colors[i]);lcd.drawRect(x,y,bw,bh,TFT_DARKGREY);lcd.setTextColor(i==0||i==2||i==4||i==7?TFT_WHITE:TFT_BLACK,colors[i]);lcd.setCursor(x+4,y+bh/2);lcd.print(names[i]);}
  lcd.drawRect(0,0,w,h,TFT_WHITE);lcd.drawRect(3,3,w-6,h-6,TFT_CYAN);lcd.setTextColor(TFT_WHITE,TFT_BLACK);lcd.setCursor(10,h-26);lcd.printf("%d x %d | rotation %u",w,h,rotation);msg("DISPLAY pattern drawn; verify colors, text, full borders and orientation visually");}
void setBrightness(int n){brightness=n;if(displayReady)lcd.setBrightness((n*255+50)/100);prefix();Serial.printf("BRIGHTNESS percent=%d\n",n);}
void ledsOff(){digitalWrite(LED_R,HIGH);digitalWrite(LED_G,HIGH);digitalWrite(LED_B,HIGH);}
void rgbTest(){const int pins[]={LED_R,LED_G,LED_B};const char* names[]={"RGB RED","RGB GREEN","RGB BLUE"};for(int i=0;i<3;i++){ledsOff();digitalWrite(pins[i],LOW);msg(names[i]);delay(900);}ledsOff();msg("RGB OFF; visual result required");}
bool loadCal(){Preferences p;if(!p.begin("hmi1hw",true))return false;bool ok=p.getBytesLength("cal_v1")==sizeof(cal)&&p.getBytes("cal_v1",cal,sizeof(cal))==sizeof(cal);p.end();if(ok){bool any=false;for(auto v:cal)any|=v!=0;ok=any;}return ok;}
void touchCal(){if(!displayReady||rotation!=ROTATION){msg("TOUCH_CAL_REJECT use display rotate 1 first");return;}touchMode=0;if(brightness==0)setBrightness(100);msg("TOUCH_CAL follow four on-screen targets; reset HMI1 to cancel if touch is unresponsive");
  lcd.fillScreen(TFT_BLACK);lcd.calibrateTouch(cal,TFT_WHITE,TFT_BLACK,18);lcd.setTouchCalibrate(cal);calibrated=true;
  Preferences p;bool saved=false;if(p.begin("hmi1hw",false)){saved=p.putBytes("cal_v1",cal,sizeof(cal))==sizeof(cal);p.end();}
  prefix();Serial.printf("TOUCH_CAL saved=%d values=",saved);for(int i=0;i<8;i++)Serial.printf("%s%u",i?",":"",cal[i]);Serial.println();displayTest();}
void touchClear(){Preferences p;bool ok=false;if(p.begin("hmi1hw",false)){ok=!p.isKey("cal_v1")||p.remove("cal_v1");p.end();}calibrated=false;touchMode=0;msg(ok?"TOUCH calibration erased; recalibrate before mapped test":"TOUCH calibration erase failed");}
void drawTouchTest(){if(!displayReady||!calibrated||rotation!=ROTATION){msg("TOUCH_TEST_REJECT calibrate at rotation 1 first");return;}screenHeader("Touch test - draw or tap");int w=lcd.width(),h=lcd.height();for(int y=50;y<h;y+=40)lcd.drawFastHLine(0,y,w,TFT_DARKGREY);for(int x=0;x<w;x+=40)lcd.drawFastVLine(x,50,h-50,TFT_DARKGREY);touchMode=2;msg("TOUCH_TEST active; touch stop to exit");}
void sdTest(){msg("SD mount/read metadata only; no file writes");sdBus.begin(SD_SCK,SD_MISO,SD_MOSI,SD_CS);if(!SD.begin(SD_CS,sdBus,4000000)){msg("SD mount failed or no card");sdBus.end();return;}
  prefix();Serial.printf("SD card_type=%u card_bytes=%llu filesystem_bytes=%llu used_bytes=%llu\n",unsigned(SD.cardType()),(unsigned long long)SD.cardSize(),(unsigned long long)SD.totalBytes(),(unsigned long long)SD.usedBytes());SD.end();sdBus.end();digitalWrite(SD_CS,HIGH);}
void wifiScan(){if(scanPending||joining){msg("WIFI busy");return;}WiFi.mode(WIFI_STA);int n=WiFi.scanNetworks(true);scanPending=n==WIFI_SCAN_RUNNING;if(!scanPending){prefix();Serial.printf("WIFI_SCAN start_result=%d\n",n);WiFi.scanDelete();}else msg("WIFI_SCAN started");}
void wifiJoin(const String& args){if(scanPending||joining){msg("WIFI busy");return;}int sep=args.indexOf('|');if(sep<=0||sep>32||args.length()-sep-1>63){msg("WIFI_JOIN_REJECT syntax SSID|PASSWORD");return;}String ssid=args.substring(0,sep),pw=args.substring(sep+1);WiFi.mode(WIFI_STA);WiFi.begin(ssid.c_str(),pw.c_str());joining=true;joinAt=millis();msg("WIFI_JOIN started; credentials not echoed or persisted by sketch");}
void serviceWifi(){if(scanPending){int n=WiFi.scanComplete();if(n!=WIFI_SCAN_RUNNING){scanPending=false;prefix();Serial.printf("WIFI_SCAN count=%d\n",n);for(int i=0;i<n&&i<20;i++){prefix();Serial.printf("AP index=%d rssi=%ld channel=%ld\n",i,(long)WiFi.RSSI(i),(long)WiFi.channel(i));}WiFi.scanDelete();}}
  if(joining){if(WiFi.status()==WL_CONNECTED){joining=false;msg("WIFI_JOIN connected");wifiStatus();}else if(uint32_t(millis()-joinAt)>=25000){joining=false;WiFi.disconnect();msg("WIFI_JOIN timeout");}}}
void startStress(){if(!displayReady){msg("STRESS display unavailable");return;}touchMode=0;stress=true;stressAt=frameAt=millis();frames=0;stressMin=ESP.getFreeHeap();stressLargest=largest();screenHeader("60 second display stress");msg("STRESS start; no cloud/TLS workload; WiFi may remain associated");}
void stopStress(){stress=false;prefix();Serial.printf("STRESS frames=%lu elapsed_ms=%lu min_sample_heap=%lu min_sample_largest=%lu\n",(unsigned long)frames,(unsigned long)(millis()-stressAt),(unsigned long)stressMin,(unsigned long)stressLargest);memory();displayTest();}
void command(String s){s.trim();if(s=="version")msg("HARDWARE QUALIFICATION");else if(s=="help")help();else if(s=="diag"||s=="status")diag();else if(s=="memory")memory();else if(s=="display status")displayStatus();else if(s=="touch status")touchStatus();else if(s=="wifi status")wifiStatus();else if(s=="stress stop"){if(stress)stopStress();else msg("STRESS inactive");}
  else if(stress){msg("STRESS active; stop before other tests");}
  else if(s=="display test")displayTest();else if(s.startsWith("display rotate ")&&s.length()==16&&s[15]>='0'&&s[15]<='3'){rotation=s[15]-'0';if(displayReady){lcd.setRotation(rotation);if(rotation==ROTATION&&calibrated)lcd.setTouchCalibrate(cal);displayTest();}}
  else if(s=="display invert on"||s=="display invert off"){if(displayReady){lcd.invertDisplay(s.endsWith("on"));displayTest();}}
  else if(s=="touch raw"){if(displayReady){touchMode=1;msg("TOUCH_RAW active; touch stop to exit");}}
  else if(s=="touch cal")touchCal();else if(s=="touch clear")touchClear();else if(s=="touch test")drawTouchTest();else if(s=="touch stop"){touchMode=0;msg("TOUCH stopped");}
  else if(s.startsWith("brightness ")){String n=s.substring(11);bool valid=n.length()>0&&n.length()<=3;for(size_t i=0;i<n.length();i++)if(n[i]<'0'||n[i]>'9')valid=false;if(valid&&n.toInt()<=100)setBrightness(n.toInt());else msg("BRIGHTNESS_REJECT use 0-100");}
  else if(s=="rgb test")rgbTest();else if(s=="sd test")sdTest();else if(s=="wifi scan")wifiScan();else if(s.startsWith("wifi join "))wifiJoin(s.substring(10));else if(s=="wifi off"){if(scanPending){msg("WIFI wait for scan completion");return;}joining=false;WiFi.disconnect();WiFi.mode(WIFI_OFF);msg("WIFI off");}
  else if(s=="stress")startStress();else msg("UNKNOWN_COMMAND; help");}
void setup(){Serial.begin(115200);delay(250);msg("HARDWARE QUALIFICATION BOOT");
  for(int p:{LCD_CS,TP_CS,SD_CS,EXT_CS,LED_R,LED_G,LED_B,AUDIO_EN}){digitalWrite(p,HIGH);pinMode(p,OUTPUT);digitalWrite(p,HIGH);}pinMode(TP_IRQ,INPUT);
  WiFi.persistent(false);WiFi.setAutoReconnect(false);WiFi.mode(WIFI_OFF);
  displayReady=lcd.init();if(displayReady){lcd.setColorDepth(16);lcd.setRotation(rotation);lcd.setBrightness(255);calibrated=loadCal();if(calibrated)lcd.setTouchCalibrate(cal);displayTest();}else msg("DISPLAY init returned false");diag();help();}
void loop(){while(Serial.available()){char c=Serial.read();if(c=='\n'||c=='\r'){if(overflow)msg("COMMAND too long");else if(inputLen){input[inputLen]=0;command(String(input));}memset(input,0,sizeof input);inputLen=0;overflow=false;}else if(!overflow){if(inputLen+1<sizeof input)input[inputLen++]=c;else overflow=true;}}
  serviceWifi();uint32_t now=millis();if(displayReady&&touchMode&&uint32_t(now-touchAt)>=100){touchAt=now;int32_t x=0,y=0;bool got=touchMode==1?lcd.getTouchRaw(&x,&y):lcd.getTouch(&x,&y);if(got){prefix();Serial.printf("TOUCH %s x=%ld y=%ld irq=%d\n",touchMode==1?"RAW":"MAPPED",(long)x,(long)y,digitalRead(TP_IRQ));if(touchMode==2&&x>=0&&y>=0&&x<lcd.width()&&y<lcd.height())lcd.fillCircle(x,y,3,TFT_GREEN);}}
  if(stress){if(uint32_t(now-stressAt)>=60000)stopStress();else if(uint32_t(now-frameAt)>=150){frameAt=now;int w=lcd.width(),h=lcd.height();lcd.fillRect(0,50,w,h-50,lcd.color565((frames*7)%256,(frames*13)%256,(frames*19)%256));lcd.setCursor(10,60);lcd.setTextColor(TFT_WHITE,TFT_BLACK);lcd.printf("Frame %lu",(unsigned long)++frames);uint32_t a=ESP.getFreeHeap(),b=largest();if(a<stressMin)stressMin=a;if(b<stressLargest)stressLargest=b;}}
  delay(5);}
