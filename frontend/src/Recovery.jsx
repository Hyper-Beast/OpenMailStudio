import {useCallback,useEffect,useMemo,useRef,useState} from 'react';
import {Button,FluentProvider,ProgressBar,webLightTheme} from '@fluentui/react-components';
import {ArrowLeft20Regular,FolderOpen24Regular,Save20Regular,Search20Regular,ShieldCheckmark20Regular} from '@fluentui/react-icons';
import {finishRepairPrompt,onSession,recordSupport,request} from './desktopBridge.js';
import {SupportReminder} from './Support.jsx';
import {FileNotifications} from './FileNotifications.jsx';
import {RecoveryPrompt} from './RecoveryPrompt.jsx';
import {useMailLayout} from './useMailLayout.js';
import {mailSaveFailure} from './mailSave.mjs';
import {resolveLanguage,translate} from './locale.mjs';
import {WorkspaceHints} from './WorkspaceHints.jsx';
import mark from '../../resources/OpenMailStudio/about-128.png';

const scanSteps=['scanReadFile','scanLocateIndex','scanWalkIndex','scanCheckBlocks','scanCheckMail'];
function ScanStatus({progress,lang,t}) {
  const {step=1,completed=0,total=0}=progress??{};
  // Each of five stages owns one fifth of the bar; its fraction comes only
  // from measured work. The result, not a heartbeat, signals completion.
  const percent=Math.min(99,Math.floor(100*((step-1)+(total?completed/total:0))/scanSteps.length));
  const displayed=(percent/100).toLocaleString(lang,{style:'percent'});
  const bytes=step<=2, divisor=bytes?(total>=2**30?2**30:2**20):1;
  const num=n=>(n/divisor).toLocaleString(lang,{maximumFractionDigits:bytes?2:0});
  return <section className="convert-status" role="status">
    <strong>{step}/{scanSteps.length} · {t(scanSteps[step-1])}</strong>
    <div className="recovery-save-count" aria-live="off"><span>{total>0 &&
      (num(completed)+' / '+num(total)+(bytes?(divisor===2**30?' GiB':' MiB'):''))}</span><span>{displayed}</span></div>
    <ProgressBar thickness="large" aria-label={t('recoveryScanning')} max={100} value={percent}/></section>;
}

const reviewReasons={bit:'reviewBit',link:'reviewLink',index:'reviewIndex',body:'reviewBody',
  unreadable:'reviewUnreadable',write:'reviewWrite'};
const pageSize=12;
function Review({file,t,lang,busy}) {
  const [open,setOpen]=useState(false),[start,setStart]=useState(0);
  const [page,setPage]=useState(null),[failed,setFailed]=useState(false);
  const total=file.review_count,session=file.session;
  const end=Math.min(start+pageSize,total);
  const number=n=>n.toLocaleString(lang);
  const list=useRef(null);
  useEffect(()=>{
    if(!open)return;
    let live=true;
    setPage(null);setFailed(false);
    request('review_page',{session,offset:start,count:pageSize}).then(r=>{
      if(!live)return;
      const data=r.data;
      if(r.session!==session||data.offset!==start||data.total!==total||data.items.length!==end-start)
        throw new Error('stale');
      setPage(data);
    }).catch(()=>{if(live)setFailed(true);});
    return ()=>{live=false;};
  },[open,start,end,session,total]);
  const ready=page?.offset===start;
  useEffect(()=>{
    if(open&&ready&&list.current){
      list.current.scrollTop=0;
      list.current.closest('details').scrollIntoView({block:'nearest'});
    }
  },[open,ready,page]);
  return <details className="recovery-review" onToggle={e=>setOpen(e.currentTarget.open)}>
    <summary>{t('recoveryReview')} ({number(total)})</summary>
    {open&&<>
      {total>pageSize&&<div className="review-nav">
        <Button size="small" disabled={busy||!start||(!ready&&!failed)} onClick={()=>setStart(start-pageSize)}>{t('previous')}</Button>
        <span aria-live="polite">{number(start+1)}–{number(end)} / {number(total)}</span>
        <Button size="small" disabled={busy||end===total||(!ready&&!failed)} onClick={()=>setStart(end)}>{t('next')}</Button>
      </div>}
      {failed?<p role="alert">{t('reviewError')}</p>:!ready?<p role="status">{t('viewer_loading')}</p>:
        <ul ref={list} tabIndex={0} aria-label={t('recoveryReview')}>{page.items.map(({nid,subject,reason})=>
          <li key={nid} data-skipped={reason==='unreadable'||reason==='write'}>
            <bdi>{subject?.trim()||t('viewer_no_subject')}</bdi>
            <div><strong>{t(reviewReasons[reason])}</strong><code dir="ltr">NID 0x{nid.toString(16)}</code></div>
          </li>)}</ul>}
    </>}
  </details>;
}

function Preview({Mailbox,file,t,lang,notifyFiles,back}) {
  const layout=useMailLayout();
  return <div className="app desktop recovery-preview" style={layout.style}>
    <header><button autoFocus onClick={back}><ArrowLeft20Regular/>{t('scanResults')}</button>
      <strong data-hint={t('recoverySourceName',file.name)}>{t('recoverySourceName',file.name)}</strong><small>{t('viewer_readonly')}</small></header>
    <div ref={layout.stage} className="module-stage"><Mailbox {...{file,layout,t,lang,notifyFiles}}
      recoveryPreview module="mail"/></div>
  </div>;
}

export function Recovery({Mailbox,problem}) {
  const [info,setInfo]=useState(null),[file,setFile]=useState(null),[preview,setPreview]=useState(false);
  const [action,setAction]=useState(''),[progress,setProgress]=useState(null),[error,setError]=useState('');
  const [saved,setSaved]=useState(null),[notice,notifyFiles]=useState(null);
  const [space,setSpace]=useState(null);
  const [mode,setMode]=useState('strict'),[partial,setPartial]=useState(false);
  const ost=/\.ost$/i.test(info?.source||''),advanced=mode!=='strict';
  function changeOptions(next,keep) {
    setFile(null);setSaved(null);setSpace(null);setPreview(false);setProgress(null);setError('');
    notifyFiles(null);setMode(next);setPartial(keep);
  }
  const active=useRef(null),revision=useRef(0),previewButton=useRef(null);
  const startedRevision=useRef(0);
  const lang=info?.lang||resolveLanguage(navigator.languages),t=useMemo(()=>translate(lang),[lang]);
  useEffect(()=>{document.documentElement.lang=lang;},[lang]);
  useEffect(()=>{
    function reset() {
      active.current=null;setAction('');setProgress(null);setFile(null);setPreview(false);
      setSaved(null);setSpace(null);notifyFiles(null);setError('');
    }
    function source(d) {
      if(d.revision<revision.current)return;
      if(d.revision!==revision.current){
        reset();revision.current=d.revision;
        setMode(m=>d.start_scan?'strict':m==='strict' && /\.ost$/i.test(d.source)?'deep':m);
        setPartial(false);
      }
      setInfo(d);
    }
    const off=onSession((reason,data)=>{
      if(reason==='close_busy')notifyFiles({key:'viewer_busy',level:'warning'});
      if(reason==='recovery_source')source(data);
      if(reason==='worker_failed'||reason==='source_changed'){reset();setError(problem(reason));}
    });
    let live=true;
    request('recovery_info').then(r=>{if(live)source(r.data);}).catch(e=>{if(live)setError(problem(e.message));});
    return ()=>{live=false;off();};
  },[problem]);
  const run=useCallback(async op=>{
    if(!info || active.current)return;
    const ticket=Symbol();active.current=ticket;setAction(op);setError('');notifyFiles(null);
    try {
      if(op==='pick') {
        await request('recovery_pick',{revision:info.revision});
      } else if(op==='scan') {
        setFile(null);setSaved(null);setProgress(null);
        const options=advanced?{recovery_mode:mode,keep_partial:partial}:{};
        const r=await request('recovery_scan',{revision:info.revision,...options},d=>{if(active.current===ticket)setProgress(d);});
        if(active.current===ticket)setFile({...r.data,session:r.session,kind:r.data.source_kind,total:r.data.folders});
      } else if(op==='view') {
        await request('view_rebuilt',{session:saved.session,ticket:saved.ticket});
        if(active.current===ticket){setSaved(null);finishRepairPrompt();}
      } else {
        const retry=op==='retry';
        setSpace(null);setSaved(null);setProgress(null);
        const r=await request(retry?'retry_pst_space':'rebuild_pst',{session:file.session,...(retry?{ticket:space.ticket}:{})},d=>{if(active.current===ticket)setProgress(d);});
        if(active.current===ticket && r.status==='ok'){
          setSaved({path:r.data.destination,ticket:r.id,session:file.session});
          recordSupport('pst');
        }
      }
    } catch(e) {
      if(active.current===ticket && e.space?.ticket)setSpace(e.space);
      else if(active.current===ticket && e.message!=='canceled' && e.message!=='browse.canceled')
        setError(op==='save'||op==='retry'?(e.message==='recovery.space_query'?'spaceQueryFailed':mailSaveFailure(e.message).key):e.message==='invalid_source'?'chooseRecoveryPst':problem(e.message,e.kind));
    } finally {
      if(active.current===ticket){active.current=null;setAction('');setProgress(null);}
    }
  },[info,saved,file,space,problem,mode,advanced,partial]);
  useEffect(()=>{
    if(info?.start_scan && startedRevision.current!==info.revision){
      startedRevision.current=info.revision;
      run('scan');
    }
  },[info,run]);
  function cancel() {
    const cmd=action==='save'||action==='retry'?request('cancel_mail_save',{session:file.session}):request('recovery_cancel',{revision:info.revision});
    cmd.catch(e=>setError(problem(e.message)));
  }
  const stats=file?.recovery,scanning=action==='scan',saving=action==='save'||action==='retry';
  const spaceSize=n=>n>=2**30?(n/2**30).toLocaleString(lang,{maximumFractionDigits:2})+' GiB':(n/2**20).toLocaleString(lang,{maximumFractionDigits:2})+' MiB';
  const offerPreview=advanced || !info?.from_mailbox;
  const savingFile=saving && !!progress, counting=savingFile && progress.phase==='messages';
  const saveCount=counting?t('recoveryWriteCount',progress.completed.toLocaleString(lang),progress.total.toLocaleString(lang)):'';
  return <FluentProvider theme={webLightTheme}><WorkspaceHints/><FileNotifications value={notice} t={t}/>
    <SupportReminder lang={lang} t={t} blocked={!!(action||saved||space)}/>
    {space && <RecoveryPrompt title={t('spaceWarning')} name={space.destination}
      question={t('spaceEstimate',spaceSize(space.estimated),spaceSize(space.available))}
      cancel={t('dialogCancel')} confirm={t('trySave')} dismiss={()=>setSpace(null)} accept={()=>run('retry')}/>}
    {saved && <RecoveryPrompt title={t('rebuiltPst')} name={saved.path} question={t('viewRebuiltQuestion')}
      cancel={t('notNow')} confirm={t('viewRebuilt')} busy={action==='view'} error={error && t(error)}
      dismiss={()=>{setSaved(null);setError('');finishRepairPrompt();}} accept={()=>run('view')}/>}
    {offerPreview && preview && file ? <Preview {...{Mailbox,file,t,lang,notifyFiles}} back={()=>{setPreview(false);requestAnimationFrame(()=>previewButton.current?.focus());}}/> :
    <main className="convert-page recovery-page">
      <header><img src={mark} width="48" height="48" alt=""/><div><small translate="no">OpenMailStudio</small>
        <h1>{t('pst_recovery')}</h1></div><span className="recovery-badge"><ShieldCheckmark20Regular/>{t('viewer_readonly')}</span></header>
      <fieldset className="recovery-modes" disabled={!!action||!!space||!!saved} aria-label={t('pst_recovery')}>
        {['strict','deep','deleted'].map((key,i)=><label key={key}>
          <input type="radio" name="mode" value={key} checked={mode===key} disabled={ost && key==='strict'}
            onChange={()=>changeOptions(key,false)}/>{t(['strictMode','deepMode','deletedMode'][i])}</label>)}
      </fieldset>
      <p className="recovery-scope">{t(mode==='strict'?'recoveryIntro':mode==='deep'?'deepHint':'deletedHint')}</p>
      <section className="convert-paths"><button data-pick="pst" data-hint={info?.source||undefined} disabled={!info||!!action} onClick={()=>run('pick')}>
        <span className="format-tag">{ost?'OST':info?.source?'PST':'PST / OST'}</span><span><small>{t('source')}</small>
        <strong>{info?.source?.split(/[\\/]/).pop()||t('chooseRecoveryPst')}</strong>
        {info?.source && <small className="recovery-path" dir="auto">{info.source}</small>}</span><FolderOpen24Regular/></button></section>
      {advanced && <label className="recovery-partial">
        <input type="checkbox" checked={partial} disabled={!!action||!!space||!!saved}
          onChange={e=>changeOptions(mode,e.target.checked)}/>{t('keepBody')}</label>}
      {scanning && <ScanStatus {...{progress,lang,t}}/>}
      {savingFile && <section className="convert-status recovery-save">
        <div role="status"><strong>{t(progress.phase==='finalize'?'recoveryFinalizing':'savingRecovery')}</strong></div>
        {counting && <div className="recovery-save-count"><span>{saveCount}</span>
          <span>{(Math.floor(100*progress.completed/progress.total)/100).toLocaleString(lang,{style:'percent'})}</span></div>}
        <ProgressBar thickness="large" aria-label={t('savingRecovery')} aria-valuetext={counting?saveCount:undefined}
          max={counting?progress.total:undefined} value={counting?progress.completed:undefined}/>
      </section>}
      {stats && !savingFile && <section className="recovery-results" aria-label={t('scanResults')}>
        <h2>{t('scanResults')}</h2><dl aria-live="polite">{['confirmed','ambiguous','unreadable'].map((k,i)=>
          <div key={k} data-warning={i>0 && stats[k]>0}><dt>{t([advanced?'recoverableMail':'confirmedMail','uncertainMail','unreadableMail'][i])}</dt><dd>{stats[k].toLocaleString(lang)}</dd></div>)}</dl>
        {advanced && stats.header_damaged && <p role="alert">{t('headerDamage')}</p>}
        {advanced && stats.reconstructed && <p role="alert">{t('reconstructedIndex')}</p>}
        {advanced && stats.corrected_bits>0 && <p role="alert">{t('recoveryBit',stats.corrected_bits)}</p>}
        {advanced && stats.repaired_attachments>0 && <p role="alert">{t('recoveryLink',stats.repaired_attachments)}</p>}
        {advanced && stats.partial>0 && <p role="alert">{t('partialCount',stats.partial)}</p>}
        {advanced && stats.unreadable>0 && !partial && <p>{t('reviewBodyHint')}</p>}
        {file.review_count>0 && <Review key={file.session} {...{file,t,lang}} busy={!!action}/>}
        {!advanced && stats.unreadable>0 && <p>{t('incompleteHint')}</p>}
        {(!stats.confirmed || (!advanced && offerPreview)) && <p>{t(stats.confirmed?'recoverySourceHint':'noRecoveryMail')}</p>}
        {stats.confirmed>0 && mode!=='deleted' && <p>{t('rebuildTreeScope')}</p>}
        <details><summary>{t('recoveryDetails')}</summary>
          {advanced && <p>{t('deepEvidence',stats.blocks,stats.detached,stats.conflicts)}</p>}
          <p>{t('recoveryPages',stats.ambiguous_pages,stats.missing_pages,stats.bad_blocks)}</p>
          {!advanced && <p>{t('rebuildContents')}</p>}</details>
      </section>}
      {!saved && error && <p role="alert">{t(error)}</p>}
      <footer>{scanning||saving?<button onClick={cancel}>{t('dialogCancel')}</button>:stats?<>
        {offerPreview && <button ref={previewButton} disabled={!stats.confirmed||!!action} onClick={()=>setPreview(true)}>{t('previewRecovery')}</button>}
        <button className="convert-primary" disabled={!stats.confirmed||!!action} onClick={()=>run('save')}><Save20Regular/>{t('rebuildPst')}</button></>:
        <button className="convert-primary" disabled={!info?.source||!!action} onClick={()=>run('scan')}><Search20Regular/>{t('startRecovery')}</button>}</footer>
    </main>}</FluentProvider>;
}
