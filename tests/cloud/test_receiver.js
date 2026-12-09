// Node host regression of actual Apps Script source with in-memory spreadsheet mocks.
const fs=require('fs'),vm=require('vm'),assert=require('assert');
const key='a'.repeat(64),data=[];let writes=0;
const props={getProperty:k=>k==='SUELO_KEY'?key:'test'};
const sheet={getLastRow:()=>data.length+1,getMaxRows:()=>1000,getRange:(r,c,n,w)=>({getValues:()=>r===1?[headers]:data.slice(r-2,r-2+n).map(x=>x.slice(c-1,c-1+w)),setValues:rows=>{data.push(...rows);writes++;},createTextFinder:v=>({matchEntireCell(){return this},findNext(){return data.slice(r-2,r-2+n).some(row=>row[c-1]===v)?{}:null;}})})};
const ctx=vm.createContext({PropertiesService:{getScriptProperties:()=>props},LockService:{getScriptLock:()=>({tryLock:()=>true,releaseLock(){}})},SpreadsheetApp:{openById:()=>({getSheetByName:()=>sheet}),flush(){}},ContentService:{MimeType:{TEXT:0},createTextOutput:s=>({setMimeType:()=>s})}});
vm.runInContext(fs.readFileSync('cloud/Code.gs','utf8'),ctx);const headers=vm.runInContext('HEADERS',ctx);
const row=n=>['AWG1-0123456789abcdef-'+n,'2026-12-07T04:00:00Z',1000,...Array(23).fill(null)];
function post(p){return ctx.doPost({postData:{contents:JSON.stringify(p)}})}
const payload={v:1,key,device:'AWG1',rows:[row(1),row(2)]};
assert.equal(post(payload),'OK:AWG1-0123456789abcdef-2:2');assert.equal(data.length,2);assert.equal(data[0][3],'');
assert.equal(post(payload),'OK:AWG1-0123456789abcdef-2:2');assert.equal(data.length,2);assert.equal(writes,1);
assert.equal(post({...payload,rows:[row(2),row(3)]}),'OK:AWG1-0123456789abcdef-3:2');assert.equal(data.length,3);
assert.equal(post({...payload,key:'b'.repeat(64)}),'ERR:auth');assert.equal(post({...payload,device:'Other'}),'ERR:schema');assert.equal(post({...payload,rows:[row(1),row(1)]}),'ERR:duplicate_in_batch');
const bad=row(4);bad[3]='=IMPORTXML()';assert.equal(post({...payload,rows:[bad]}),'ERR:schema');assert.equal(data.length,3);
console.log('PASS receiver: authenticated batch, null cells, duplicate retry, partial overlap, bad key, invalid device, duplicate IDs, formula injection rejection');
