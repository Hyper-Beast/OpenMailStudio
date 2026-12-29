import {useState} from 'react';
import {Button,ProgressBar} from '@fluentui/react-components';
import {batchReason} from './mailSave.mjs';

function subject(item,t){
  return item.subject?.trim()||t('viewer_no_subject');
}
function label(item,t){
  return [item.folder,subject(item,t),'ID '+item.nid].filter(Boolean).join(' · ');
}
export function BatchProgress({progress,t,cancel}){
  const {total,saved,skipped,item,format}=progress;
  const done=progress.done??saved+skipped;
  const [stopping,setStopping]=useState(false);
  return <div className="batch-progress">
    <div className="batch-caption">
      <strong>{format.toUpperCase()} · {t('batchProcessed',done,total)}</strong>
      <strong>{Math.floor(100*done/total)}%</strong>
    </div>
    <ProgressBar thickness="large" value={done} max={total} aria-label={t('batchProcessed',done,total)}/>
    {!progress.merged&&<div className="batch-caption">
      <span>{t('batchCounts',saved,skipped)}</span>
      {cancel&&item&&<Button size="small" disabled={stopping} onClick={()=>{setStopping(true);cancel();}}>{t('cancelMailSave')}</Button>}
    </div>}
    {item&&<div className="batch-current" title={label(item,t)}><bdi>{label(item,t)}</bdi></div>}
  </div>;
}

const pageSize=10;
function Messages({items,t}){
  const [page,setPage]=useState(0);
  const start=page*pageSize,end=Math.min(start+pageSize,items.length);
  return <>
    <ul>{items.slice(start,end).map((item,i)=><li key={i}>
      {item.folder&&<small><bdi>{item.folder}</bdi> / </small>}
      <bdi>{subject(item,t)}</bdi> <small dir="ltr">ID {item.nid}</small>
    </li>)}</ul>
    {items.length>pageSize&&<div className="batch-pages">
      <Button size="small" disabled={!page} onClick={()=>setPage(page-1)}>{t('previous')}</Button>
      <span>{start+1}–{end} / {items.length}</span>
      <Button size="small" disabled={end===items.length} onClick={()=>setPage(page+1)}>{t('next')}</Button>
    </div>}
  </>;
}
function diagnostic(code){
  return /^[a-zA-Z0-9_.-]{1,128}$/.test(code||'')?code:'';
}
function Reason({code,format,t}){
  return <div className="batch-reason">{t(batchReason(code,format))}
    {diagnostic(code)&&<details><summary>{t('mailFailureDetails')}</summary><code>{code}</code></details>}
  </div>;
}
function CopyFailures({log,t}){
  const [state,setState]=useState('batchCopy');
  async function copy(){
    const lines=[];
    const append=(code,items)=>{
      lines.push(t(batchReason(code,log.format))+' '+diagnostic(code));
      for(const item of items)lines.push('• '+label(item,t).replace(/[\x00-\x1f\x7f]/g,' '));
    };
    if(log.stop)append(log.stop.code,log.stop.item?[log.stop.item]:[]);
    for(const [code,items] of log.failures)append(code,items);
    try {await navigator.clipboard.writeText(lines.join('\r\n'));setState('batchCopied');}
    catch {setState('batchCopyFailed');}
  }
  return <Button size="small" onClick={copy}>{t(state)}</Button>;
}
export function BatchResult({value,t}){
  const log=value.batchLog;
  const {stop,failures,warnings,format,reportError}=log;
  return <div className="batch-result">
    {(stop||value.skipped>0)&&<div className="batch-caption">
      {!!value.skipped&&<strong>{t('skippedCount',value.skipped)}</strong>}
      {(stop?.item||value.skipped>0)&&<CopyFailures log={log} t={t}/>}
    </div>}
    {stop&&<section>
      <Reason code={stop.code} format={format} t={t}/>
      {stop.item&&<Messages items={[stop.item]} t={t}/>}
    </section>}
    {[...failures].map(([code,items])=><section key={code}>
      <Reason code={code} format={format} t={t}/>
      <Messages items={items} t={t}/>
    </section>)}
    {reportError&&reportError!==stop?.code&&<Reason code={reportError} format={format} t={t}/>}
    {value.failureReport&&<div>{t('exportFailureReport')} <bdi>{value.failureReport}</bdi></div>}
    {log.withNotes>0&&<details className="batch-notes">
      <summary>{t('batchNotes',log.withNotes)}</summary>
      {[...warnings].map(([key,items])=><details key={key}>
        <summary>{t(key)} ({items.length})</summary>
        <Messages items={items} t={t}/>
      </details>)}
    </details>}
  </div>;
}
