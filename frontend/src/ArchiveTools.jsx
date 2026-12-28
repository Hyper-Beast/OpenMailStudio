import {Checkbox,ProgressBar} from '@fluentui/react-components';
import {SizeField} from './SizeField.jsx';
import {memo,useId,useMemo,useState,useRef,useEffect,useLayoutEffect} from 'react';
import {ArrowSplit20Regular,ArrowJoin20Regular,MailArrowForward20Regular,Toolbox24Regular,
  Calendar20Regular,CalendarMonth20Regular,CalendarWeekStart20Regular,Folder20Regular,
  HardDrive20Regular,Document20Regular,FolderOpen20Regular,Dismiss20Regular,
  ArrowRight20Regular,ArrowLeft20Regular,CheckmarkCircle20Filled,ShieldCheckmark20Regular,
  Add20Regular,DocumentArrowDown20Regular,Info16Regular} from '@fluentui/react-icons';
import {languages} from './locale.mjs';
import {archiveStrings} from './archiveStrings.mjs';
import {request} from './desktopBridge.js';
import './archive.css';
import {DateField} from './DateField.jsx';

const defaults={mode:'year',all:false,children:true,folders:[],sender:'',query:'',from:'',until:'',bytes:1024**3};
const send=async(action,fields={})=>(await request('archive',{action,...fields})).data;
export function ArchiveLaunch({lang,disabled,open}){
  const i=languages.indexOf(lang);
  return <button data-launch="archive" disabled={disabled} onClick={open} aria-haspopup="dialog"
    aria-description={archiveStrings.detail[i]}>
    <Toolbox24Regular aria-hidden="true"/>
    <small aria-hidden="true">{archiveStrings.detail[i]}</small>
    <strong>{archiveStrings.title[i]}</strong>
  </button>;
}
const tools=[['split',ArrowSplit20Regular],['merge',ArrowJoin20Regular],['select',MailArrowForward20Regular]];
const strategies=[['year',Calendar20Regular],['month',CalendarMonth20Regular],
  ['range',CalendarWeekStart20Regular],['folder',Folder20Regular],['size',HardDrive20Regular]];
function fileSize(bytes,lang){
  const n=Number(bytes),power=n>=2**40?4:n>=2**30?3:n>=2**20?2:1;
  return (n/1024**power).toLocaleString(lang,{maximumFractionDigits:2})+' '+['B','KiB','MiB','GiB','TiB'][power];
}
const errorNames={'archive.limit':'limit','resume.missing':'missing','catalog.changed':'changed','plan.changed':'changed',
  'archive.changed':'changed','workspace.identity':'changed','search.pending':'pending',report:'reportError',space:'low',
  'selection.unreadable':'unreadable','volume.busy':'busy','archive.scratch':'io','archive.io':'io',
  'archive.preview_limit':'reduce',request_limit:'reduce','FileWriter.write':'io','FileWriter.resize':'io',
  'browse.canceled':'canceled','archive.named_capacity':'unsupported','output.filename':'invalidName',
  destination:'invalidName','DirectoryPin.path':'io','DirectoryPin.open':'io','output.path':'io'};

function Paged({rows,render}){
  const [offset,move]=useState(0);
  const length=rows.length,start=offset<length?offset:0;
  return <>
    {length>64&&<div className="archive-pages">
      <button disabled={!start} onClick={()=>move(start-64)}>‹</button>
      {start+1}–{Math.min(start+64,length)} / {length}
      <button disabled={start+64>=length} onClick={()=>move(start+64)}>›</button>
    </div>}
    <section key={start}>{rows.slice(start,start+64).map((row,i)=>render(row,start+i))}</section>
  </>;
}

const FolderPath=memo(function FolderPath({f,paths,lang}){
  const parts=[],seen=new Set([f.nid]),name=f.name||archiveStrings.folder[languages.indexOf(lang)];
  for(let parent=paths.get(f.parent);parent&&!seen.has(parent.nid);parent=paths.get(parent.parent)){
    seen.add(parent.nid);
    if(parent.name)parts.push(parent.name);
  }
  const prefix=parts.length?parts.reverse().join(' / ')+' / ':'';
  return <>
    <bdi data-hint={prefix+name+' (#'+f.nid+')'}>{prefix}<strong>{name}</strong></bdi>
    <small>{f.normal?.toLocaleString(lang)}</small>
  </>;
});

export function ArchiveTools({lang,t,close}){
  const queryId=useId();
  const text=k=>archiveStrings[k]?.[languages.indexOf(lang)]??k;
  const [cfg,set]=useState(defaults),[files,show]=useState({paths:[]}),[resume,restore]=useState(false);
  const [folders,tree]=useState([]),[result,display]=useState(null),[busy,wait]=useState(false);
  const [hideEmpty,setHideEmpty]=useState(true);
  const [confirmedOnly,acknowledge]=useState(false);
  const cancel=useRef(false),dialog=useRef(),content=useRef();
  useLayoutEffect(()=>{
    const panel=dialog.current;
    panel.showModal();
    return ()=>panel.close();
  },[]);
  const merge=cfg.mode==='merge',select=cfg.mode==='select';
  const update=patch=>{set(old=>({...old,...patch}));display(null);};
  async function act(action,mode=cfg.mode){
    if(busy)return;
    if(action!=='execute')acknowledge(false);
    wait(true);cancel.current=false;
    try{
      const options=cfg.all?{...cfg,folders:[]}:cfg;
      let data=await send(action,{mode,...(action==='preview'?{options,resume}:{}),digest:result?.digest,
        confirmedOnly:action==='execute'&&!!result?.uncertain&&confirmedOnly});
      if(action==='report')return;
      if(data.paths){
        show(data);display(null);
        if(action==='reset'){tree([]);set({...defaults,mode});restore(false);setHideEmpty(true);}
        if(action!=='source'||!select||!data.paths.length)return;
        tree([]);update({complete:false,folders:[],all:false});
        action='folders';
        data=await send(action,{options:{mode:'select'}});
      }
      while(data.event==='progress'){
        display(data);
        await new Promise(resolve=>setTimeout(resolve,150));
        data=await send(cancel.current?'cancel':'poll');
      }
      if(action==='folders'&&data.exit===0){
        tree(data.folders);update({snapshot:data.sources[0].hash,complete:true});
      }else display({...data,action});
    }catch(e){display({error:e.message,exit:1});}
    finally{wait(false);}
  }
  const checkbox=(key,label=text(key))=><label className="archive-check"><Checkbox checked={!!cfg[key]} onChange={e=>update({[key]:e.target.checked})}/>{label}</label>;
  const changeType=mode=>act('reset',mode);
  const r=result;
  const dateRange=select||cfg.mode==='range';
  const calendar=dateRange||['year','month'].includes(cfg.mode);
  const dateFormat=useMemo(()=>new Intl.DateTimeFormat(lang,{dateStyle:'medium'}),[lang]);
  const zone=r?.timeZone||dateFormat.resolvedOptions().timeZone;
  const clock=calendar&&<small data-hint={zone}>{text('localTime')}{dateRange&&' · '+text('inclusive')}</small>;
  const reason=r?.error&&(errorNames[r.error]||r.error);
  const paths=useMemo(()=>new Map(folders.map(f=>[f.nid,f])),[folders]);
  const selectedFolders=useMemo(()=>new Set(cfg.folders),[cfg.folders]);
  const visibleFolders=useMemo(()=>hideEmpty?folders.filter(f=>selectedFolders.has(f.nid)||
    (f.mail_visible!==false && f.normal!==0)):folders,[folders,selectedFolders,hideEmpty]);
  const folderPage=useMemo(()=><Paged key={String(hideEmpty)} rows={visibleFolders} render={f=>
    <label key={f.nid}>
      <Checkbox checked={selectedFolders.has(f.nid)} onChange={e=>{
        const checked=e.target.checked;
        set(old=>({...old,folders:checked?[...old.folders,f.nid]:old.folders.filter(n=>n!==f.nid)}));
        display(null);
      }}/>
      <FolderPath f={f} paths={paths} lang={lang}/>
    </label>}/>,[hideEmpty,visibleFolders,selectedFolders,paths,lang]);
  const state=r?.exit===4?'canceled':r?.exit===3||r?.exit&&r?.completed?'partial':r?.exit?'failed':r?.action==='execute'?'done':'';
  const ready=files.output&&files.paths.length>=(merge?2:1)&&(!select||cfg.complete&&(cfg.all||cfg.folders.length));
  const tool=merge?'merge':select?'select':'split';
  const confirmed=r?.action==='preview'&&r.exit===0;
  const reviewing=confirmed||r?.action==='execute'||r?.event==='progress'||!!r?.volumes;
  useEffect(()=>{content.current.scrollTop=0;},[tool,reviewing,state]);
  useEffect(()=>{
    if(reason&&!reviewing)content.current.querySelector('[role=alert]')?.scrollIntoView({block:'nearest'});
  },[r,reason,reviewing]);
  const fileField=source=>{
    const names=source?files.paths:files.output?[files.output]:[];
    const adding=source&&merge;
    const Icon=source?Document20Regular:FolderOpen20Regular;
    const placeholder=source?(select?'chooseOst':merge?'chooseMany':'choosePst'):'saveTo';
    return <div className="archive-field">
      <div className="archive-caption">
        <strong>{text(source?(merge?'inputFiles':'inputFile'):tool==='split'?'outputBase':'outputFile')}</strong>
        {adding&&!!names.length&&<button className="archive-link" onClick={()=>changeType(cfg.mode)}>{text('clear')}</button>}
      </div>
      {adding&&!!names.length&&<ol className="archive-files">{names.map((name,i)=><li key={i}>{name}</li>)}</ol>}
      <button className="archive-picker" data-hint={names[0]} onClick={()=>act(source?'source':'output')}
        aria-label={text(source?'source':'output')} aria-description={names.join(', ')||text(placeholder)}>
        {adding?<Add20Regular/>:<Icon/>}
        <span className={!adding&&names.length?'has-file':''}>
          {adding&&names.length>=2?text('selected')+' · '+names.length:!adding&&names[0]||text(placeholder)}
        </span>
        <b>{text(adding?'source':'browse')}</b>
      </button>
    </div>;
  };
  const pickingFolders=select&&!reviewing&&!!folders.length;
  return <dialog className="archive" data-select={pickingFolders} data-list={pickingFolders&&!cfg.all&&!!visibleFolders.length}
    ref={dialog} aria-label={text('title')} onCancel={e=>{e.preventDefault();if(!busy)close();}}>
    <header><span className="archive-badge"><Toolbox24Regular/></span><strong>{text('title')}</strong>
      <span className="archive-safe"><ShieldCheckmark20Regular/>{text('newFile')}</span>
      <button disabled={busy} onClick={close} aria-label={t('dialogCancel')}><Dismiss20Regular/></button></header>
    <nav className="archive-tabs">{tools.map(([key,Icon])=><button key={key} disabled={busy} aria-pressed={tool===key}
      onClick={()=>tool!==key&&changeType(key==='split'?'year':key)}><Icon/>{text(key)}</button>)}</nav>
    <div className="archive-content" ref={content}>
    {!reviewing&&<fieldset disabled={busy}>
      {fileField(true)}
      {pickingFolders&&fileField(false)}
      {tool==='split'&&<div className="archive-field">
        <div className="archive-caption"><strong>{text('splitBy')}</strong>{!dateRange&&clock}</div>
        <div className="archive-methods" role="group" aria-label={text('splitBy')}>
          {strategies.map(([key,Icon])=><button key={key} aria-pressed={cfg.mode===key} onClick={()=>update({mode:key})}>
            <Icon/>{text(key)}{cfg.mode===key&&<CheckmarkCircle20Filled className="archive-tick"/>}
          </button>)}
        </div>
        {cfg.mode==='size'&&<label className="archive-limit">{text('size')}
          <SizeField label={text('size')} min={1} max={4194304} value={cfg.bytes/1048576||''} onChange={v=>update({bytes:Math.floor(Number(v)*1048576)})}/> MiB</label>}
      </div>}
      {merge&&<div className="archive-field"><strong>{text('mergeOptions')}</strong>
        <div className="archive-options">{checkbox('combine')}{checkbox('dedup')}</div></div>}
      {select&&!!folders.length&&<>
        <div className="archive-field archive-scope"><strong>{text('scope')}</strong>
        <div className="archive-options">{checkbox('all')}{!cfg.all&&<>
          {checkbox('children',t('includeSubfolders'))}
          <label className="archive-check"><Checkbox checked={hideEmpty}
            onChange={e=>setHideEmpty(e.target.checked)}/>{text('hideEmpty')}</label>
        </>}</div>
        {!cfg.all&&(visibleFolders.length?folderPage
          :<button className="archive-link" onClick={()=>setHideEmpty(false)}>{text('showFolders')}</button>)}</div>
        <div className="archive-filters">
          <label className="archive-field"><strong>{text('sender')}</strong>
            <input maxLength={160} placeholder={text('senderHint')} aria-describedby={queryId+'-rule'}
              value={cfg.sender} onChange={e=>update({sender:e.target.value})}/>
          </label>
          <div className="archive-field">
            <div className="archive-caption">
              <label htmlFor={queryId}><strong>{text('keyword')}</strong></label>
              {checkbox('body')}
            </div>
            <input id={queryId} aria-describedby={queryId+'-scope '+queryId+'-rule'} maxLength={160}
              value={cfg.query} onChange={e=>update({query:e.target.value})}/>
          </div>
        </div>
      </>}
      {dateRange&&<div className="archive-field">
        <div className="archive-caption"><strong>{text('range')}</strong>{clock}</div>
        <div className="archive-dates">{['from','until'].map(k=><label key={k}>{t(k+'Value')}
          <DateField t={t} lang={lang} label={t(k+'Value')} value={cfg[k]} onChange={v=>update({[k]:v})}
            display={!cfg[k]?text('chooseDate'):cfg[k].length===10
              ?dateFormat.format(new Date(cfg[k]+'T12:00:00')):cfg[k]}/>
        </label>)}</div>
      </div>}
      {pickingFolders&&<small className="archive-filter-help">
        <Info16Regular aria-hidden="true"/>
        <span><span id={queryId+'-scope'} aria-live="polite">{text(cfg.body?'keywordBodyScope':'keywordScope')}</span>{' '}
          <span id={queryId+'-rule'}>{text('filterRule')}</span></span>
      </small>}
      {!pickingFolders&&fileField(false)}
    </fieldset>}
    {r&&<article role="status" data-state={state}>
      {r.event==='progress'&&<div className="archive-progress"><ProgressBar thickness="large"/> {text(({start:'scan',search:'query',item:'write'})[r.phase]||r.phase||'scan')} {r.value} · {text('completed')} {r.completed||0}</div>}
      {confirmed&&<strong className="archive-state">{text('review')}</strong>}
      {!!r.uncertain&&<div className="archive-warning">
        <p role="alert">{text('searchWarning').replace('{n}',r.uncertain.toLocaleString(lang))}</p>
        {confirmed&&<label className="archive-check"><Checkbox checked={confirmedOnly}
          onChange={e=>acknowledge(e.target.checked)}/>{text('confirmedOnly')}</label>}
      </div>}
      {state&&<strong className="archive-state">{state==='done'&&<CheckmarkCircle20Filled/>}{text(state)} · {text('completed')} {r.completed||0}/{r.volumes?.length??'–'}
        {r.volumes&&<> · {text('remaining')} {r.volumes.length-r.completed}</>}</strong>}
      {r.published>r.completed&&<p>{text('published')} · {text('volume')} {r.published}</p>}
      {reason&&<p role="alert">{archiveStrings[reason]?text(reason):text('failed')+' ('+reason+')'} {r.oversize&&fileSize(r.oversize,lang)} {r.source&&<>· #{r.source} {files.paths[r.source-1]}</>}
        {r.error==='collision'&&<> · {text('volume')} {r.detail}</>}</p>}
      {r.selected!=null&&<div className="archive-stats">{['selected','excluded','undated','duplicates','fai'].map(k=><div key={k}>{text(k)}<b>{r[k]?.toLocaleString(lang)}</b></div>)}</div>}
      {!!r.unreadable&&<p>{text('unreadable')} {r.unreadable}</p>}
      {r.reasons&&Object.keys(r.reasons).length>0&&<p>{Object.entries(r.reasons).map(([k,n])=>text(k)+' '+n).join(' · ')}</p>}
      {r.space&&<p className="archive-space"><HardDrive20Regular/>{text('space')}&emsp;{fileSize(r.space,lang)} / {fileSize(r.available,lang)}</p>}
      {r.sources?.map((s,i)=><div className="archive-outcome" key={i}><b>#{i+1} {files.paths[i]}</b> · {text('folder')} {s.folders} · {text('unsupported')} {s.unsupported}
        {r.outcomes?.[i]&&r.action==='execute'&&<div>{['written','duplicates','failed','remaining'].map(k=>text(k)+' '+r.outcomes[i][k]).join(' · ')}</div>}</div>)}
      {r.volumes&&<><div className="archive-caption"><strong>{text('volume')} ({r.volumes.length})</strong>{clock}</div>
        <Paged rows={r.volumes} render={(v,i)=><div className="archive-volume" key={i}>
          <span><Document20Regular/><bdi>{v.name}</bdi></span>
          <span>{text(v.label)}</span><span>{text('items')} {v.count.toLocaleString(lang)}</span><span>{fileSize(v.size,lang)}</span>
          {r.results[i]&&<b>{text('written')} {r.results[i].written} · {fileSize(r.results[i].size,lang)}{r.results[i].failed>0&&<> · {text('failed')} {r.results[i].failed}</>}</b>}</div>}/></>}
    </article>}
    </div>
    <div className="archive-actions">
      {!reviewing&&<label className="archive-check"><Checkbox disabled={busy} checked={resume} onChange={e=>{restore(e.target.checked);display(null);}}/>{text('resume')}</label>}
      {busy?<button className="archive-action" onClick={()=>{cancel.current=true;}}>{t('cancelTask')}</button>:<>
        {reviewing&&<button className="archive-link" onClick={()=>display(null)}><ArrowLeft20Regular/>{text('edit')}</button>}
        {!reviewing?<button className="archive-action primary" disabled={!ready} onClick={()=>act('preview')}>{text('preview')}<ArrowRight20Regular/></button>
          :confirmed?<button className="archive-action primary" disabled={!!r.uncertain&&!confirmedOnly} onClick={()=>act('execute')}><DocumentArrowDown20Regular/>{text('execute')}</button>
          :r?.results?.length?<button className="archive-action primary" onClick={()=>act('report')}><FolderOpen20Regular/>{text('report')}</button>
          :<button className="archive-action" onClick={close}>{t('dialogCancel')}</button>}
      </>}
    </div>
  </dialog>;
}
