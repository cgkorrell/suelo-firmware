// SUELO telemetry receiver v1. Install in a spreadsheet-bound Apps Script project.
const HEADERS = ['record_id','utc','uptime_ms','sht_inlet_c','sht_inlet_rh','sht_outlet_c','sht_outlet_rh','inlet_dew_point_c','evap_inlet_c','comp_outlet_c','earth_tube_outlet_c','earth_tube_inlet_c','earth_tube_60_c','earth_tube_120_c','hx_raw','hx_grams','zaf_power','zaf_relay_reported','zaf_inhibit','zaf_lockout','zaf_permission','zaf_fan_code','zaf_status_age_ms','external_pwm_duty','free_heap_bytes','min_heap_bytes'];
const DEVICES = ['AWG1','AWG2'];
function setup() {
  const ss = SpreadsheetApp.getActiveSpreadsheet();
  if (!ss) throw Error('Run setup from the spreadsheet-bound editor');
  const props = PropertiesService.getScriptProperties();
  if (!/^[0-9a-f]{64}$/.test(props.getProperty('SUELO_KEY') || '')) throw Error('Set SUELO_KEY in Script properties first');
  for (const name of DEVICES) {
    const s = ss.getSheetByName(name) || ss.insertSheet(name);
    if (s.getMaxColumns() < HEADERS.length) s.insertColumnsAfter(s.getMaxColumns(), HEADERS.length-s.getMaxColumns());
    if (!s.getLastRow()) s.getRange(1,1,1,HEADERS.length).setValues([HEADERS]);
    else if (JSON.stringify(s.getRange(1,1,1,HEADERS.length).getValues()[0]) !== JSON.stringify(HEADERS)) throw Error('Header mismatch: '+name);
    s.setFrozenRows(1);
    s.getRange(1,1,1,HEADERS.length).setFontWeight('bold');
    s.getRange('A:B').setNumberFormat('@');
  }
  for (const name of ['PowerMonitor','Events','Devices','Configuration','Experiments','Dashboard']) if (!ss.getSheetByName(name)) ss.insertSheet(name);
  props.setProperty('SUELO_SHEET_ID',ss.getId());
}
function reply_(s) { return ContentService.createTextOutput(s).setMimeType(ContentService.MimeType.TEXT); }
function equalKey_(a,b) {
  if (typeof a !== 'string' || typeof b !== 'string' || a.length !== 64 || b.length !== 64) return false;
  let diff=0;for(let i=0;i<64;i++)diff|=a.charCodeAt(i)^b.charCodeAt(i);return diff===0;
}
function validRow_(r,device) {
  return Array.isArray(r) && r.length===HEADERS.length && typeof r[0]==='string' && new RegExp('^'+device+'-[0-9a-f]{16}-[1-9][0-9]{0,9}$').test(r[0]) && typeof r[1]==='string' && /^20[0-9]{2}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z$/.test(r[1]) && Number.isFinite(Date.parse(r[1])) && Number.isInteger(r[2]) && r[2]>=0 && r[2]<=4294967295 && r.slice(3).every(v=>v===null||(typeof v==='number'&&Number.isFinite(v)));
}
function doPost(e) {
  try {
    const body=e&&e.postData&&e.postData.contents;if(typeof body!=='string'||body.length>8192)return reply_('ERR:body');
    const p=JSON.parse(body),props=PropertiesService.getScriptProperties();
    if(!p||!equalKey_(p.key,props.getProperty('SUELO_KEY')))return reply_('ERR:auth');
    if(p.v!==1||!DEVICES.includes(p.device)||!Array.isArray(p.rows)||p.rows.length<1||p.rows.length>5||!p.rows.every(r=>validRow_(r,p.device)))return reply_('ERR:schema');
    const ids=p.rows.map(r=>r[0]);if(new Set(ids).size!==ids.length)return reply_('ERR:duplicate_in_batch');
    const lock=LockService.getScriptLock();if(!lock.tryLock(10000))return reply_('ERR:busy');
    try {
      const s=SpreadsheetApp.openById(props.getProperty('SUELO_SHEET_ID')).getSheetByName(p.device);
      if(!s||JSON.stringify(s.getRange(1,1,1,HEADERS.length).getValues()[0])!==JSON.stringify(HEADERS))return reply_('ERR:setup');
      const last=s.getLastRow(),start=Math.max(2,last-99);
      // Each device has one FIFO sender. Retries can only concern the most recent batch.
      const seen=new Set(last>=start?s.getRange(start,1,last-start+1,1).getValues().map(r=>r[0]):[]);
      const rows=p.rows.filter(r=>!seen.has(r[0])).map(r=>r.map(v=>v===null?'':v));
      if(rows.length){const end=last+rows.length;if(end>s.getMaxRows())s.insertRowsAfter(s.getMaxRows(),Math.max(1000,end-s.getMaxRows()));s.getRange(last+1,1,rows.length,HEADERS.length).setValues(rows);SpreadsheetApp.flush();}
      return reply_('OK:'+ids[ids.length-1]+':'+ids.length);
    } finally {lock.releaseLock();}
  } catch (_) {return reply_('ERR:server');}
}
function doGet(){return reply_('SUELO telemetry v1');}
