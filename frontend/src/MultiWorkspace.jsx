import {Checkbox,ProgressBar} from '@fluentui/react-components';
import {useEffect,useEffectEvent,useLayoutEffect,useRef,useState} from 'react';
import {Splitter} from './Splitter.jsx';
import {useColumnWidths,useListWidth} from './useColumnWidths.js';
import {recordSupport,request} from './desktopBridge.js';
import {centerText,attachmentCriteria,decodeAttachmentPreset} from './AttachmentCenter.jsx';
import {Add20Regular,Attach20Regular,Home20Regular,Mail20Regular,Dismiss16Regular,Folder16Regular} from '@fluentui/react-icons';
import {readWorkspaceWindow,useWorkspaceScroll} from './useWorkspaceScroll.js';
import {WorkspaceSearch} from './WorkspaceSearch.jsx';
import {ListBar} from './ListBar.jsx';
import {compileFilters} from './searchFilters.mjs';
import {parseQuery} from './query.mjs';
import {listDateFormatter,displaySubject,attachmentSize} from './mailDisplay.mjs';
import {workspaceText,workspaceBlock} from './workspaceStrings.mjs';
import './multi.css';

const blank={name:'',types:[],sender:null,subject:null,start:'',end:'',sensitive:false};
const colKeys=['title','folder','date','source'],minimum=[132,90,84,110];

function useResultColumns(list,kind,hidden,fail,data,lang){
  const width=useListWidth(list,hidden);
  const [fit,setFit]=useState(null);
  const check=kind==='attachments'?48:0;
  const scope=data.sources.filter(s=>s.inScope&&!s.hidden).map(s=>s.id).join(',');
  const key=[kind,lang,data.job,scope].join('/');
  const [title,folder,date,source]=fit?.key===key?fit.widths:minimum;
  const defaults=[Math.min(8192,Math.max(title,width-check-folder-date-source)),folder,date,source];
  const {sizes,grip,custom}=useColumnWidths(kind,colKeys,minimum,defaults,()=>fail('columnSaveFailed'));
  useLayoutEffect(()=>{
    const el=list.current;
    if(custom||hidden||!el?.querySelector('table'))return;
    // Measure only the rendered window, retaining the widest labels as it scrolls.
    // Include the cell padding and the folder button's icon, gap and borders.
    const widest=selector=>Math.max(0,...Array.from(el.querySelectorAll(selector),n=>n.scrollWidth));
    const content=[0,widest('.folder span')+25,widest('.result-date span'),widest('.source-label')];
    const widths=content.map((n,i)=>{
      const padding=i===0&&!check?37:26;
      const heading=widest('th[data-column="'+colKeys[i]+'"] span');
      return Math.min(8192,Math.max(minimum[i],padding+Math.max(n,heading)));
    });
    setFit(prev=>{
      if(prev?.key!==key)return {key,widths};
      if(widths.every((n,i)=>n<=prev.widths[i]))return prev;
      return {key,widths:widths.map((n,i)=>Math.max(n,prev.widths[i]))};
    });
  },[list,custom,hidden,key,data.rows,check]);
  return {sizes,grip,width:sizes.reduce((total,n)=>total+n,check)};
}

export function MailboxesIcon(){
  return <svg width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="1.5"
    strokeLinejoin="round" strokeLinecap="round" aria-hidden="true">
    <path d="M9 7V4.5A1.5 1.5 0 0 1 10.5 3h10A1.5 1.5 0 0 1 22 4.5v6a1.5 1.5 0 0 1-1.5 1.5H20M9.5 4l6 3.5 6-3.5"/>
    <rect x="2" y="9" width="16" height="12" rx="2"/><path d="m2.5 10.5 7.5 4.8 7.5-4.8"/>
  </svg>;
}

function SearchArt({badge:Badge}){
  return <svg className="multi-art" viewBox="0 0 144 100" fill="none" aria-hidden="true">
    <ellipse cx="72" cy="88" rx="52" ry="5" fill="#eaf2fc"/>
    <g strokeLinecap="round" strokeLinejoin="round" strokeWidth="2">
      <path d="M14 30h8m-4-4v8m103-12h10m-5-5v10M10 64h4" stroke="#94c5f5"/>
      <g transform="rotate(10 79 39)" stroke="#82b5ec"><rect x="42" y="12" width="70" height="48" rx="7" fill="#d9edff"/>
        <path d="m44 16 31 22q3 2 6 0l29-22" stroke="#77ace6"/></g>
      <g transform="rotate(-7 59 57)" stroke="#397dc5"><rect x="22" y="31" width="74" height="51" rx="7" fill="white"/>
        <path d="m24 79 28-24m14 0 28 24" stroke="#b4d7fb"/><path d="m24 35 31 23q4 3 8 0l31-23" fill="#edf7ff"/></g>
      {Badge?<g transform="translate(101 63)">
        <circle r="23" fill="#e5f5ff" stroke="#146abf" strokeWidth="4"/>
        <g transform="translate(-12 -12)" color="#105a9c"><Badge/></g>
      </g>:<>
      <path d="m110 72 15 15" stroke="#155893" strokeWidth="8"/>
      <circle cx="98" cy="60" r="19" fill="#e5f5ff" stroke="#146abf" strokeWidth="5"/>
      <path d="M87 59a11 11 0 0 1 11-10" stroke="white" strokeWidth="4"/>
      </>}
    </g>
  </svg>;
}

export function MailboxStart({title,hint,badge,children}){
  return <section className="multi-empty"><SearchArt badge={badge}/><strong>{title}</strong>{hint}{children}</section>;
}

export function MultiWorkspace({lang,t,data,update,hidden,choosing,progress,activateSource,commitWorkspace,restoreReader}){
  const c=k=>centerText(lang,k),w=k=>workspaceText(lang,k);
  const [kind,setKind]=useState('mail'),[chosen,setChosen]=useState(null);
  const [query,setQuery]=useState(''),[draft,edit]=useState({}),[body,setBody]=useState(false);
  const [field,choose]=useState('any');
  const [filter,setFilter]=useState(blank);
  const [presets,setPresets]=useState([]),[sort,order]=useState('date'),[descending,reverse]=useState(true);
  const [error,fail]=useState(''),[pending,lock]=useState(false);
  const [pollError,setPollError]=useState(false);
  useEffect(()=>{
    if(!workspaceBlock(error))return;
    const timer=setTimeout(()=>fail(''),4000);
    return ()=>clearTimeout(timer);
  },[error]);
  const [applied,setApplied]=useState('');
  const [folders,setFolders]=useState({});
  const sequence=useRef(0),live=useRef(true);
  const {sources,rows,busy,saving,matches,offset,selected,report}=data;
  const wasSaving=useRef(false);
  useEffect(()=>{
    if(wasSaving.current&&!saving)recordSupport('attachment',report?.saved||0);
    wasSaving.current=!!saving;
  },[saving,report]);
  const ids=sources.map(s=>s.id);
  const scopeIds=chosen===null?ids:ids.filter(id=>chosen.includes(id));
  const allChecked=scopeIds.length===ids.length;
  // Checking the last box or closing the last unchecked mailbox includes future additions again.
  useEffect(()=>{
    if(allChecked&&chosen!==null)setChosen(null);
  },[allChecked,chosen]);
  const files=kind==='attachments';
  const current=files?filter:{query,draft,body};
  const signature=JSON.stringify([kind,current]);
  const [appliedFolders,setAppliedFolders]=useState({});
  const folderChange=scopeIds.some(id=>appliedFolders[id]?.ref!==folders[id]?.ref);
  const searched=sources.some(s=>s.inScope);
  const changed=searched&&(folderChange||signature!==applied||sources.some(s=>!s.inScope&&scopeIds.includes(s.id)));
  const needsView=sources.some(s=>s.inScope&&!!s.hidden===scopeIds.includes(s.id));
  const canExtend=allChecked&&!!applied&&!changed&&searched;
  const hasResults=searched&&!!data.attachments===files;
  const viewport=useWorkspaceScroll(data,!hidden&&hasResults,pending||choosing||needsView,
    (offset,through)=>send(busy?'list':'page',{offset},{poll:true,through}));
  const layout=useResultColumns(viewport.ref,kind,hidden||!sources.length,fail,data,lang);
  const columns={date:c('date'),sender:c('sender'),title:files?c('name'):t('viewer_subject'),
    ...(files?{size:c('size')} : {}),source:w('source')};
  const label=id=>(sources.find(s=>s.id===id)?.name||'')+' · #'+id;
  const stamp=listDateFormatter(lang);
  const state=s=>s.state==='suspended'?w('ready'):['queued','active','invalid'].includes(s.state)?w(s.state):
    s.state==='error'?t(s.report?.remaining!=null?'saveAttachmentsFailed':'scanFailed'):c(s.state);
  const activity=saving?t('savingAttachments'):busy?c('running'):'';
  useEffect(()=>{
    live.current=true;
    request('center_preset_list').then(({data})=>{if(live.current)setPresets(data.presets||[]);})
      .catch(()=>{if(live.current)fail('presetLoadFailed');});
    return ()=>{live.current=false;sequence.current++;};
  },[]);
  async function send(action,args={},{poll=false,submitted,through}={}){
    if(pending||choosing||hidden)return;
    const n=sequence.current+1;
    sequence.current=n;
    if(!poll){lock(true);fail('');}
    const params={job:data.job,revision:data.revision,offset,...args};
    try{
      if(data.retained){
        if(action==='activate'&&params.source===data.current)return restoreReader();
        await commitWorkspace();
      }
      if(action==='activate')return await activateSource(params);
      if(action==='page'){
        const page=await readWorkspaceWindow(data,params.offset,through,()=>live.current&&n===sequence.current);
        if(page&&live.current&&n===sequence.current){setPollError(false);update(page);}
        return;
      }
      const preview=action==='preview'||action==='original';
      const m=await request('workspace',{...params,action,...(preview?{lang}:{})});
      if(!live.current||n!==sequence.current||m.status==='dismissed')return;
      if(preview)return;
      if(action==='leave')return update(null);
      if(action==='save'&&!m.data.saving)recordSupport('attachment',m.data.report?.saved||0);
      setPollError(false);
      if(['query','sort','visibility','clear_search','close','retry'].includes(action)&&viewport.ref.current)
        viewport.ref.current.scrollTop=0;
      update(m.data);
      if(action==='clear_search'){
        setApplied('');setAppliedFolders({});setFolders({});
      }
      if(action==='sort'||action==='query'){order(args.sort);reverse(args.descending);}
      if(action==='query'){
        const kept=Object.fromEntries(Object.entries(folders).filter(([id])=>scopeIds.includes(id)));
        setApplied(submitted);setAppliedFolders(kept);setFolders(kept);
      }
      if(action==='close')setChosen(prev=>prev===null?null:prev.filter(k=>k!==args.source));
    }catch(e){
      if(!live.current||n!==sequence.current)return;
      if(poll){setPollError(true);return false;}
      if(action==='visibility')setChosen(sources.filter(s=>s.inScope?!s.hidden:scopeIds.includes(s.id)).map(s=>s.id));
      fail(workspaceBlock(e.message)||(e.message==='save_only'?'attachmentSaveOnly':
        e.message==='no_association'?'attachmentNoApp':
        action==='preview'&&data.attachments?'attachmentOpenFailed':
        action==='save'?'saveAttachmentsFailed':['query','retry'].includes(action)?'scanFailed':'workspaceFailed'));
      if(!poll)try{
        const m=await request('workspace',{action:'list'});
        if(live.current&&n===sequence.current)update(m.data);
      }catch{ /* Keep the original failure visible if refreshing the list also fails. */ }
    }finally{if(live.current&&n===sequence.current&&!poll)lock(false);}
  }
  const syncScope=useEffectEvent(()=>send('visibility',{scope:scopeIds,offset:0}));
  const pollList=useEffectEvent(()=>send('list',{},{poll:true}));
  useEffect(()=>{
    if(needsView&&!pending&&!choosing&&!hidden&&!saving)syncScope();
  },[needsView,pending,choosing,hidden,saving,data,chosen]);
  useEffect(()=>{
    if(!busy||hidden||pending||choosing)return;
    // A successful snapshot restarts this effect. A failed read leaves data
    // unchanged, so retry only the status request, never the original operation.
    let stopped=false,delay=140;
    async function refresh(){
      await pollList();
      if(stopped)return;
      delay=Math.min(delay*2,2000);
      id=setTimeout(refresh,delay);
    }
    let id=setTimeout(refresh,delay);
    return ()=>{stopped=true;clearTimeout(id);};
  },[busy,data,hidden,pending,choosing]);
  const custom=Object.fromEntries(presets.filter(p=>p.extensions).map(p=>[p.label,p.extensions.split(' ')]));
  const patch=f=>setFilter(prev=>({...prev,...f}));
  // A saved search submits before React renders the new form values.
  function run(next=current){
    if(!scopeIds.length||saving||pending||choosing)return;
    const text=files?'':next.query.trim();
    if(text&&!parseQuery(text))return fail('invalidQuery');
    const fields=files?attachmentCriteria({...next,sender:next.sender||'',subject:next.subject||'',folder:0}):compileFilters(next.draft);
    if(!fields||(!files&&!text&&!Object.keys(fields).length))return fail('filters');
    const limits=Object.fromEntries(scopeIds.filter(id=>folders[id]).map(id=>[id,folders[id].ref]));
    const resetOrder=!files&&sort==='size';
    send('query',{scope:scopeIds,folders:limits,kind,reuse:true,sort:resetOrder?'date':sort,descending:resetOrder||descending,offset:0,...(files?
      {filter:{...fields,custom}}:
      {query:text,body:next.body,...(Object.keys(fields).length?{criteria:fields}:{})})},
      {submitted:JSON.stringify([kind,next])});
  }
  function loadPreset(value){
    const p=presets.find(x=>x.label===value);
    if(!p)return;
    try{
      const {folder,subfolders,...f}=decodeAttachmentPreset(p,custom);
      for(const k of ['sender','subject'])if(!f[k])f[k]=null;
      setFilter(f);
      run(f);
    }catch{fail('filters');}
  }
  function reset(){
    setFolders({});fail('');
    if(searched)send('clear_search',{offset:0});
    if(files)setFilter(blank);
    else{choose('any');setQuery('');edit({});setBody(false);}
  }
  if(hidden)return null;
  const add=<button type="button" className="accent" data-ws="add" disabled={busy||pending} onClick={()=>send('add',{extend:canExtend})}><Add20Regular/>{w('add')}</button>;
  return <main className="multi" aria-label={w('workspace')}>
    <header><h2><MailboxesIcon/>{w('workspace')}</h2>
      {!!sources.length&&<div className="multi-tabs">
        {['mail','attachments'].map(k=><button key={k} data-kind={k} aria-pressed={kind===k} disabled={busy||pending}
          onClick={()=>{setKind(k);fail('');}}>{k==='mail'?<><Mail20Regular/>{t('mail')}</>:<><Attach20Regular/>{c('center')}</>}</button>)}
      </div>}
      <button type="button" className="leave" disabled={saving||pending} onClick={()=>send('leave')}><Home20Regular/>{w(sources.length?'leave':'returnHome')}</button>
    </header>
    {error&&<div role="alert">{error==='filters'?t('invalidFilters'):workspaceBlock(error)?w(error):t(error)}</div>}
    {!error&&pollError&&<div role="alert">{t('workspaceFailed')}</div>}
    {!sources.length?<MailboxStart title={w('detail')} hint={w('empty')}>{add}</MailboxStart>:
    <div className="multi-body">
      <aside aria-label={w('all')}>
        <div className="multi-scope">{add}
          <div aria-live="polite" aria-atomic="true"><strong>{t('searchScope')}</strong><span>{scopeIds.length} / {sources.length}</span></div>
        </div>
        {sources.map(s=><section key={s.id} data-source={s.id} data-state={s.state}>
          <div><Checkbox disabled={saving} aria-label={label(s.id)} checked={scopeIds.includes(s.id)}
            onChange={e=>setChosen(e.target.checked?[...scopeIds,s.id]:scopeIds.filter(k=>k!==s.id))}/>
            <button className="source-name" disabled={saving||pending||s.state==='invalid'||s.state==='error'}
              data-hint={label(s.id)} onClick={()=>send('activate',{source:s.id})}>{s.name}</button>
            <button className="remove" aria-label={c('close')+' '+label(s.id)} disabled={saving||pending}
              onClick={()=>send('close',{source:s.id,offset:0})}><Dismiss16Regular/></button></div>
          <small><span className="source-num">#{s.id}</span> {state(s)} {s.inScope&&<> · {s.matches} / {s.scanned}</>}</small>
          {folders[s.id]&&<button disabled={pending||saving} onClick={()=>setFolders({...folders,[s.id]:null})}>
            {c('folder')} · {folders[s.id].label} ×</button>}
          {s.error==='workspace.disk'?<small className="issue">{w('disk')}</small>:
            s.error&&s.state!=='invalid'&&<details className="issue"><summary>{t('mailFailureDetails')}</summary><code>{s.error}</code></details>}
          {!!s.bad&&<small>{c('bad')} {s.bad}</small>}
          {s.report?.remaining!=null&&<small>{c('written')} {s.report.saved||0} · {c('remaining')} {s.report.remaining}</small>}
          {['queued','active'].includes(s.state)&&<button onClick={()=>send('cancel',{source:s.id})}>{t(saving?'cancelMailSave':'search_cancel')}</button>}
          {!busy&&['partial','canceled','error'].includes(s.state)&&<button onClick={()=>send('retry',{source:s.id,offset:0})}>{c('rescan')}</button>}
        </section>)}
      </aside>
      <section className="multi-stage">
        <WorkspaceSearch {...{lang,t,w,c,files,field,choose,query,setQuery,draft,edit,body,setBody,filter,patch,custom,presets,
          loadPreset,busy,changed,data,scopeIds,run,reset,hasResults}} locked={pending||saving||choosing} stop={()=>send('stop')}/>
        {hasResults&&<><div className="multi-summary" role="status">
          <strong>{t('results')} <span>{matches.toLocaleString(lang)}</span></strong>
          {activity||(data.partial?c('partial'):'')}
          {progress&&<ProgressBar thickness="large"/>}
          {changed&&<span className="issue">{w('changed')}</span>}
          {data.attachments&&<button disabled={changed||busy||pending||!selected} onClick={()=>send('save')}>{c('batchSave')} ({selected})</button>}
          {!!matches&&<ListBar t={t} columns={columns} disabled={busy||pending||choosing}
            view={{by:columns[sort]?sort:'date',descending,filter:'all'}}
            change={view=>send('sort',{sort:view.by,descending:view.descending,offset:0})}/>}
        </div>
        {report.remaining!=null&&<div className="multi-report">{['written','remaining','unsupported','readErrors','writeErrors'].map(k=>
          <span key={k}>{c(k)} {report[k==='written'?'saved':k]||0}</span>)}</div>}
        </>}
        <div className="multi-table" {...viewport} tabIndex={hasResults&&matches?0:undefined}>{!hasResults||!matches?<div className="multi-empty" role="status">
          <SearchArt/>
          <strong>{!scopeIds.length?w('choose'):activity||(hasResults?data.partial?c('partial'):w('none'):files?c('center'):w('detail'))}</strong>
          {!!scopeIds.length&&!busy&&<span>{hasResults?w('adjust'):files?w('startFile'):w('startMail')}</span>}
        </div>:<table aria-rowcount={matches+1} style={{width:layout.width}}>
          <colgroup>{data.attachments&&<col style={{width:48}}/>}
            {colKeys.map((key,i)=><col key={key} style={{width:layout.sizes[i]}}/>)}</colgroup>
          <thead><tr>
          {data.attachments&&<th><Checkbox aria-label={c('all')} disabled={!matches||busy||changed||pending}
            checked={!!matches&&matches===selected} onChange={e=>send('select',{all:true,checked:e.target.checked})}/></th>}
          {colKeys.map((key,i)=>{
            const label=key==='folder'?c(key):columns[key];
            return <th key={key} data-column={key}><span data-hint={label}>{label}</span>
              <Splitter {...layout.grip(i)} label={label}/></th>;
          })}
        </tr></thead><tbody>{rows.map((row,index)=>{
          const fields={source:row.source,ref:row.ref};
          return <tr key={row.ref} aria-rowindex={offset+index+2}>
            {data.attachments&&<td><Checkbox aria-label={row.title} checked={row.selected} disabled={busy||changed||pending}
              onChange={e=>send('select',{...fields,checked:e.target.checked})}/></td>}
            <td><button className="hit" disabled={saving||pending||sources.find(s=>s.id===row.source)?.state==='active'||(data.attachments&&!row.supported)} data-hint={c('open')} onClick={()=>send('preview',fields)}>
              <strong>{displaySubject(row.title)||'—'}</strong>
              <small>{row.sender} {row.size&&attachmentSize(Number(row.size),lang)}</small></button>
              {data.attachments&&<button className="original" disabled={saving||pending} onClick={()=>send('original',fields)}>
                {w('original')} · {displaySubject(row.subject)||'—'}</button>}</td>
            <td><button className="folder" disabled={busy||pending} data-hint={c('filters')+' · '+row.folder}
              onClick={()=>setFolders({...folders,[row.source]:{ref:row.ref,label:row.folder}})}><Folder16Regular/><span>{row.folder}</span></button></td>
            <td className="result-date"><span>{row.date==='0'?'—':stamp(Number(BigInt(row.date)/10000n)-11644473600000)}</span></td>
            <td data-hint={label(row.source)}><span className="source-label">{label(row.source)}</span></td>
          </tr>;
        })}</tbody></table>}</div>
      </section>
    </div>}
  </main>;
}
