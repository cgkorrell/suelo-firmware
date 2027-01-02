#include <Arduino.h>
#include <SD.h>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include "services/TelemetryJournal.h"
using namespace suelo;
static CloudSample row(unsigned seq,const char* utc="2026-12-09T12:00:00Z",uint32_t build=40003,const char* boot="0123456789abcdef"){
 CloudSample r{};snprintf(r.recordId,sizeof r.recordId,"AWG1-%s-%u",boot,seq);strcpy(r.utc,utc);strcpy(r.firmware,build==40003?"0.4.0-rc2":"0.4.0-rc2-test");r.build=build;r.uptime=uint64_t(seq)*60000+4294967296ULL;r.timeQuality=*utc?1:0;r.systemState=0;r.otaState=2;for(auto& v:r.values)v=NAN;r.values[0]=23.123456f;r.values[11]=-165128;return r;
}
static const char* f1="/SUELO_AWG1_J1_000001.csv",*f2="/SUELO_AWG1_J1_000002.csv",*f3="/SUELO_AWG1_J1_000003.csv",*a="/SUELO_AWG1_J1_ACK_A.dat",*b="/SUELO_AWG1_J1_ACK_B.dat";
int main(){
 SD.mounted=true;TelemetryJournal j;assert(j.begin("AWG1"));assert(!j.begin("AWG/evil"));
 assert(TelemetryJournal::crc32("123456789",9)==0xcbf43926U);
 char line[TelemetryJournal::MAX_LINE];auto r=row(1);size_t len=TelemetryJournal::encode(r,line,sizeof line);assert(len>0);CloudSample parsed{};assert(TelemetryJournal::decode(line,parsed));assert(!strcmp(parsed.recordId,r.recordId)&&parsed.uptime==r.uptime&&parsed.values[0]==r.values[0]&&std::isnan(parsed.values[1])&&parsed.values[11]==-165128);
 len=TelemetryJournal::encode(r,line,sizeof line);line[6]^=1;assert(!TelemetryJournal::decode(line,parsed));assert(!TelemetryJournal::encode(r,line,8));
 for(uint8_t state=4;state<=10;++state){auto arow=row(1);arow.systemState=state;arow.build=50001;strcpy(arow.firmware,"0.5.0-rc1");assert(TelemetryJournal::encode(arow,line,sizeof line)&&TelemetryJournal::decode(line,parsed)&&parsed.systemState==state&&parsed.build==50001);}auto badState=row(1);badState.systemState=11;assert(!TelemetryJournal::encode(badState,line,sizeof line));assert(j.append(badState)==TelemetryJournal::BAD_ROW);
 auto u=row(1,"");assert(TelemetryJournal::encode(u,line,sizeof line)&&TelemetryJournal::decode(line,parsed)&&parsed.timeQuality==0&&parsed.utc[0]==0);
 auto extreme=row(2);for(auto& v:extreme.values)v=-std::numeric_limits<float>::max();assert(TelemetryJournal::encode(extreme,line,sizeof line)&&TelemetryJournal::decode(line,parsed)&&parsed.values[0]==extreme.values[0]);
 auto bad=row(1);strcpy(bad.recordId,"AWG2-0123456789abcdef-1");assert(j.append(bad)==TelemetryJournal::BAD_ID);
 JournalBatch batch{};assert(j.readBatch(batch)==0&&batch.count==0);
 // Offline, unsynchronized data; rotate when a valid date becomes available.
 assert(j.append(u)==0&&SD.exists(f1));size_t size=SD.files[f1].size();assert(j.append(u)==0&&SD.files[f1].size()==size);
 staleNewAppendSize=true;for(unsigned i=2;i<=8;++i){auto sample=row(i);if(i==3)sample.systemState=10;assert(j.append(sample)==0);}staleNewAppendSize=false;
 assert(SD.exists(f2));assert(j.append(row(9,"2026-12-10T12:00:00Z",40004,"abcdef0123456789"))==0&&SD.exists(f3));
 // Read without acknowledgment; reset/service reinitialization must replay exact IDs and provenance.
 assert(j.readBatch(batch)==0&&batch.count==5&&batch.rows[0].timeQuality==0&&batch.rows[2].systemState==10&&batch.rows[3].systemState==0&&!strcmp(batch.rows[4].recordId,row(5).recordId));
 JournalBatch replay{};TelemetryJournal reboot;assert(reboot.begin("AWG1"));assert(reboot.readBatch(replay)==0&&replay.count==5&&!strcmp(replay.after.recordId,batch.after.recordId));
 assert(j.acknowledge(batch)==0&&SD.exists(a));assert(j.acknowledge(batch)==0);
 assert(reboot.readBatch(replay)==0&&replay.count==4&&replay.rows[3].build==40004&&!strcmp(replay.rows[3].firmware,"0.4.0-rc2-test"));
 auto savedA=SD.files[a];shortWrite=true;assert(reboot.acknowledge(replay)!=0);shortWrite=false;assert(SD.files[a]==savedA);
 JournalBatch again{};assert(j.readBatch(again)==0&&again.count==4&&!strcmp(again.after.recordId,replay.after.recordId));assert(j.acknowledge(again)==0&&SD.exists(b));assert(j.readBatch(batch)==0&&batch.count==0);
 // Torn checkpoint -> older valid slot; no skipped rows.
 SD.files[b][0]^=1;assert(reboot.readBatch(batch)==0&&batch.count==4&&batch.before.generation==1);assert(reboot.acknowledge(batch)==0);assert(j.readBatch(batch)==0&&batch.count==0);
 // Partial write tail is retained and a new segment opened; reader reports it explicitly.
 SD.files[f3].insert(SD.files[f3].end(),{'t','o','r','n'});assert(j.append(row(10,"2026-12-10T12:01:00Z",40004,"abcdef0123456789"))==0);assert(j.readBatch(batch)==0&&batch.count==1&&batch.partialTails==1&&batch.rows[0].build==40004);assert(j.acknowledge(batch)==0);
 assert(j.readBatch(batch)==0&&batch.count==0);
 // Completed corrupt row must stop cursor rather than silently advancing.
 assert(j.append(row(11,"2026-12-10T12:02:00Z",40004,"abcdef0123456789"))==0);auto& last=SD.files["/SUELO_AWG1_J1_000004.csv"];last[last.size()-3]^=1;assert(j.readBatch(batch)==TelemetryJournal::CORRUPT&&batch.count==0);
 // Both checkpoint files corrupted: recover from start, duplicate transmission is safer than skipping.
 SD.files[a][0]^=1;SD.files[b][0]^=1;assert(reboot.readBatch(batch)==0&&batch.before.generation==0&&batch.count==5);
 // Legacy zero-byte segment is preserved, not a torn record. Reboot and rotate.
 SD.files.clear();TelemetryJournal legacy;assert(legacy.begin("AWG1"));assert(legacy.append(row(1,""))==0);SD.files[f2]={};
 staleNewAppendSize=true;assert(legacy.append(row(2))==0);staleNewAppendSize=false;
 assert(SD.exists(f3)&&SD.files[f2].empty());assert(legacy.readBatch(batch)==0&&batch.count==2&&batch.partialTails==0);
 // SUP1 reuses the encoding/CRC/cursor but has distinct column names.
 TelemetryJournal sup;assert(sup.begin("SUP1"));auto site=row(1);strcpy(site.recordId,"SUP1-0123456789abcdef-1");strcpy(site.firmware,"0.8.8");site.build=80801;site.values[0]=16.8f;site.values[8]=50;
 assert(sup.append(site)==0);const auto& supFile=SD.files["/SUELO_SUP1_J1_000001.csv"];
 std::string supText(supFile.begin(),supFile.end());assert(supText.find("record_id,utc,uptime_ms,plenum_c,plenum_rh,")==0);
 assert(sup.readBatch(batch)==0&&batch.count==1&&batch.rows[0].values[8]==50);assert(sup.acknowledge(batch)==0);
 assert(sup.readBatch(batch)==0&&batch.count==0);
 TelemetryJournal pmon;assert(pmon.begin("PMON"));auto power=row(1);strcpy(power.recordId,"PMON-0123456789abcdef-1");strcpy(power.firmware,"0.1.2");power.build=10201;
 for(float& v:power.values){v=NAN;}
 power.values[0]=1;power.values[2]=0;power.values[4]=0;power.values[10]=69.61f;power.values[21]=0;
 assert(pmon.append(power)==0);const auto& pmFile=SD.files["/SUELO_PMON_J1_000001.csv"];
 std::string pmText(pmFile.begin(),pmFile.end());assert(pmText.find("record_id,utc,uptime_ms,se_online,se_pv_v,se_pv_w,")==0);
 assert(pmon.readBatch(batch)==0&&batch.count==1&&batch.rows[0].values[2]==0&&std::isnan(batch.rows[0].values[6])&&batch.rows[0].values[10]==power.values[10]);
 assert(pmon.acknowledge(batch)==0&&pmon.readBatch(batch)==0&&batch.count==0);
 // Legacy PMON checkpoint B is read at boot. New writes use A, preserve B.
 const char* pa="/SUELO_PMON_J1_ACK_A.dat",*pb="/SUELO_PMON_J1_ACK_B.dat";
 SD.files[pb]=SD.files[pa];SD.files.erase(pa);auto legacyB=SD.files[pb];
 TelemetryJournal migrated;assert(migrated.begin("PMON"));
 CloudSample powerRows[5];for(unsigned i=0;i<5;++i){powerRows[i]=power;snprintf(powerRows[i].recordId,sizeof powerRows[i].recordId,"PMON-0123456789abcdef-%u",i+2);}
 unsigned written=0;assert(migrated.appendBatch(powerRows,5,written)==0&&written==5);
 assert(migrated.readBatch(batch)==0&&batch.count==5&&batch.before.generation==1);
 assert(migrated.acknowledge(batch)==0&&SD.files[pb]==legacyB&&SD.exists(pa));
 TelemetryJournal powerReboot;assert(powerReboot.begin("PMON")&&powerReboot.readBatch(batch)==0&&batch.count==0);
 // Torn A: safely replay after the old B, never skip outstanding samples.
 SD.files[pa][0]^=1;TelemetryJournal powerTorn;assert(powerTorn.begin("PMON")&&powerTorn.readBatch(batch)==0&&batch.count==5);
 assert(powerTorn.acknowledge(batch)==0);
 // Partial batch progress reports only successfully appended records.
 strcpy(powerRows[0].recordId,"PMON-0123456789abcdef-7");strcpy(powerRows[1].recordId,"AWG1-0123456789abcdef-8");
 assert(powerTorn.appendBatch(powerRows,2,written)==TelemetryJournal::BAD_ID&&written==1);
 assert(powerTorn.readBatch(batch)==0&&batch.count==1);
 puts("PASS journal: CRC, round trip, 64-bit uptime, unknown UTC, day rotation, immutable IDs/provenance, retry, torn checkpoints, partial tails, corrupt row detection");
}
