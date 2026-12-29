import {recordSupport,request} from './desktopBridge.js';
import {BATCH} from './mailWindow.mjs';
import {batchLog} from './batchMail.mjs';

async function inListOrder(model,items) {
  const {epoch,total,applied}=model,byIndex=new Map();
  const live=()=>model.epoch===epoch && !!model.notify;
  function collect(offset,rows){
    rows.forEach((row,i)=>{if(items.has(row.nid))byIndex.set(offset+i,row.nid);});
  }
  const seen=new Set();
  for(const [offset,rows] of model.pages){collect(offset,rows);seen.add(offset);}
  for(let offset=0;offset<total && byIndex.size<items.size;offset+=BATCH){
    if(seen.has(offset))continue;
    const page=await model.page(offset,live,applied,total);
    if(!page)throw Error('stale_session');collect(offset,page.items);
  }
  if(!live() || byIndex.size!==items.size)throw Error('stale_session');
  return [...byIndex].sort((a,b)=>a[0]-b[0]).map(([,nid])=>[nid,items.get(nid)]);
}

let active=false;
export async function savePdf({session,items,mode,lang,t,notify,model,name}) {
  if(active){notify({key:'viewer_busy',level:'alert'});return;}
  active=true;
  let job,root,saved=0,failedSubject='',firstCode='',showAttachmentNotice=false;
  const warnings=new Set(),errors=[];
  const log=batchLog(items.size,'pdf');
  let current;
  try {
    const list=mode==='merged' && model?await inListOrder(model,items):[...items];
    const grant=await request('pdf_begin',{session,count:list.length,mode,
      subject:Array.from((mode==='single'?list[0][1]:name)||'OpenMailStudio').slice(0,200).join('')});
    if(grant.status==='dismissed'){notify(null);return;}
    job=grant.id;
    const call=async(op,fields={})=>(await request('pdf_'+op,{session,job,...fields})).data;
    const {printMessage,printBudget}=await import('./pdfDocument.js');
    root=document.createElement('main');root.id='mail-pdf';root.lang=lang;
    document.body.append(root);
    let budget=printBudget();
    async function write(){await document.fonts.ready;document.body.classList.add('printing-mail');
      try {
        const result=await call('write');
        if(result.showAttachmentNotice)showAttachmentNotice=true;
      } finally {document.body.classList.remove('printing-mail');}}
    for(let i=0;i<list.length;i++) {
      const [nid,subject]=list[i];failedSubject=subject||t('viewer_no_subject');
      current={nid,subject};
      notify({key:'pdfPreparing',args:[i+1,list.length],progress:mode==='single'?undefined:
        {item:current,total:list.length,saved,skipped:errors.length,format:'pdf',merged:mode==='merged',done:i}});
      try {
        const {sheet,notes}=await printMessage(call,nid,lang,t,budget);root.append(sheet);
        if(mode!=='merged'){await write();++saved;}
        log.saved(current,[...notes]);
        for(const note of notes)warnings.add(note);
      }catch(e){
        // A bad item or existing file can be skipped. The destination is shared by the batch.
        if(mode!=='separate' || /stale|source_changed|canceled|worker_failed/.test(e.message) ||
          ['output.disk_full','export.destination_changed','pdf.write','pdf.publish'].includes(e.message))throw e;
        firstCode||=e.message;errors.push(failedSubject);log.skip(current,e.message);
      }finally {if(mode!=='merged'){root.replaceChildren();budget=printBudget();}}
    }
    current=undefined;
    if(mode==='merged'){await write();saved=list.length;}
    notify({key:mode==='single'?'pdfSaved':'batchMailResult',args:[saved,list.length],showAttachmentNotice,
      notices:[...warnings],level:errors.length?'alert':warnings.size?'warning':'status',
      subject:errors.slice(0,12).join(' · '),code:firstCode||undefined,
      batchLog:mode==='single'?undefined:log.result().batchLog});
  }catch(e) {
    const code=e.message,key=/exists/.test(code)?'attachmentExists':code==='pdf.limit'?'pdfLimit':
      /stale|source_changed/.test(code)?'viewer_source_changed':code==='busy'?'viewer_busy':'pdfFailed';
    const notices=saved?[...warnings]:[];
    if(code==='output.disk_full')notices.push('mailDiskFull');
    notify({key,args:[saved,items.size],subject:failedSubject,code,level:'alert',showAttachmentNotice,notices,
      batchLog:mode==='separate'&&job?log.result({code,item:current}).batchLog:undefined,skipped:errors.length});
  }finally {
    document.body.classList.remove('printing-mail');root?.remove();
    if(job)await request('pdf_end',{session,job}).catch(()=>{});
    active=false;
    recordSupport('mail',saved);
  }
}
