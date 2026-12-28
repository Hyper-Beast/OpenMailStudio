import {parseQuery} from './query.mjs';

// The picker configures the form; only non-empty values become OST predicates.
export const filters = [
  ['from','viewer_sender'],['to','viewer_to'],['cc','viewer_cc'],['subject','viewer_subject'],
  ['date','listDate','date'],['attachment','hasAttachment','bool'],['filename','attachmentName'],
  ['read','readStatus','read'],['flagged','listFlagged','bool'],['size','listSize','size'],
  ['expires','expiresDate','date'],['sent','sentDate','date'],['bcc','bcc'],
  ['sensitivity','sensitivity','sensitivity'],['modified','modifiedDate','date'],
  ['body','bodyKeywords'],['importance','listImportance','importance'],
];
export const defaultFields=filters.slice(0,7).map(([id])=>id);
export const sampleFields=new Set([...defaultFields,'body']);
export const filetimeEpochMs=11644473600000;
export const choices={
  bool:[['1','filterYes'],['0','filterNo']],read:[['1','readMail'],['0','listUnread']],
  importance:[['0','low'],['1','normalImportance'],['2','high']],
  sensitivity:[['0','normalImportance'],['1','personal'],['2','privateMail'],['3','confidential']],
};
export function keepFields(draft,fields) {
  return Object.fromEntries(Object.entries(draft).filter(([key])=>fields.some(id=>key===id || key===id+'Min' || key===id+'End')));
}
export function localDateBoundary(value,next,minYear=1602) {
  if(!/^\d{4}-\d\d-\d\d$/.test(value)) return NaN;
  const [y,m,d]=value.split('-').map(Number);
  const day=new Date(y,m-1,d);
  if(y<minYear || day.getFullYear()!==y || day.getMonth()!==m-1 || day.getDate()!==d) return NaN;
  // Midnight can be skipped by a time change. Do not carry 01:00 into the next day.
  return (next?new Date(y,m-1,d+1):day).getTime()+filetimeEpochMs;
}
export function compileFilters(draft) {
  const result={};
  for(const [id,,type] of filters) {
    if(type==='date' || type==='size') {
      for(const suffix of ['Min','End']) {
        const key=id+suffix,v=draft[key];
        if(!v) continue;
        const n=type==='date'?localDateBoundary(v,suffix==='End'):
          /^\d+$/.test(v) && Number(v)<=4194303 ? Number(v)*1024+Number(suffix==='End'):NaN;
        if(!Number.isSafeInteger(n)) return null;
        result[key]=n;
      }
      if(result[id+'Min']>=result[id+'End']) return null;
    } else {
      const v=(draft[id]??'').trim();
      if(!v) continue;
      if(type) {
        if(!choices[type].some(([code])=>code===v)) return null;
        result[id]=type==='bool' || type==='read'?v==='1':Number(v);
      } else {
        if(new TextEncoder().encode(v).length>256 || !parseQuery(v)) return null;
        result[id]=v;
      }
    }
  }
  return result;
}
