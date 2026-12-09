const fs=require('fs'),vm=require('vm'),assert=require('assert');
const key='a'.repeat(64),tables={};let props={SUELO_KEY:key};
function table(name,header=[]){let data=header.length?[header.slice()]:[],cols=26,rows=1000;
 return tables[name]={data,getMaxColumns:()=>cols,insertColumnsAfter:(_,n)=>cols+=n,getMaxRows:()=>rows,insertRowsAfter:(_,n)=>rows+=n,getLastRow:()=>data.length,setFrozenRows(){},getRange:(r,c,n,w)=>{if(typeof r==='string')return {setNumberFormat(){}};return {getValues:()=>Array.from({length:n},(_,i)=>Array.from({length:w},(_,j)=>data[r-1+i]?.[c-1+j]??'')),setValues:values=>{values.forEach((row,i)=>{data[r-1+i]??=[];row.forEach((v,j)=>data[r-1+i][c-1+j]=v);});},setFontWeight(){},createTextFinder:v=>({matchEntireCell(){return this},findNext(){return data.slice(r-1,r-1+n).some(row=>row[c-1]===v)?{}:null;}})}}};}
const ss={getId:()=> 'test',getSheetByName:n=>tables[n]||null,insertSheet:n=>table(n)};
const ctx=vm.createContext({PropertiesService:{getScriptProperties:()=>({getProperty:k=>props[k],setProperty:(k,v)=>props[k]=v})},LockService:{getScriptLock:()=>({tryLock:()=>true,releaseLock(){}})},SpreadsheetApp:{getActiveSpreadsheet:()=>ss,openById:()=>ss,flush(){}},ContentService:{MimeType:{TEXT:0},createTextOutput:s=>({setMimeType:()=>s})}});
vm.runInContext(fs.readFileSync('cloud/Code.gs','utf8'),ctx);
const old=vm.runInContext('LEGACY_HEADERS',ctx), headers=vm.runInContext('HEADERS',ctx);
const row=n=>['AWG1-0123456789abcdef-'+n,'2026-12-07T04:00:00Z',1000,...Array(23).fill(null)];
const original=row(1).map(x=>x===null?'':x);table('AWG1',old).data.push(original.slice());table('AWG2',old);
ctx.setup();ctx.setup();assert.equal(tables.AWG1.data[0].length,35);assert.deepEqual(tables.AWG1.data[1],original);assert.equal(tables.Events.data.length,1);
function post(p){return ctx.doPost({postData:{contents:JSON.stringify(p)}})}
const base={v:2,key,device:'AWG1',firmware:'0.3.0-rc4c',build:30410};
assert.equal(post({...base,rows:[[...row(2),0,2]]}),'OK:AWG1-0123456789abcdef-2:1');assert.deepEqual(tables.AWG1.data[2].slice(26,30),['0.3.0-rc4c',30410,'MANUAL','CURRENT']);
assert.equal(post({...base,v:1,rows:[row(3)]}),'OK:AWG1-0123456789abcdef-3:1');assert.deepEqual(tables.AWG1.data[3].slice(26,30),['','','','']);
assert.equal(post({...base,firmware:'=evil',rows:[[...row(4),0,2]]}),'ERR:schema');
assert.equal(post({...base,rows:[[...row(4),99,2]]}),'ERR:schema');
const event=['AWG1-ota-1234abcd-30411','2026-12-07T04:00:00Z','2026-12-07T04:01:00Z',30410,30411,1,0];
assert.equal(post({...base,event}),'OK:AWG1-ota-1234abcd-30411:1');assert.equal(tables.Events.data.length,3);assert.equal(tables.Events.data[1][7],'OTA_MAINTENANCE_BEGIN');assert.equal(tables.Events.data[2][7],'OTA_BOOT_PASS');
assert.equal(post({...base,event}),'OK:AWG1-ota-1234abcd-30411:1');assert.equal(tables.Events.data.length,3);
assert.equal(post({...base,event:[...event.slice(0,5),9,0]}),'ERR:schema');
assert.equal(post({...base,event:['AWG1-ota-abcd1234-30412','','',0,30412,2,-213]}),'OK:AWG1-ota-abcd1234-30412:1');assert.equal(tables.Events.data[3][7],'OTA_FAILED');assert.equal(tables.Events.data[3][1],'');
assert.equal(post({...base,key:'b'.repeat(64),event}),'ERR:auth');
console.log('PASS v2: non-destructive migration, idempotent setup, v1 coexistence, v2 metadata, schema checks, OTA start/end events, event deduplication, absent timestamps and failure reporting');
