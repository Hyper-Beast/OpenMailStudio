import {isItemExportFailure,mailSaveResult} from './mailSave.mjs';

// Keep one reference per affected message, even if several notices apply.
export function batchLog(total,format) {
  const failures=new Map(),warnings=new Map();
  let saved=0,skipped=0,withNotes=0,lastUpdate=-Infinity;
  function add(groups,key,item) {
    if(!groups.has(key))groups.set(key,[]);
    groups.get(key).push(item);
  }
  return {
    saved(item,notes=[]) {
      ++saved;
      if(notes.length)++withNotes;
      for(const key of notes)add(warnings,key,item);
    },
    skip(item,code) { ++skipped;add(failures,code,item); },
    progress(item,notify) {
      // Small messages may finish much faster than the UI can paint.
      const now=performance.now();
      if(now-lastUpdate<100 && saved+skipped<total)return;
      lastUpdate=now;
      notify({total,format,saved,skipped,item});
    },
    result(stop,reportError,failureReport) {
      const code=stop?.code||reportError||failures.keys().next().value;
      return {key:'batchMailResult',args:[saved,total],code,skipped,failureReport,
        notices:[...warnings.keys()],level:code?'alert':warnings.size?'warning':'status',
        batchLog:{format,failures,warnings,withNotes,stop,reportError}};
    },
  };
}

// Folder exports and multi-selection use the same per-message protocol.
export async function runMailBatch({request,session,total,format,tree=false,entries,canceled,progress,incomplete}) {
  const log=batchLog(total,format);
  const call=(op,fields)=>request(op,{session,...fields});
  const check=()=>{if(canceled())throw Error('canceled');};
  const grant=await call(tree?'folder_batch_begin':'batch_begin',{count:total,format});
  if(grant.status==='dismissed')return null;
  const batch=grant.id;
  let stop,reportError,failureReport,current;
  try {
    for await (const item of entries(call,batch,check)) {
      check();
      current=item;
      log.progress(item,progress);
      try {
        const {nid,subject}=item;
        if(/[\uD800-\uDFFF]/u.test(subject))throw Error('export.subject_encoding');
        const r=await call('batch_entry',{batch,nid,subject});
        log.saved(item,mailSaveResult(r)?.notices);
      } catch(e) {
        if(e.message!=='export.subject_encoding' && !/exists/.test(e.message) && !isItemExportFailure(e,format))throw e;
        log.skip(item,e.message);
      }
      current=undefined;
    }
    log.progress(null,progress);
  } catch(e) { stop={code:e.message,item:current}; }
  finally {
    try { failureReport=(await call('batch_end',{batch})).data?.failureReport; }
    catch(e) { reportError=e.message; }
  }
  return log.result(stop||(incomplete?{code:'browse.folder_incomplete'}:undefined),reportError,failureReport);
}
