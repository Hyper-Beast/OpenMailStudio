import {Checkbox} from '@fluentui/react-components';
import {useEffect,useEffectEvent,useLayoutEffect,useRef,useState} from 'react';
import {Checkmark16Regular,Search20Regular,Filter20Regular,Attach20Regular} from '@fluentui/react-icons';
import {recordSupport,request} from './desktopBridge.js';
import {centerStrings} from './centerStrings.mjs';
import {DateField} from './DateField.jsx';
import {languages} from './locale.mjs';
import {localDateBoundary} from './searchFilters.mjs';
import {FolderPicker,IssueDialog,SaveDialog,useColumns} from './CenterControls.jsx';

const groups={pdf:'pdf',word:'doc docx docm dot dotx dotm rtf',excel:'xls xlsx xlsm xlsb xlt xltx xltm csv',
  ppt:'ppt pptx pptm pps ppsx ppsm pot potx potm',images:'jpg jpeg png gif webp bmp heic tif tiff svg',
  videos:'mp4 avi mkv mov wmv webm',audio:'mp3 wav flac m4a aac ogg',archives:'zip rar 7z tar gz bz2 xz',
  text:'txt log md',emails:'eml msg',other:''};
const brands={pdf:'PDF',word:'Word',excel:'Excel'};
export const centerText=(lang,k)=>brands[k]||centerStrings[k]?.[languages.indexOf(lang)]||k;
const defaults={name:'',sender:'',subject:'',types:[],folder:'',start:'',end:'',sensitive:false,subfolders:false};
const separators=value=>value.replace(/[，、]/g,',').replace(/；/g,';');
const bytes=(n,lang)=>n<1024?n+' B':new Intl.NumberFormat(lang,{maximumFractionDigits:1}).format(n/(n<1048576?1024:1048576))+(n<1048576?' KiB':' MiB');
const rowHeight=40;
// Compress only the scrollable distance. The visible rows keep their full height.
function logicalTop(el,total){
  if(!el)return 0;
  const visible=Math.max(0,el.clientHeight-rowHeight);
  return el.scrollTop*Math.max(1,(total*rowHeight-visible)/(8000000-visible));
}
export function attachmentCriteria(f){
  const {start,end,...q}=f;
  const bytes=s=>new TextEncoder().encode(s).length;
  // Quoted separators and per-term limits belong to the worker's query parser.
  if(bytes(q.name)>1024||bytes(q.sender)>512||bytes(q.subject)>512)return null;
  if(start)q.from=localDateBoundary(start,false,1601);
  if(end)q.to=localDateBoundary(end,true,1601);
  if(start&&(!Number.isSafeInteger(q.from)||q.from<0))return null;
  if(end&&(!Number.isSafeInteger(q.to)||q.to<=0))return null;
  if(start&&end&&q.from>=q.to)return null;
  return {...q,folder:Number(f.folder)};
}

// Both views read the same registered presets. Validate before replacing the live form.
export function decodeAttachmentPreset(p,custom){
  const fields={...defaults};
  for(const [key,value] of Object.entries(p)){
    if(!Object.hasOwn(defaults,key)||key==='folder'||key==='subfolders')continue;
    const parsed=JSON.parse(value);
    if(key==='types'){
      if(!Array.isArray(parsed)||parsed.length>32||parsed.some(k=>typeof k!=='string'||
        (!Object.hasOwn(groups,k)&&!Object.hasOwn(custom,k))))throw Error();
    }else if(typeof parsed!==typeof defaults[key])throw Error();
    fields[key]=parsed;
  }
  if(!attachmentCriteria(fields))throw Error();
  return fields;
}
export function AttachmentCenter({file,lang,t,active,pauseScan=false,scanStep}){
  const c=k=>centerText(lang,k);
  const [data,update]=useState({rows:[],matches:0,counts:{}}),[f,set]=useState(defaults),[panel,toggle]=useState('');
  const [folders,setFolders]=useState([]),[presets,setPresets]=useState([]),[custom,setCustom]=useState({});
  const definitions=useRef({});
  const [message,notify]=useState(''),[manager,manage]=useState('');
  const [item,focus]=useState(null),[menu,context]=useState(null),[sort,order]=useState({});
  const list=useRef(),ready=useRef(false),timer=useRef(),current=useRef(data),chain=useRef(Promise.resolve()),live=useRef(true);
  const [working,busy]=useState(false);
  const columns=useColumns(list,()=>notify('columnSaveFailed')),anchor=useRef(0);
  const [problem,explain]=useState(null),[more,expand]=useState(false);
  const [failed,markFailed]=useState(new Map());
  const pendingScroll=useRef(false),[scrollTop,position]=useState(0);
  const [pendingFilter,blockActions]=useState(false),queryNumber=useRef(0);
  async function requestCenter(args){
    for(let i=0;;i++){
      try{return (await request('center',{session:file.session,lang,args})).data;}
      catch(e){if(e.message!=='busy'||i>=10)throw e;await new Promise(r=>setTimeout(r,60));}
    }
  }
  async function fillViewport(page){
    const visible=Math.ceil((list.current?.clientHeight||0)/rowHeight);
    while(live.current&&page.rows.length&&page.rows.length<visible&&page.offset+page.rows.length<page.matches){
      const next=await requestCenter({action:'page',job:page.job,revision:page.revision,
        offset:page.offset+page.rows.length});
      if(!next?.rows?.length)throw Error('center.read');
      page.rows.push(...next.rows);
      page.next=next.next;
    }
  }
  function send(action,options={}){
    const run=async()=>{
      if(!live.current)return;
      const prev=current.current;
      const args={job:prev.job,revision:prev.revision,offset:prev.offset??0,action,...options};
      if(args.filter)args.filter={...args.filter,custom:definitions.current};
      const page=await requestCenter(args);
      if(!live.current)return;
      if(page?.rows){
        const show=()=>{current.current=page;update(page);};
        try{
          // Keep the focused checkbox mounted while refreshing a multi-page viewport.
          if(action==='page'||action==='select')await fillViewport(page);
        }catch(e){
          // The worker already applied the selection. Retry only the missing rows.
          if(live.current&&action==='select')show();
          throw e;
        }
        if(!live.current)return;
        if(action==='start')markFailed(new Map());
        show();
      }
      return page;
    };
    const task=chain.current.then(run);
    chain.current=task.catch(e=>{
      if(!live.current)return;
      if(e.message==='center.resource_limit'||e.message==='center.internal'){
        const limited=e.message==='center.resource_limit';
        current.current={rows:[],matches:0,counts:{},state:limited?'capacity':'partial'};
        if(!limited)notify('readErrors');
        update(current.current);focus(null);report(null);return;
      }
      if(e.message==='canceled'||action==='open'||action==='save_as')return;
      if(action==='step'||action==='start'){
        current.current={...current.current,state:'partial'};update(current.current);
      }
      notify(e.message==='center.filter'?'invalid':
        e.message==='center.destination'?'writeErrors':e.message==='busy'?t('viewer_busy'):
        ['start','step'].includes(action)?'scanFailed':['begin','advance','stop'].includes(action)?'saveAttachmentsFailed':'readErrors');
    });
    // Let a workspace switch wait for just the current read, never a save or picker.
    if(scanStep&&(action==='start'||action==='step')){
      const step=chain.current;
      scanStep.current=step;
      step.finally(()=>{if(scanStep.current===step)scanStep.current=null;});
    }
    return task;
  }
  function search(next=f,delay=0,action='query'){
    clearTimeout(timer.current);
    const number=++queryNumber.current;
    blockActions(true);
    timer.current=setTimeout(()=>{
      const filter=attachmentCriteria(next);
      if(!filter)return notify('invalid');
      notify(current.current.selected?'cleared':'');
      anchor.current=0;focus(null);position(0);list.current.scrollTop=0;
      send(action,{filter,...sort,offset:0}).then(()=>{
        if(live.current&&queryNumber.current===number)blockActions(false);
      },()=>{});
    },delay);
  }
  function change(patch,delay=0){
    const next={...f,...patch};set(next);search(next,delay);
  }
  function fill(p){
    const defs={},saved=[];
    for(const {label,extensions,inline,...rest} of p) {
      if(extensions)defs[label]=extensions.split(' ');
      else saved.push({label,...rest});
    }
    definitions.current=defs;
    setCustom(defs);setPresets(saved);return defs;
  }
  async function preset(action,name,preset){
    const r=await request('center_preset_'+action,{name,preset});
    return fill(r.data.presets);
  }
  async function save(label,extensions,remove=false){
      if(!label.trim())throw Error();
      if(manager==='custom'){
        const ext=[...new Set(separators(extensions).toLowerCase().split(/[\s,;]+/).map(x=>x.replace(/^\.+/,'')).filter(Boolean))];
        const length=s=>new TextEncoder().encode(s).length;
        if(!remove&&(!ext.length||ext.length>32||ext.some(x=>length(x)>32||/[.\\/*?<>|":]/.test(x))
          ||length('@'+label.trim())>128||(!custom['@'+label.trim()]&&Object.keys(custom).length>=20)))throw Error();
        const defs=await preset(remove?'delete':'save','@'+label.trim(),remove?undefined:{extensions:ext.join(' ')});
        const next={...f,types:f.types.filter(x=>!x.startsWith('@')||defs[x])};
        set(next);search(next);
      }else{
        const {folder,subfolders,...fields}=f;
        await preset(remove?'delete':'save','#'+label.trim(),remove?undefined:
          Object.fromEntries(Object.entries(fields).map(([k,v])=>[k,JSON.stringify(v)])));
      }
  }
  useEffect(()=>{
    live.current=true;
    return ()=>{live.current=false;clearTimeout(timer.current);};
  },[]);
  const startScan=useEffectEvent(()=>{
    if(ready.current)return;
    ready.current=true;
    // Queue the first scan and any early searches behind the saved format definitions.
    chain.current=preset('list').catch(()=>notify('presetLoadFailed'));
    send('start',{filter:attachmentCriteria(defaults)});
    (async()=>{
      let all=[];
      do{
        const {data}=await request('folders',{session:file.session,offset:all.length});
        all.push(...data.folders);if(!data.folders.length||all.length>=data.total)break;
      }while(live.current);
      if(live.current)setFolders(all);
    })().catch(()=>{if(live.current)notify('folderLoadFailed');});
  });
  useEffect(()=>{if(active)startScan();},[active]);
  const stepScan=useEffectEvent(()=>send('step'));
  useLayoutEffect(()=>{
    if(data.state!=='running'||working||pauseScan)return;
    const id=setTimeout(()=>stepScan(),active?4:40);
    return ()=>clearTimeout(id);
  },[data,working,active,pauseScan]);
  function select(mode,key){
    anchor.current=key||0;
    if(mode==='all'&&data.state==='running')notify('frozen');
    send('select',{mode,key,through:data.found});
  }
  function pick(row,event,checkbox){
    focus(row);
    const issue=row.issue||failed.get(row.key);
    if(issue&&(!checkbox||!row.selected))explain({row,code:issue});
    if(event.shiftKey&&anchor.current){
      send('select',{mode:'range',anchor:anchor.current,key:row.key,add:event.ctrlKey});
    }else if(checkbox||event.ctrlKey)select('toggle',row.key);
    else anchor.current=row.key;
  }
  const count=data.selected||0,total=data.matches||0;
  const height=Math.min(8000000,total*rowHeight);
  function scroll(){
    const el=list.current;
    if(!el||!el.clientHeight)return;
    const top=logicalTop(el,total);
    position(top-el.scrollTop);
    const start=Math.floor(top/rowHeight);
    const end=Math.min(total,Math.ceil((top+el.clientHeight-rowHeight)/rowHeight));
    if(start<data.offset||end>data.offset+data.rows.length){
      // The worker's byte limit can cut a page short. Leave room for visible rows
      // before adding overlap and never assume the last page can hold 64 items.
      const capacity=data.rows.length,overlap=Math.min(10,Math.max(0,capacity-(end-start)));
      const next=Math.max(0,Math.min(total-capacity,start-overlap));
      if((next!==data.offset||capacity>0&&start===data.offset)&&!pendingScroll.current){
        pendingScroll.current=true;
        const clear=()=>{pendingScroll.current=false;};
        send('page',{offset:next}).then(clear,clear);
      }
    }
  }
  const syncScroll=useEffectEvent(scroll);
  useEffect(()=>{if(active&&data.job)syncScroll();},[active,data]);
  useEffect(()=>{
    if(!active||!data.job)return;
    const observer=new ResizeObserver(()=>syncScroll());
    observer.observe(list.current);
    return ()=>observer.disconnect();
  },[active,data.job]);
  const selected=item&&data.rows.find(x=>x.key===item.key)||item;
  const [mode,configure]=useState(''),[result,report]=useState(null),stop=useRef(false);
  const [opts,options]=useState({group:'',naming:'{name}',time:false,dedup:false});
  async function run(){
    busy(true);stop.current=false;report(null);
    let r;
    try{
      r=await send('begin',{mode,...opts,selection:data.selection});
      if(!r?.batch)return;
      report(r);
      while(live.current&&!r.finished){
        r=await send(stop.current?'stop':'advance',{batch:r.batch});
        if(!r)return;
        report(r);
      }
      if(live.current)await send('page');
    }catch{
      if(live.current&&r?.batch&&!r.finished){
        const stopped=await send('stop',{batch:r.batch}).catch(()=>null);
        if(stopped){r=stopped;report(stopped);}
      }
    }
    finally{busy(false);configure('');recordSupport('attachment',r?.saved||0);}
  }
  function start(k){
    if(!working&&count){
      report(null);expand(false);options({group:'',naming:'{name}',time:false,dedup:false});configure(k);
    }
  }
  const [opening,setOpening]=useState(false);
  const disabled=pendingFilter||working||opening;
  function actions(inMenu=false){
    const batch=count>1&&(!inMenu||selected?.selected);
    const single=inMenu||!count?selected:data.sample;
    return <>
    <button disabled={disabled||!selected} onClick={()=>openFile(selected)}>{c('open')}</button>
    <button disabled={pendingFilter||!selected} onClick={()=>send('locate',{key:selected.key})}>{c('locate')}</button>
    <button className="ac-extract" disabled={disabled||(batch?!data.supported:!single)}
      onClick={()=>batch?start('extract'):openFile(single,true)}>{batch?c('batchSave')+'…':t('attachmentSaveAs')}</button>
    </>;
  }
  async function openFile(row,saving=false){
    if(!row.supported)return explain({row,code:row.issue||'unsupported'});
    if(disabled)return;
    setOpening(true);
    notify('');
    try{
      const result=await send(saving?'save_as':'open',{key:row.key});
      if(saving&&result)recordSupport('attachment');
      markFailed(prev=>{const next=new Map(prev);next.delete(row.key);return next;});
    }
    catch(e){
      if(e.message==='canceled')return;
      const codes={no_association:'no_association',save_only:'save_only',exists:'exists',
        'browse.attachment_limit':'oversize'};
      const code=codes[e.message]||(saving?'saveFailed':'openFailed');
      if(!['exists','save_only','no_association'].includes(code))
        markFailed(prev=>new Map(prev).set(row.key,code));
      explain({row,code});
    }finally{setOpening(false);}
  }
  return <main className="ac" hidden={!active} onClick={()=>context(null)} onKeyDown={e=>{if(e.key==='Escape'){context(null);toggle('');}}}>
    <header>
      <div className="ac-bar"><strong><Attach20Regular/>{c('center')}</strong>
        <label className="ac-input"><Search20Regular/><input className="ac-search" type="search" aria-label={c('name')}
          value={f.name} placeholder={c('name')+'   *   ?   #   ;'} onChange={e=>change({name:e.target.value},260)}
          onKeyDown={e=>{if(e.key==='Enter'&&!e.nativeEvent.isComposing)search();}}/></label>
        <button className="ac-help" aria-label={c('help')} data-hint={c('help')} onClick={()=>manage('help')}>?</button>
        <label><Checkbox checked={f.sensitive} onChange={e=>change({sensitive:e.target.checked})}/>{c('sensitive')}</label>
        <button aria-pressed={panel==='filters'} onClick={()=>toggle(panel?'':'filters')}><Filter20Regular/>{c('filters')}</button>
        <button className="ac-saved" onClick={()=>manage('saved')}>{c('saved')}</button>
        <button onClick={()=>change(defaults)}>{c('reset')}</button>
      </div>
      <div className="ac-tags">{['all',...Object.keys(groups),...Object.keys(custom)].map(k=>{
        const lit=k==='all'?!f.types.length:f.types.includes(k),n=data.counts?.[k]||0;
        const hint=groups[k]||custom[k]?.join(' ')||c(k);
        return <button key={k} data-type={k} aria-pressed={lit} data-hint={hint} aria-description={hint}
          className={!n&&data.state==='complete'&&!lit?'dim':''}
          onClick={()=>change({types:k==='all'?[]:lit?f.types.filter(x=>x!==k):[...f.types,k]})}>
          {lit&&<Checkmark16Regular/>}{k.startsWith('@')?k.slice(1):c(k)} <small>{data.state==='running'?'~':''}{n}</small></button>;
      })}<button onClick={()=>manage('custom')}>＋ {c('custom')}</button></div>
      {panel==='filters'&&<div className="ac-bar ac-filters">
        <input aria-label={c('sender')} placeholder={c('sender')} value={f.sender} onChange={e=>change({sender:e.target.value},250)}/>
        <input aria-label={c('subjectContains')} placeholder={c('subjectContains')} value={f.subject} onChange={e=>change({subject:e.target.value},250)}/>
        {['start','end'].map((k,i)=><label key={k}>{c('date')} {i?'≤':'≥'}
          <DateField t={t} lang={lang} label={c('date')+' '+(i?'≤':'≥')} min="1601-01-01" value={f[k]} onChange={v=>change({[k]:v},260)}/></label>)}
        <FolderPicker {...{folders,change,c,t}} kind={file.kind} value={f.folder}/>
        <label><Checkbox checked={f.subfolders} onChange={e=>change({subfolders:e.target.checked})}/>{c('subfolders')}</label>
      </div>}
      <div className="ac-bar ac-progress"><span>{file.name}</span><span role="status">{c(data.state||'running')} · {data.scanned||0} {c('emails')} · {total} / {data.found||0} · {c('bad')} {data.bad||0}</span>
        {data.state==='running'?<button onClick={()=>send('cancel')}>{c('cancelScan')}</button>:data.state&&data.state!=='complete'&&<button onClick={()=>search(f,0,'start')}>{c('rescan')}</button>}
      </div>
    </header>
    {message&&<button className="ac-alert" role="alert" onClick={()=>notify('')}>{c(message)} ×</button>}
    <section className="ac-list" style={columns.style} aria-busy={opening} role="grid" inert={pendingFilter} tabIndex="0" aria-label={c('center')} aria-rowcount={total} ref={list} onScroll={scroll}
      onKeyDown={e=>{
        if(e.ctrlKey&&e.key.toLowerCase()==='a'){e.preventDefault();select('all');}
        if(e.key==='End'||e.key==='Home'){e.preventDefault();list.current.scrollTop=e.key==='End'?height:0;}
        if(e.key==='Enter'&&!e.target.closest('.ac-head')&&selected){e.preventDefault();openFile(selected);}
      }}>
      <div role="row" className="ac-row ac-head"><Checkbox aria-label={c('all')} checked={!!total&&count===total} onChange={e=>select(e.target.checked?'all':'none')}/>
        {columns.headers(c,sort,k=>{
          const next={sort:k,descending:sort.sort===k&&!sort.descending};order(next);send('sort',next);
        })}</div>
      <div style={{height,position:'relative',minWidth:'var(--ac-width)',overflow:'clip'}}>
        {data.rows.map((r,i)=>{
          const issue=r.issue||failed.get(r.key);
          const note=r.duplicate?c('same')+' → '+r.duplicate:'';
          const when=Number(r.date)/10000-11644473600000;
          return <div role="row" aria-selected={!!r.selected} key={r.key} className="ac-row" data-issue={issue||undefined}
            style={{top:(data.offset+i)*rowHeight-scrollTop||0}}
            data-current={item?.key===r.key} onMouseDown={e=>{if(e.shiftKey)e.preventDefault();}}
            onClick={e=>pick(r,e,false)} onDoubleClick={()=>openFile(r)}
            onContextMenu={e=>{e.preventDefault();focus(r);context({left:Math.min(innerWidth-240,e.clientX),top:Math.min(innerHeight-220,e.clientY)});}}>
            <Checkbox aria-label={r.name} checked={!!r.selected} onChange={e=>pick(r,e.nativeEvent,true)}
              onClick={e=>e.stopPropagation()} onFocus={()=>focus(r)} onDoubleClick={e=>e.stopPropagation()}/>
            <div className="ac-file"><b data-hint={r.name}>{issue?'⚠ ':''}{r.name||'—'}</b>{note&&<small data-hint={note}>{note}</small>}</div>
            {[['type',r.type?.toUpperCase()],['size',r.known?bytes(r.size,lang):''],['subject',r.subject],
              ['sender',r.address],['date',Number(r.date)?new Date(when).toLocaleDateString(lang):''],['folder',r.folder]]
              .map(([k,text])=><span key={k} data-column={k} data-hint={text}>{text||'—'}</span>)}
          </div>;
        })}
      </div>
      {!total&&<p className="blank">{data.state==='running'?c('running'):t('search_no_matches')}</p>}
    </section>
    {result?.finished&&!working&&<div role="status" className="ac-report">
      {result.csvSaved&&<strong>CSV · {c('written')}</strong>}
      {result.capacity&&<strong>{c('capacity')}</strong>}
      {result.remaining>0&&!result.capacity&&!result.writeErrors&&<strong>{c('canceled')}</strong>}
      {['saved','duplicates','checked','unsupported','readErrors','writeErrors','remaining','fallback'].filter(k=>result[k]).map(k=>
        <span key={k}>{c(({saved:'written',duplicates:'same'})[k]||k)} {result[k]}</span>)}
      <button onClick={()=>report(null)}>×</button></div>}
    <div className="ac-bar ac-bottom"><span className="ac-summary">{c('selected')} {count}
      {count>0&&' · '+bytes(data.volume||0,lang)}{data.unknown>0&&' · '+c('unknown')+' '+data.unknown}
      </span>
      {actions()}
      <div className="ac-more" onBlur={e=>{if(!e.currentTarget.contains(e.relatedTarget))expand(false);}}
        onKeyDown={e=>{if(e.key==='Escape')expand(false);}}>
        <button aria-expanded={more} disabled={disabled||!count} onClick={()=>expand(!more)}>{c('more')} ⋯</button>
        {more&&<button className="ac-csv" onClick={()=>start('csv')}>{c('listExport')}…</button>}
      </div>
    </div>
    {menu&&<div className="ac-menu" style={menu}>{actions(true)}</div>}
    {mode&&<SaveDialog {...{mode,c,t,data,opts,options,working,run,result}} close={()=>working?stop.current=true:configure('')}/>}
    {problem&&<IssueDialog {...{problem,c,t}} close={()=>explain(null)}/>}
    {manager&&<CenterManager {...{c,manager,custom,presets,f,save,pendingFilter}} close={()=>manage('')} apply={fields=>change({...defaults,...fields})}/>}
  </main>;
}

function CenterManager({c,manager,custom,presets,f,save,close,apply,pendingFilter}){
  const dialog=useRef(),nameField=useRef();
  const [label,setLabel]=useState(''),[extensions,setExt]=useState(''),[error,warn]=useState(''),[busy,wait]=useState(false);
  const formats=manager==='custom',help=manager==='help';
  useEffect(()=>{dialog.current.showModal();nameField.current?.focus();},[]);
  function summary(fields){
    return [fields.name,fields.types.map(k=>k.startsWith('@')?k.slice(1):c(k)).join(' + '),
      fields.sender,fields.subject&&c('subjectContains')+' “'+fields.subject+'”',
      fields.start&&'≥ '+fields.start,fields.end&&'≤ '+fields.end,fields.sensitive&&c('sensitive')]
      .filter(Boolean).join(' · ')||c('all');
  }
  async function commit(remove){
    wait(true);warn('');
    try{
      await save(remove||label,extensions,!!remove);
      setLabel('');setExt('');
    }catch{warn(formats?'badExt':remove?'presetRemoveFailed':'presetSaveFailed');}
    finally{wait(false);}
  }
  const items=formats?Object.entries(custom).map(([label,ext])=>({label,extensions:ext.join(', ')})):presets;
  return <dialog className="ac-dialog ac-manager" ref={dialog} aria-labelledby="ac-title" onCancel={close}>
    <div className="ac-bar"><strong id="ac-title">{c(formats?'manage':manager)}</strong>
      <button aria-label={c('close')} onClick={close}>×</button></div>
    {help?<div className="ac-examples">
      <p>{c('matchTarget')}</p>
      {Object.entries({
        contains:c('wordExample'),star:c('wordExample')+'*',oneChar:'2026??',digit:'INV-####-####',
        digits:'#+',letters:'@+',suffix:'*.pdf',allTerms:c('andExample'),phrase:'"Project Alpha"',
        exclude:'*.png -image*',either:'*.pdf ; *.xlsx',middle:'*INV-????-????*',
      }).map(([key,example])=><div key={key}><code>{example}</code><span>{c(key)}</span></div>)}
      <p>{c('combine')}</p>
    </div>:<>
      <p>{c(formats?'customHelp':'saveHelp')}</p>
      {!formats&&<div className="ac-criteria">{summary(f)}</div>}
      <form onSubmit={e=>{e.preventDefault();commit();}}>
        <label>{c('label')}<input ref={nameField} maxLength="64" value={label} onChange={e=>setLabel(e.target.value)}/></label>
        {formats&&<label>{c('extensions')}<input placeholder="pdf, ofd, xml" value={extensions}
          onCompositionEnd={e=>setExt(separators(e.currentTarget.value))}
          onChange={e=>setExt(e.nativeEvent.isComposing?e.target.value:separators(e.target.value))}/></label>}
        <button type="submit" className="ac-extract" disabled={busy||!label.trim()||(!formats&&pendingFilter)}>{c(formats?'save':'saveNow')}</button>
      </form>
      {error&&<p role="alert">{c(error)}</p>}
      {items.map(item=>{
        const name=item.label.slice(1);
        let fields;
        if(!formats)try{fields=decodeAttachmentPreset(item,custom);}catch{fields=null;}
        return <div className="ac-entry" key={item.label}>
          <div><b>{name}</b><small>{formats?item.extensions:fields?summary(fields):c('invalid')}</small></div>
          {formats?<button disabled={busy} onClick={()=>{warn('');setLabel(name);setExt(item.extensions);nameField.current.focus();}}>{c('edit')}</button>:
            <button disabled={busy||!fields} onClick={()=>{apply(fields);close();}}>{c('apply')}</button>}
          <button disabled={busy} onClick={()=>commit(name)}>{c('remove')}</button>
        </div>;
      })}
    </>}
  </dialog>;
}
