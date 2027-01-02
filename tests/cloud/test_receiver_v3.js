const fs=require('fs'),vm=require('vm'),assert=require('assert');
const key='a'.repeat(64),tables={};let props={SUELO_KEY:key};
function table(name,header=[]){let data=header.length?[header.slice()]:[],cols=26,rows=1000;
 return tables[name]={data,getMaxColumns:()=>cols,insertColumnsAfter:(_,n)=>cols+=n,getMaxRows:()=>rows,insertRowsAfter:(_,n)=>rows+=n,getLastRow:()=>data.length,setFrozenRows(){},getRange:(r,c,n,w)=>{if(typeof r==='string')return {setNumberFormat(){}};return {getValues:()=>Array.from({length:n},(_,i)=>Array.from({length:w},(_,j)=>data[r-1+i]?.[c-1+j]??'')),setValues:values=>{values.forEach((row,i)=>{data[r-1+i]??=[];row.forEach((v,j)=>data[r-1+i][c-1+j]=v);});},setFontWeight(){},createTextFinder:v=>({matchEntireCell(){return this},findNext(){return data.slice(r-1,r-1+n).some(row=>row[c-1]===v)?{}:null;}})}}};}
const ss={getId:()=> 'test',getSheetByName:n=>tables[n]||null,insertSheet:n=>table(n)};
const ctx=vm.createContext({PropertiesService:{getScriptProperties:()=>({getProperty:k=>props[k],setProperty:(k,v)=>props[k]=v})},LockService:{getScriptLock:()=>({tryLock:()=>true,releaseLock(){}})},SpreadsheetApp:{getActiveSpreadsheet:()=>ss,openById:()=>ss,flush(){}},ContentService:{MimeType:{TEXT:0},createTextOutput:s=>({setMimeType:()=>s})}});
vm.runInContext(fs.readFileSync('cloud/Code.gs','utf8'),ctx);
const v2headers=vm.runInContext('V2_HEADERS',ctx), headers=vm.runInContext('HEADERS',ctx);
const row=(n,boot='0123456789abcdef',utc='2026-12-09T04:00:00Z',build=40003,quality=1)=>['AWG1-'+boot+'-'+n,utc,4294967296+n,...Array(23).fill(null),0,2,build===40003?'0.4.0-rc2':'0.4.0-rc2-test',build,quality];
const prior=['AWG1-deadbeefdeadbeef-1','2026-12-07T04:00:00Z',1000,...Array(23).fill(''),'0.4.0-rc1',40001,'MANUAL','CURRENT'];
table('AWG1',v2headers).data.push(prior.slice());table('AWG2',v2headers);
ctx.setup();ctx.setup();assert.equal(tables.AWG1.data[0].length,42);assert.deepEqual(tables.AWG1.data[1],prior);
function post(p){return ctx.doPost({postData:{contents:JSON.stringify(p)}})}
const base={v:3,key,device:'AWG1'};
const unknown=row(1,'0123456789abcdef','',40003,0),otherBuild=row(1,'fedcba9876543210','2026-12-09T04:01:00Z',40004,2);
const ack='OK:'+otherBuild[0]+':2';
assert.equal(post({...base,rows:[unknown,otherBuild]}),ack);
assert.equal(tables.AWG1.data[2][1],'');assert.equal(tables.AWG1.data[2][2],4294967297);assert.equal(tables.AWG1.data[2][32],'UNSYNCED');assert.equal(tables.AWG1.data[2][34],'');
assert.deepEqual(tables.AWG1.data[3].slice(26,33),['0.4.0-rc2-test',40004,'MANUAL','CURRENT','fedcba9876543210',1,'HOLDOVER']);
assert.equal(post({...base,rows:[unknown,otherBuild]}),ack);assert.equal(tables.AWG1.data.length,4);
// More than the former 100-row dedup window, including new sessions and replay.
for(let n=2;n<132;n+=5){let rows=Array.from({length:5},(_,i)=>row(n+i));assert.equal(post({...base,rows}),'OK:'+rows[4][0]+':5');}
const count=tables.AWG1.data.length;
assert.equal(post({...base,rows:[unknown,otherBuild]}),ack);assert.equal(tables.AWG1.data.length,count);
let newRow=row(132);assert.equal(post({...base,rows:[unknown,newRow]}),'OK:'+newRow[0]+':2');assert.equal(tables.AWG1.data.length,count+1);
assert.equal(post({...base,rows:[newRow,newRow]}),'ERR:duplicate_in_batch');
for(const [index,value] of [[1,''],[2,Number.MAX_SAFE_INTEGER+1],[28,'=formula'],[29,0],[30,9],[3,'=evil']]){let bad=row(200);bad[index]=value;assert.equal(post({...base,rows:[bad]}),'ERR:schema');}
let invalid=row(200,'0123456789abcdef','',40003,1);assert.equal(post({...base,rows:[invalid]}),'ERR:schema');
let legacy=row(201).slice(0,26);legacy[2]=1000;
assert.equal(post({...base,v:1,rows:[legacy]}),'OK:'+legacy[0]+':1');
assert.equal(post({...base,v:2,firmware:'0.4.0-rc1',build:40001,rows:[[...legacy.slice(0,1).map(x=>x.replace('-201','-202')),...legacy.slice(1),0,2]]}),'OK:AWG1-0123456789abcdef-202:1');
console.log('PASS v3: v2 migration, original row preservation, unknown UTC, mixed firmware builds, 64-bit uptime, >100-row lost-ACK replay, partial overlap, validation, v1/v2 compatibility');

// New supervisor states preserve the existing 35-column schema and legacy rows.
for (let state=4;state<=10;state++){let a=row(300+state);a[26]=state;a[28]='0.5.0-rc1';a[29]=50001;assert.equal(post({...base,rows:[a]}),'OK:'+a[0]+':1');assert.equal(tables.AWG1.data.at(-1)[28],['AUTO_WAIT','AUTO_STARTING','AUTO_RUN','AUTO_DEFROST','AUTO_FAULT','AUTO_STOPPING','AUTO_RECOVER'][state-4]);}
let badState=row(399);badState[26]=11;assert.equal(post({...base,rows:[badState]}),'ERR:schema');
console.log('PASS autonomous state schema extension');

// SUP1 uses the same v3 transport and separate site schema; dedup does not touch AWG rows.
const sup=['SUP1-0123456789abcdef-1','2026-12-27T08:00:00Z',1234,16.8,64,10,15,null,17,-2,null,50,7,3,1,1,2,null,null,null,0,0,0,0,0,1,0,0,'0.8.8',80801,1];
assert.equal(sup.length,31);
const supBase={v:3,key,device:'SUP1',rows:[sup]};
assert.equal(post(supBase),'OK:'+sup[0]+':1');
assert.equal(tables.SUP1.data[0].length,33);
assert.equal(tables.SUP1.data[1][11],50);
assert.equal(tables.SUP1.data[1][12],'UNAVAILABLE');
assert.equal(tables.SUP1.data[1][13],'ON');
assert.equal(tables.SUP1.data[1][14],'FIXED');
assert.equal(tables.SUP1.data[1][16],'AWG2');
assert.equal(tables.SUP1.data[1][20],'NONE');
assert.equal(tables.SUP1.data[1][10],'');
assert.equal(tables.SUP1.data[1][27],80801);
assert.equal(post(supBase),'OK:'+sup[0]+':1');
assert.equal(tables.SUP1.data.length,2);
assert.equal(post({...supBase,v:2}),'ERR:schema');
let invalidSup=sup.slice();invalidSup[12]=99;
assert.equal(post({...supBase,rows:[invalidSup]}),'ERR:schema');
console.log('PASS SUP1 separate schema, missing sensor/power, states and deduplication');

// PMON v5 shares the durable v3 transport but has its own PowerMonitor tab.
// Zero solar power is a valid sample; missing array and bank measurements stay blank.
const pv=Array(23).fill(null);
pv[0]=1;pv[1]=180;pv[2]=0;pv[3]=0;pv[4]=0;
pv[8]=52.5;pv[9]=2.4;pv[10]=69.61;pv[11]=67;pv[12]=96.25;pv[21]=0;
const power=['PMON-0123456789abcdef-1','2026-12-30T18:00:00Z',123456,...pv,0,0,'0.1.2',10201,1];
const powerBase={v:3,key,device:'PMON',rows:[power]};
assert.equal(power.length,31);assert.equal(post(powerBase),'OK:'+power[0]+':1');
assert.equal(tables.PowerMonitor.data[0].length,33);
assert.equal(tables.PowerMonitor.data[1][5],0);assert.equal(tables.PowerMonitor.data[1][9],'');
assert.equal(tables.PowerMonitor.data[1][13],69.61);assert.equal(tables.PowerMonitor.data[1][21],'');
assert.equal(tables.PowerMonitor.data[1][24],0);assert.equal(tables.PowerMonitor.data[1][25],'');
assert.equal(post(powerBase),'OK:'+power[0]+':1');assert.equal(tables.PowerMonitor.data.length,2);
const badPower=power.slice();badPower[25]=0;assert.equal(post({...powerBase,rows:[badPower]}),'ERR:schema');
const both=power.slice();both[0]='PMON-0123456789abcdef-2';both[7]=1;both[8]=190;both[9]=684;both[10]=10;both[25]=684;
assert.equal(post({...powerBase,rows:[both]}),'OK:'+both[0]+':1');
assert.equal(tables.PowerMonitor.data[2][25],684);
assert.equal(post({...powerBase,v:2}),'ERR:schema');
console.log('PASS PMON separate schema, missing/zero distinction, complete solar, idempotent ACK, legacy compatibility');

// Mixed v4 batch: same journal identity, separate equipment worksheet, idempotent replay.
const eq=['SUP1-0123456789abcdef-3','2026-12-31T23:00:00Z',9000,460,3211,1,124,3.8,0,4596,0,124,0,71.1,248494.786,1,125,.863,2,531.1,null,null,null,null,null,null,10,0,'0.8.12',81201,1];
const mixed={v:4,key,device:'SUP1',rows:[sup,eq]};
assert.equal(post(mixed),'OK:'+eq[0]+':2');
assert.equal(post(mixed),'OK:'+eq[0]+':2');
assert.equal(tables.Equipment.data.length,2);
assert.equal(tables.Equipment.data[1][18],'AUTO');
assert.equal(tables.Equipment.data[1][19],531.1);
assert.equal(post({...mixed,v:3}),'ERR:schema');
const badEq=eq.slice();badEq[19]=0;assert.equal(post({...mixed,rows:[badEq]}),'ERR:schema');
console.log('PASS tagged SUP1 equipment batch and replay');

// Receiver v7 preserves legacy columns and dedup, including mixed old/new journal replay.
const w=row(401,'0123456789abcdef','2026-12-31T23:00:00Z',81801,1);w[28]='0.8.18';
for(const [i,v] of [[3,39.061],[4,40.517],[7,0],[10,3.443],[11,0],[12,0.27]])w[i]=v;
const oldAwg=row(402);oldAwg[3]=16.4;
const waterBase={...base,v:5,rows:[oldAwg,w]};
assert.equal(post(waterBase),'OK:'+w[0]+':2');
assert.equal(post(waterBase),'OK:'+w[0]+':2');
assert.deepEqual(tables.AWG1.data.at(-1).slice(35),[39.061,40.517,0,3.443,0,0.27,'']);
assert.equal(tables.AWG1.data.at(-1)[3],'');assert.equal(tables.AWG1.data.at(-2)[3],16.4);
assert.deepEqual(tables.AWG1.data.at(-2).slice(35),Array(7).fill(''));
assert.equal(post({...base,rows:[w]}),'ERR:schema');
const invalidWater=w.slice();invalidWater[7]=-1;
assert.equal(post({...waterBase,rows:[invalidWater]}),'ERR:schema');
const unavailable=row(403,'0123456789abcdef','2026-12-31T23:01:00Z',81801,1);
assert.equal(post({...waterBase,rows:[unavailable]}),'OK:'+unavailable[0]+':1');
assert.deepEqual(tables.AWG1.data.at(-1).slice(35),Array(7).fill(''));
console.log('PASS water counters, zero and null, legacy slot preservation, mixed replay and v5 validation');
