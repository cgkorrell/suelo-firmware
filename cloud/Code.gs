// SUELO telemetry receiver v7 (AWG v1/v2/v3 compatible; SUP1 uses v3 envelope). Install in a spreadsheet-bound Apps Script project.
const LEGACY_HEADERS = ['record_id','utc','uptime_ms','sht_inlet_c','sht_inlet_rh','sht_outlet_c','sht_outlet_rh','inlet_dew_point_c','evap_inlet_c','comp_outlet_c','earth_tube_outlet_c','earth_tube_inlet_c','earth_tube_60_c','earth_tube_120_c','hx_raw','hx_grams','zaf_power','zaf_relay_reported','zaf_inhibit','zaf_lockout','zaf_permission','zaf_fan_code','zaf_status_age_ms','external_pwm_duty','free_heap_bytes','min_heap_bytes'];
const V2_HEADERS = LEGACY_HEADERS.concat(['firmware_version','firmware_build','system_state','ota_state']);
const V3_HEADERS = V2_HEADERS.concat(['boot_id','sequence','time_quality','received_utc','upload_delay_s']);
const WATER_HEADERS=['water_produced_l','water_transferred_l','water_reservoir_l','water_session_l','water_rate_5m_lh','water_rate_1h_lh','water_rate_24h_lh'];
const WATER_WIRE=[3,4,7,10,11,12,13];
const HEADERS=V3_HEADERS.concat(WATER_HEADERS);
const TIME_QUALITY=['UNSYNCED','SYNCED','HOLDOVER'];
const EVENT_HEADERS = ['event_id','utc','received_utc','device','firmware_build','target_build','system_state','event','error'];
const SYSTEM_STATES=['MANUAL','OTA_MAINTENANCE','OTA_FAILED','OTA_BOOT_VALIDATION','AUTO_WAIT','AUTO_STARTING','AUTO_RUN','AUTO_DEFROST','AUTO_FAULT','AUTO_STOPPING','AUTO_RECOVER'];
const OTA_STATES=['NOT_CHECKED','CHECKING','CURRENT','UPDATE_AVAILABLE','OLDER','CHECK_FAILED'];
const DEVICES = ['AWG1','AWG2'];
const SUP_HEADERS=['record_id','utc','uptime_ms','plenum_c','plenum_rh','plenum_dew_point_c','earth_inlet_c','earth_60ft_c','earth_120ft_c','earth_delta_c','pressure_pa','fan_pwm_pct','awg1_state','awg2_state','schedule_mode','desired_awgs','selected_awgs','battery_soc_pct','solar_w','load_w','power_source','cmd_fail_awg1','cmd_fail_awg2','pending_mask','awaiting_mask','fan_ok','firmware_version','firmware_build','boot_id','sequence','time_quality','received_utc','upload_delay_s'];
const PMON_HEADERS=["record_id","utc","uptime_ms","se_online","se_pv_v","se_pv_w","se_charge_a","sw_online","sw_pv_v","sw_pv_w","sw_charge_a","bms1_v","bms1_a","bms1_soc_pct","bms1_remaining_ah","bms1_full_ah","bms2_v","bms2_a","bms2_soc_pct","bms2_remaining_ah","bms2_full_ah","bank_soc_pct","bank_current_a","bank_power_w","inverter_ac_w_provisional","solar_total_w","firmware_version","firmware_build","boot_id","sequence","time_quality","received_utc","upload_delay_s"];
const EQUIPMENT_HEADERS=['record_id','utc','uptime_ms','awg1_power_w','awg1_energy_wh','awg1_relay_on','awg1_voltage_v','awg1_current_a','awg2_power_w','awg2_energy_wh','awg2_relay_on','awg2_voltage_v','awg2_current_a','fan_power_w','fan_energy_wh','fan_relay_on','fan_voltage_v','fan_current_a','fan_mode','equipment_power_w','firmware_version','firmware_build','boot_id','sequence','time_quality','received_utc','upload_delay_s'];
const SUP_STATES=['LEGACY','READY','STARTING','ON','STOPPING','STANDBY','OFF','UNAVAILABLE'];
function setup() {
  const ss = SpreadsheetApp.getActiveSpreadsheet();
  if (!ss) throw Error('Run setup from the spreadsheet-bound editor');
  const props = PropertiesService.getScriptProperties();
  if (!/^[0-9a-f]{64}$/.test(props.getProperty('SUELO_KEY') || '')) throw Error('Set SUELO_KEY in Script properties first');
  for (const name of DEVICES) {
    const s = ss.getSheetByName(name) || ss.insertSheet(name);
    if (s.getMaxColumns() < HEADERS.length) s.insertColumnsAfter(s.getMaxColumns(), HEADERS.length-s.getMaxColumns());
    if (!s.getLastRow()) s.getRange(1,1,1,HEADERS.length).setValues([HEADERS]);
    else {
      const existing=s.getRange(1,1,1,HEADERS.length).getValues()[0];
      const compatible=[LEGACY_HEADERS,V2_HEADERS,V3_HEADERS,HEADERS].find(h=>JSON.stringify(existing.slice(0,h.length))===JSON.stringify(h)&&existing.slice(h.length).every(v=>v===''));
      if(!compatible)throw Error('Header mismatch: '+name);
      if(compatible.length<HEADERS.length)s.getRange(1,compatible.length+1,1,HEADERS.length-compatible.length).setValues([HEADERS.slice(compatible.length)]);
    }
    s.setFrozenRows(1);
    s.getRange(1,1,1,HEADERS.length).setFontWeight('bold');
    s.getRange('A:B').setNumberFormat('@');
    s.getRange('AE:AE').setNumberFormat('@');
    s.getRange('AG:AH').setNumberFormat('@');
  }
  const sup=ss.getSheetByName('SUP1')||ss.insertSheet('SUP1');
  if(sup.getMaxColumns()<SUP_HEADERS.length)sup.insertColumnsAfter(sup.getMaxColumns(),SUP_HEADERS.length-sup.getMaxColumns());
  if(!sup.getLastRow())sup.getRange(1,1,1,SUP_HEADERS.length).setValues([SUP_HEADERS]);
  else if(JSON.stringify(sup.getRange(1,1,1,SUP_HEADERS.length).getValues()[0])!==JSON.stringify(SUP_HEADERS))throw Error('Header mismatch: SUP1');
  sup.setFrozenRows(1);sup.getRange(1,1,1,SUP_HEADERS.length).setFontWeight('bold');sup.getRange('A:B').setNumberFormat('@');sup.getRange('AC:AC').setNumberFormat('@');sup.getRange('AE:AF').setNumberFormat('@');
  for (const name of ['PowerMonitor','Events','Devices','Configuration','Experiments','Dashboard']) if (!ss.getSheetByName(name)) ss.insertSheet(name);
  const eq=ss.getSheetByName('Equipment')||ss.insertSheet('Equipment');
  if(eq.getMaxColumns()<EQUIPMENT_HEADERS.length)eq.insertColumnsAfter(eq.getMaxColumns(),EQUIPMENT_HEADERS.length-eq.getMaxColumns());
  if(!eq.getLastRow())eq.getRange(1,1,1,EQUIPMENT_HEADERS.length).setValues([EQUIPMENT_HEADERS]);
  else if(JSON.stringify(eq.getRange(1,1,1,EQUIPMENT_HEADERS.length).getValues()[0])!==JSON.stringify(EQUIPMENT_HEADERS))throw Error('Header mismatch: Equipment');
  eq.setFrozenRows(1);eq.getRange(1,1,1,EQUIPMENT_HEADERS.length).setFontWeight('bold');eq.getRange('A:B').setNumberFormat('@');eq.getRange('W:W').setNumberFormat('@');eq.getRange('Y:Z').setNumberFormat('@');
  const pm=ss.getSheetByName('PowerMonitor');
  if(pm.getMaxColumns()<PMON_HEADERS.length)pm.insertColumnsAfter(pm.getMaxColumns(),PMON_HEADERS.length-pm.getMaxColumns());
  if(!pm.getLastRow())pm.getRange(1,1,1,PMON_HEADERS.length).setValues([PMON_HEADERS]);
  else if(JSON.stringify(pm.getRange(1,1,1,PMON_HEADERS.length).getValues()[0])!==JSON.stringify(PMON_HEADERS))throw Error('Header mismatch: PowerMonitor');
  pm.setFrozenRows(1);pm.getRange(1,1,1,PMON_HEADERS.length).setFontWeight('bold');pm.getRange('A:B').setNumberFormat('@');pm.getRange('AC:AC').setNumberFormat('@');pm.getRange('AE:AF').setNumberFormat('@');
  const events=ss.getSheetByName('Events');
  if(!events.getLastRow())events.getRange(1,1,1,EVENT_HEADERS.length).setValues([EVENT_HEADERS]);
  else if(JSON.stringify(events.getRange(1,1,1,EVENT_HEADERS.length).getValues()[0])!==JSON.stringify(EVENT_HEADERS))throw Error('Events header mismatch');
  events.setFrozenRows(1);events.getRange(1,1,1,EVENT_HEADERS.length).setFontWeight('bold');events.getRange('A:C').setNumberFormat('@');
  props.setProperty('SUELO_SHEET_ID',ss.getId());
}
function reply_(s) { return ContentService.createTextOutput(s).setMimeType(ContentService.MimeType.TEXT); }
function equalKey_(a,b) {
  if (typeof a !== 'string' || typeof b !== 'string' || a.length !== 64 || b.length !== 64) return false;
  let diff=0;for(let i=0;i<64;i++)diff|=a.charCodeAt(i)^b.charCodeAt(i);return diff===0;
}
function validRow_(r,device) {
  return Array.isArray(r) && r.length===LEGACY_HEADERS.length && typeof r[0]==='string' && new RegExp('^'+device+'-[0-9a-f]{16}-[1-9][0-9]{0,9}$').test(r[0]) && typeof r[1]==='string' && /^20[0-9]{2}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z$/.test(r[1]) && Number.isFinite(Date.parse(r[1])) && Number.isInteger(r[2]) && r[2]>=0 && r[2]<=4294967295 && r.slice(3).every(v=>v===null||(typeof v==='number'&&Number.isFinite(v)));
}
function validTime_(v) {return typeof v==='string'&&(v===''||(/^20[0-9]{2}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z$/.test(v)&&Number.isFinite(Date.parse(v))));}
function uint_(v) {return Number.isInteger(v)&&v>=0&&v<=4294967295;}
function validV3Row_(r,device) {
  return Array.isArray(r)&&r.length===31&&typeof r[0]==='string'&&new RegExp('^'+device+'-[0-9a-f]{16}-[1-9][0-9]{0,9}$').test(r[0])&&uint_(Number(r[0].split('-')[2]))&&validTime_(r[1])&&Number.isSafeInteger(r[2])&&r[2]>=0&&r.slice(3,26).every(v=>v===null||(typeof v==='number'&&Number.isFinite(v)))&&Number.isInteger(r[26])&&r[26]>=0&&r[26]<SYSTEM_STATES.length&&Number.isInteger(r[27])&&r[27]>=0&&r[27]<OTA_STATES.length&&typeof r[28]==='string'&&/^[A-Za-z0-9][A-Za-z0-9._-]{0,38}$/.test(r[28])&&uint_(r[29])&&r[29]>0&&[0,1,2].includes(r[30])&&(r[30]===0?r[1]==='':r[1]!=='');
}
function validAwgWaterRow_(r,device){
  if(!validV3Row_(r,device))return false;
  if(r[29]<81801)return true; // historical v3 rows in same batch
  const values=WATER_WIRE.map(i=>r[i]);
  // Calibrated samples have the four core values together; rates may still be warming up.
  if(values.every(v=>v===null))return true;
  return values.slice(0,4).every(v=>typeof v==='number'&&v>=0&&v<=4294968)&&
    values.slice(4).every(v=>v===null||(typeof v==='number'&&v>=0&&v<=4294968));
}
function validSupRow_(r){
  return validV3Row_(r,'SUP1')&&r[26]===0&&[r[12],r[13]].every(v=>v===null||(Number.isInteger(v)&&v>=0&&v<SUP_STATES.length))&&[-1,0,1,2,3].includes(r[14])&&[0,1,2].includes(r[15])&&[0,1,2,3].includes(r[16])&&[0,1,2].includes(r[20]);
}
function validEquipmentRow_(r){
  if(!validV3Row_(r,'SUP1')||r[26]!==10||r[27]!==0||r[29]<81201||![0,1,2].includes(r[18])||!r.slice(20,26).every(x=>x===null))return false;
  for(const i of [3,8,13]){
    const v=r.slice(i,i+5);
    if(!v.every(x=>x===null)&&!(v.every(x=>x!==null)&&v[1]>=0&&[0,1].includes(v[2])&&v[3]>=0&&v[4]>=0))return false;
  }
  const w=[r[3],r[8],r[13]];
  return w.some(x=>x===null)?r[19]===null:r[19]!==null&&Math.abs(r[19]-w.reduce((a,b)=>a+b,0))<0.01;
}
function equipmentRow_(r,received){
  const ids=r[0].split('-'),v=r.slice(0,20).map(x=>x===null?'':x);
  v[18]=['OFF','ON','AUTO'][v[18]];
  const delay=r[1]?Math.round((Date.parse(received)-Date.parse(r[1]))/1000):'';
  return v.concat([r[28],r[29],ids[1],Number(ids[2]),TIME_QUALITY[r[30]],received,delay]);
}
function validPmonRow_(r){
  if(!validV3Row_(r,'PMON')||![0,1].includes(r[3])||![0,1].includes(r[7]))return false;
  if(![r[13],r[18],r[21]].every(x=>x===null||(x>=0&&x<=100)))return false;
  if(r[3]===0&&!r.slice(4,7).every(x=>x===null))return false;
  if(r[7]===0&&!r.slice(8,11).every(x=>x===null))return false;
  return r[25]===null||(r[3]===1&&r[7]===1&&r[5]!==null&&r[9]!==null&&r[25]===r[5]+r[9]);
}
function pmonRow_(r,received){const ids=r[0].split('-'),delay=r[1]?Math.round((Date.parse(received)-Date.parse(r[1]))/1000):'';return r.slice(0,26).map(x=>x===null?'':x).concat([r[28],r[29],ids[1],Number(ids[2]),TIME_QUALITY[r[30]],received,delay]);}
function supRow_(r,received){
  const ids=r[0].split('-'),v=r.slice(3,26).map(x=>x===null?'':x);
  for(let i=9;i<=10;i++)v[i]=v[i]===''?'UNKNOWN':SUP_STATES[v[i]];
  v[11]=v[11]===-1?'OFF':v[11]===3?'AUTO':'FIXED';
  v[13]=['NONE','AWG1','AWG2','BOTH'][v[13]];
  v[17]=['NONE','SIMULATED','LIVE'][v[17]];
  const delay=r[1]?Math.round((Date.parse(received)-Date.parse(r[1]))/1000):'';
  return r.slice(0,3).concat(v,[r[28],r[29],ids[1],Number(ids[2]),TIME_QUALITY[r[30]],received,delay]);
}
function firmwareRow_(r,p,received) {
  const ids=r[0].split('-');
  const old=r.slice(0,26).map(v=>v===null?'':v);
  const water=p.v===5&&r[29]>=81801?WATER_WIRE.map(i=>r[i]===null?'':r[i]):WATER_HEADERS.map(()=> '');
  if(p.v===5&&r[29]>=81801)for(const i of WATER_WIRE)old[i]='';
  const meta=p.v===1?['','','','']:p.v===2?[p.firmware,p.build,SYSTEM_STATES[r[26]],OTA_STATES[r[27]]]:[r[28],r[29],SYSTEM_STATES[r[26]],OTA_STATES[r[27]]];
  const delay=r[1]?Math.round((Date.parse(received)-Date.parse(r[1]))/1000):'';
  return old.concat(meta,[ids[1],Number(ids[2]),p.v>=3?TIME_QUALITY[r[30]]:'LEGACY',received,delay],water);
}
function validEvent_(r,device) {return Array.isArray(r)&&r.length===7&&typeof r[0]==='string'&&new RegExp('^'+device+'-ota-[0-9a-f]{8}-[1-9][0-9]{0,9}$').test(r[0])&&validTime_(r[1])&&validTime_(r[2])&&uint_(r[3])&&uint_(r[4])&&r[4]>0&&r[0].endsWith('-'+r[4])&&[1,2,3].includes(r[5])&&Number.isInteger(r[6])&&r[6]>=-2147483648&&r[6]<=2147483647;}
function append_(s,rows,width){if(!rows.length)return;const last=s.getLastRow(),end=last+rows.length;if(end>s.getMaxRows())s.insertRowsAfter(s.getMaxRows(),Math.max(1000,end-s.getMaxRows()));s.getRange(last+1,1,rows.length,width).setValues(rows);SpreadsheetApp.flush();}
function receiveEvent_(ss,p){
  const s=ss.getSheetByName('Events');if(!s||JSON.stringify(s.getRange(1,1,1,EVENT_HEADERS.length).getValues()[0])!==JSON.stringify(EVENT_HEADERS))return reply_('ERR:setup');
  const [id,started,finished,source,target,outcome,error]=p.event,received=new Date().toISOString();
  const rows=[];if(started)rows.push([id+'-begin',started,received,p.device,source||'',target,'OTA_MAINTENANCE','OTA_MAINTENANCE_BEGIN','']);
  rows.push([id+'-end',finished,received,p.device,outcome===1?target:(outcome===3?target:source||''),target,outcome===1?'MANUAL':'OTA_FAILED',['','OTA_BOOT_PASS','OTA_FAILED','OTA_BOOT_FAIL'][outcome],error]);
  const last=s.getLastRow();const fresh=rows.filter(r=>last<2||!s.getRange(2,1,last-1,1).createTextFinder(r[0]).matchEntireCell(true).findNext());
  append_(s,fresh,EVENT_HEADERS.length);return reply_('OK:'+id+':1');
}
function doPost(e) {
  try {
    const body=e&&e.postData&&e.postData.contents;if(typeof body!=='string'||body.length>8192)return reply_('ERR:body');
    const p=JSON.parse(body),props=PropertiesService.getScriptProperties();
    if(!p||!equalKey_(p.key,props.getProperty('SUELO_KEY')))return reply_('ERR:auth');
    const isSup=p.device==='SUP1',isPmon=p.device==='PMON';
    if(isSup?![3,4].includes(p.v):isPmon?p.v!==3:(![1,2,3,5].includes(p.v)||!DEVICES.includes(p.device)))return reply_('ERR:schema');
    const isEvent=p.v===2&&Object.prototype.hasOwnProperty.call(p,'event');
    if(isEvent){if(p.rows!==undefined||!validEvent_(p.event,p.device))return reply_('ERR:schema');}
    else {
      if(!Array.isArray(p.rows)||p.rows.length<1||p.rows.length>5)return reply_('ERR:schema');
      if(p.v===1){if(!p.rows.every(r=>validRow_(r,p.device)))return reply_('ERR:schema');}
      else if(p.v===4){if(!isSup||!p.rows.some(r=>Array.isArray(r)&&r[26]===10)||!p.rows.every(r=>Array.isArray(r)&&(r[26]===10?validEquipmentRow_(r):validSupRow_(r))))return reply_('ERR:schema');}
      else if(p.v===5){if(isSup||isPmon||!p.rows.some(r=>Array.isArray(r)&&r[29]>=81801)||!p.rows.every(r=>validAwgWaterRow_(r,p.device)))return reply_('ERR:schema');}
      else if(p.v===3){if(!p.rows.every(r=>isSup?validSupRow_(r):isPmon?validPmonRow_(r):validV3Row_(r,p.device)&&r[29]<81801))return reply_('ERR:schema');}
      else if(typeof p.firmware!=='string'||! /^[A-Za-z0-9][A-Za-z0-9._-]{0,38}$/.test(p.firmware)||!uint_(p.build)||!p.build||!p.rows.every(r=>Array.isArray(r)&&r.length===28&&validRow_(r.slice(0,26),p.device)&&Number.isInteger(r[26])&&r[26]>=0&&r[26]<SYSTEM_STATES.length&&Number.isInteger(r[27])&&r[27]>=0&&r[27]<OTA_STATES.length))return reply_('ERR:schema');
      if(new Set(p.rows.map(r=>r[0])).size!==p.rows.length)return reply_('ERR:duplicate_in_batch');
    }
    const lock=LockService.getScriptLock();if(!lock.tryLock(10000))return reply_('ERR:busy');
    try {
      const ss=SpreadsheetApp.openById(props.getProperty('SUELO_SHEET_ID'));if(isEvent)return receiveEvent_(ss,p);
      if(p.v===4){
        for(const equipment of [false,true]){
          const batch=p.rows.filter(r=>(r[26]===10)===equipment);if(!batch.length)continue;
          const headers=equipment?EQUIPMENT_HEADERS:SUP_HEADERS,s=ss.getSheetByName(equipment?'Equipment':'SUP1');
          if(!s||JSON.stringify(s.getRange(1,1,1,headers.length).getValues()[0])!==JSON.stringify(headers))return reply_('ERR:setup');
          const last=s.getLastRow(),received=new Date().toISOString();
          const rows=batch.filter(r=>last<2||!s.getRange(2,1,last-1,1).createTextFinder(r[0]).matchEntireCell(true).findNext()).map(r=>equipment?equipmentRow_(r,received):supRow_(r,received));
          append_(s,rows,headers.length);
        }
        return reply_('OK:'+p.rows[p.rows.length-1][0]+':'+p.rows.length);
      }
      const s=ss.getSheetByName(isPmon?'PowerMonitor':p.device);const ids=p.rows.map(r=>r[0]);
      const headers=isSup?SUP_HEADERS:isPmon?PMON_HEADERS:HEADERS;
      if(!s||JSON.stringify(s.getRange(1,1,1,headers.length).getValues()[0])!==JSON.stringify(headers))return reply_('ERR:setup');
      const last=s.getLastRow(),start=Math.max(2,last-99);
      // Fast recent window, then exact ID lookup across the complete device sheet.
      // A damaged/older SD checkpoint can replay records from any historical position.
      // Never infer delivery from timestamps or a maximum sequence number.
      const seen=new Set(last>=start?s.getRange(start,1,last-start+1,1).getValues().map(r=>r[0]):[]);
      const received=new Date().toISOString();
      const rows=p.rows.filter(r=>!seen.has(r[0])&&(last<2||!s.getRange(2,1,last-1,1).createTextFinder(r[0]).matchEntireCell(true).findNext())).map(r=>isSup?supRow_(r,received):isPmon?pmonRow_(r,received):firmwareRow_(r,p,received));
      append_(s,rows,headers.length);
      return reply_('OK:'+ids[ids.length-1]+':'+ids.length);
    } finally {lock.releaseLock();}
  } catch (_) {return reply_('ERR:server');}
}
function doGet(){return reply_('SUELO telemetry v7 (AWG v1/v2/v3/v5; SUP1 v3/v4; PMON v3)');}
