import {ProgressBar} from '@fluentui/react-components';
import {useCallback,useEffect,useMemo,useRef,useState} from 'react';
import {createRoot} from 'react-dom/client';
import {Button,FluentProvider,Menu,MenuItem,MenuList,MenuTrigger,webLightTheme} from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import {Attach16Regular,ArrowSwap24Regular,ArrowCounterclockwise24Regular,ChevronDown16Regular,Folder20Regular,FolderOpen24Regular,Mail24Regular,Person24Regular,Calendar24Regular} from '@fluentui/react-icons';
import {Conversion,phaseLabel} from './Conversion.jsx';
import {Recovery} from './Recovery.jsx';
import {McpWindow,mcpText} from './McpWindow.jsx';
import {McpNotice} from './McpNotice.jsx';
import {PlugConnected24Regular,Home20Regular,Add20Regular} from '@fluentui/react-icons';
import {ArchiveTools,ArchiveLaunch} from './ArchiveTools.jsx';
import {MultiWorkspace,MailboxesIcon,MailboxStart} from './MultiWorkspace.jsx';
import {workspaceText,workspaceBlock} from './workspaceStrings.mjs';
import {RecoveryPrompt} from './RecoveryPrompt.jsx';
import {PstCheck} from './PstCheck.jsx';
import {useMailSelection} from './mailSelection.js';
import {RowSaveMenu,saveRows} from './RowSaveMenu.jsx';
import {FolderExport} from './FolderExport.jsx';
import {savePdf} from './pdfSave.js';
import {WorkspaceHints} from './WorkspaceHints.jsx';
import mark from '../../resources/OpenMailStudio/about-128.png';
import {IconCommand,LanguageMenu} from './Appearance.jsx';
import {AboutProduct} from './AboutProduct.jsx';
import {RecentFiles} from './RecentFiles.jsx';
import {AttachmentStrip,Avatar,Letter} from './Letter.jsx';
import {displaySubject,attachmentSize,listDateFormatter} from './mailDisplay.mjs';
import {BodyViewport} from './BodyViewport.jsx';
import {Splitter} from './Splitter.jsx';
import {ListBar,defaultListView} from './ListBar.jsx';
import {SearchHeader} from './SearchHeader.jsx';
import {SearchHit} from './SearchHit.jsx';
import {SearchExcerpt} from './SearchExcerpt.jsx';
import {RecipientEnvelope} from './RecipientEnvelope.jsx';
import {StructuredReader} from './StructuredReader.jsx';
import {FileNotifications} from './FileNotifications.jsx';
import {mailSaveFailure,mailSaveResult} from './mailSave.mjs';
import {folderTree,firstFolder} from './folderView.mjs';
import {useMailboxSearch} from './useMailboxSearch.js';
import {useMailLayout} from './useMailLayout.js';
import {useMailWindow} from './useMailWindow.js';
import {ROW} from './mailWindow.mjs';
import {request,onSession,onConversion,publishLanguage,recordSupport} from './desktopBridge.js';
import {SupportReminder} from './Support.jsx';
import {resolveLanguage,translate} from './locale.mjs';
import './workspace.css';
import './desktop.css';
import {Attach24Regular} from '@fluentui/react-icons';
import {AttachmentCenter,centerText} from './AttachmentCenter.jsx';
import './center.css';
import './controls.css';
import './support.css';

function problem(code,kind) {
  if (/^(BTree\.(workspace|entry_limit|page_limit)|browse\.(folder_limit|item_limit|resource_limit)|recovery\.(record_limit|index_limit))$/.test(code)) return 'mailboxCapacity';
  if (code==='output.disk_full') return 'mailDiskFull';
  if (/^(eml|msg|file)\./.test(code)) return 'mailFileInvalid';
  if (code==='FileReader.open') return 'mailboxOpenFailed';
  if (kind==='unsupported' && code!=='BTPAGE.pageTrailer') return 'mailboxUnsupported';
  if (/^HEADER\.|^BTPAGE\.|^browse\.(index|header_crc)$/.test(code) || kind && kind!=='io') return 'mailboxDamaged';
  if (/source_changed|stale_session/.test(code)) return 'viewer_source_changed';
  if (/sharing|busy/.test(code)) return 'viewer_busy';
  if (/worker_failed/.test(code)) return 'viewer_worker_failed';
  return 'viewer_read_failed';
}
function State({children}) {return <p role="status" className="blank">{children}</p>;}
function mail(item) {
  const ms = item.date ? Math.trunc(item.date/10000)-11644473600000 : null;
  const address=item.sender_address||'', person=item.sender||address;
  return {id:item.nid,person,address:person===address?'':address,subject:displaySubject(item.subject),to:item.recipients,cc:item.cc,
    date:Number.isFinite(ms) && Math.abs(ms)<=8.64e15 ? ms:null,color:item.nid%8};
}
function RealLetter({record,t,lang,session,excerpt,terms,standalone,canExportEml,canExportMsg,notifyFiles,popout,onWindow}) {
  const [phase,setPhase]=useState('loading');
  const [saving,setSaving]=useState(false);
  const acting=useRef(false);
  const [savingMail,setSavingMail]=useState(false);
  async function saveMail(format) {
    if(acting.current) return;
    const subject=displaySubject(record.subject)||t('viewer_no_subject');
    acting.current=true;setSavingMail(true);notifyFiles({key:'savingMail',subject});
    try {
      const r=await request('save_mail',{session,nid:record.nid,format});
      if(r.status==='ok')recordSupport('mail');
      const result=mailSaveResult(r);notifyFiles(result?{...result,subject}:null);
    } catch(e) {
      notifyFiles({...mailSaveFailure(e.message),subject});
    } finally {acting.current=false;setSavingMail(false);}
  }
  async function act(op,file) {
    if(acting.current) return;
    acting.current=true;
    const identity={session,nid:record.nid,attachment:file.id};
    const subject=op==='save_all'?displaySubject(record.subject):file.name;
    try {
      setSaving(true);notifyFiles({key:'readingAttachment',subject});
      const r=await request(op,identity);
      if(r.status==='ok'&&op==='save_attachment')recordSupport('attachment');
      if(r.status==='ok'&&op==='save_all')recordSupport('attachment',r.data.saved||0);
      if(r.status==='dismissed' || op==='open_attachment') notifyFiles(null);
      else if(op==='save_all') notifyFiles({key:r.data.skipped?'attachmentsPartial':'attachmentsSaved',
        args:[r.data.saved,r.data.skipped],level:r.data.skipped?'alert':'status',subject});
      else notifyFiles({key:'attachmentSaved',subject});
    } catch(e) {
      const codes={exists:'attachmentExists','browse.attachment_limit':'attachmentLimit',no_association:'attachmentNoApp',save_only:'attachmentSaveOnly'};
      notifyFiles(e.message==='canceled'?null:{key:codes[e.message] ?? (op==='open_attachment'?'attachmentOpenFailed':'attachmentFailed'),
        level:'alert',code:e.message,subject});
    } finally {acting.current=false;setSaving(false);}
  }
  const rich=record.html_available || record.rtf_available || record.body_state.startsWith('html') || record.body_state==='truncated';
  const warnings = new Set();
  if(record.locale_encoding)warnings.add('fileLocaleEncoding');
  const securityNote={encrypted:'fileEncrypted',unverified:'fileUnverified',protected:'mailProtectedContent'}[record.security];
  if(securityNote)warnings.add(securityNote);
  const state = {missing:'viewer_missing',corrupt:'viewer_corrupt',unsupported:'viewer_unsupported'};
  const bodies = {'html-text':'viewer_simplified','rtf-text':'viewer_simplified','html-text-partial':'viewer_simplified_partial',
    'rtf-text-partial':'viewer_simplified_partial',unavailable:'viewer_unavailable',absent:'bodyAbsent',empty:'viewer_empty_body',
    'html-only':'viewer_html','rtf-only':'viewer_rtf',truncated:'bodyPreviewPartial'};
  if (state[record.state]) warnings.add(state[record.state]);
  if ((!rich || phase==='unavailable') && bodies[record.body_state]) warnings.add(bodies[record.body_state]);
  if (rich && phase==='unavailable' && !bodies[record.body_state]) warnings.add('preview_unavailable');
  if (rich && phase==='partial') warnings.add('preview_partial');
  if (rich && phase==='simplified') warnings.add('viewer_simplified');
  if (record.attachments_state!=='ok') warnings.add('viewer_metadata_unavailable');
  const files = record.attachments.filter(f=>!f.hidden).map(f=>({id:f.nid,name:f.name,icon:f.icon,
    kind:f.method===5?'message':null,
    nestedHint:standalone && f.by_value && !f.embedded_available && /\.eml$/i.test(f.name),
    unavailableReason:f.state==='unavailable'||f.method===5?'attachmentUnavailable':!f.by_value?'attachmentTypeUnsupported':null,
    available:(f.by_value||f.embedded_available) && f.state!=='unavailable',size:f.size_known?attachmentSize(f.size,lang):null}));
  const item=mail(record); item.subject ||= t('viewer_no_subject');
  if(record.item_kind)return <StructuredReader {...{record,session,t,lang,popout,onWindow}}>
    {record.calendar_roster&&<RecipientEnvelope {...{session,t}} nid={record.nid} to={record.recipients} cc={record.cc}/>}
    {record.locale_encoding&&<p role="status">{t('fileLocaleEncoding')}</p>}
    {securityNote&&<p role="status">{t(securityNote)}</p>}
    {files.length>0&&<AttachmentStrip {...{files,t,saving}} onFileAction={act}/>}</StructuredReader>;
  return <Letter item={item} t={t} lang={lang} files={files} body={record.body} terms={terms} warnings={[...warnings]} popout={popout}
    hideSaveMail={standalone}
    headerNote={excerpt || record.truncated ? <>{record.truncated && t('headingPartial')}{record.truncated && excerpt && <br/>}
      {excerpt && <SearchExcerpt value={excerpt} t={t} terms={terms}/>}</>:null}
    envelope={<RecipientEnvelope key={session+':'+record.nid} session={session} nid={record.nid} to={item.to} cc={item.cc} t={t} terms={terms}/>}
    onFileAction={act} saving={saving || savingMail} onSaveMail={canExportEml?saveMail:undefined} canExportMsg={canExportMsg} savingMail={savingMail}
    onSavePdf={()=>savePdf({session,items:new Map([[record.nid,item.subject]]),mode:'single',lang,t,notify:notifyFiles})}
    onCancelSave={()=>request('cancel_mail_save',{session}).catch(()=>{})}
    bodyViewport={rich && <BodyViewport session={session} nid={record.nid} phase={phase} setPhase={setPhase} text={record.body} terms={terms?.body} t={t}/>}/>;
}
// The reading pane follows selection, never scroll position or cache eviction.
function useDetail(kind,session,model,nid,day) {
  const [reply,setReply] = useState(null);
  const queue=useRef(Promise.resolve());
  useEffect(() => {
    if (!nid) return;
    let active=true;
    queue.current=queue.current.then(async()=>{
      if (!active) return;
      try {
        const m=await request('item',{session,nid,...(day?{window_day:day}:{})});
        if (m.session!==session || m.data.nid!==nid) throw Error('stale_session');
        if(active)setReply({kind,session,model,nid,ticket:m.id,data:m.data});
      }
      catch(e){if(active)setReply({kind,session,model,nid,error:problem(e.message)});}
    });
    return () => {active=false;};
  },[kind,session,model,nid,day]);
  return reply && reply.kind===kind && reply.session===session && reply.model===model && reply.nid===nid?reply:null;
}
// The source and its item key suffice. A mailbox may additionally invalidate its
// selection, decorate a search hit, or offer to pop out the current item.
function SourceReader({source,nid,selection=null,t,lang,notifyFiles,onDetail,...presentation}) {
  const [window,setWindow]=useState(null);
  const detail=useDetail(source.kind,source.session,selection,nid,window && window.nid===nid?window.day:0);
  const standalone=source.kind==='eml'||source.kind==='msg';
  useEffect(()=>{if(detail)onDetail?.(detail);},[detail,onDetail]);
  return detail?.data ? <RealLetter key={detail.ticket} session={source.session} record={detail.data}
    standalone={standalone} onWindow={day=>setWindow({nid,day})}
    canExportEml={source.export_eml} canExportMsg={source.export_msg} {...{t,lang,notifyFiles,...presentation}}/> :
    <State>{t(detail?.error || (nid?'viewer_loading':'chooseItem'))}</State>;
}
function DetachedReader() {
  const [info,setInfo]=useState(null),[error,setError]=useState(''),[notice,notifyFiles]=useState(null);
  const [languageOverride,setLanguageOverride]=useState('');
  const lang=languageOverride || info?.lang || resolveLanguage(navigator.languages),t=useMemo(()=>translate(lang),[lang]);
  useEffect(()=>{
    let live=true;
    request('reader_info').then(m=>{if(live)setInfo({...m.data,kind:m.data.source_kind,session:m.session});})
      .catch(e=>{if(live)setError(problem(e.message,e.kind));});
    const off=onSession((reason,data)=>{
      if(reason==='close_busy')notifyFiles({key:'viewer_busy',level:'warning'});
      if(reason==='reader_language')setLanguageOverride(data.lang);
      if(reason==='reader_terms')setInfo(old=>old?{...old,body_terms:data}:old);
      if(reason==='worker_failed'||reason==='source_changed'){setInfo(null);setError(problem(reason));notifyFiles(null);}
    });
    const escape=e=>{
      if(e.key==='Escape' && !e.defaultPrevented && !e.isComposing && !e.repeat && !document.querySelector('dialog[open]'))
        request('reader_close').catch(()=>{});
    };
    window.addEventListener('keydown',escape);
    return ()=>{live=false;off();window.removeEventListener('keydown',escape);};
  },[]);
  useEffect(()=>{document.documentElement.lang=lang;},[lang]);
  return <FluentProvider theme={webLightTheme}><WorkspaceHints/><SupportReminder lang={lang} t={t}/><main className="desktop detached-reader">
    <FileNotifications value={notice} t={t}/><section className="reading" aria-label={t('pane')}>
    {info?<SourceReader source={info} nid={info.nid} terms={{body:info.body_terms}} {...{lang,t,notifyFiles}}/>:<State>{t(error||'viewer_loading')}</State>}
    </section></main></FluentProvider>;
}
function Box({file,layout,t,lang,open,close,convert,notifyFiles,module,recoveryPreview=false}) {
  const session=file.session;
  const [folders,setFolders]=useState([]),[showAll,setShowAll]=useState(recoveryPreview||!!file.preview),[folderError,setFolderError]=useState('');
  const [foldersReady,setFoldersReady]=useState(false);
  const [folder,setFolder]=useState(0);
  const [pane,setPane]=useState('list');
  const folderList=useMemo(()=>module==='mail'?folderTree(folders,showAll,file.kind):
    folderTree(folders.filter(f=>f.module===module),true,file.kind),[folders,showAll,file.kind,module]);
  useEffect(()=>{
    let active=true;
    async function load() {
      const all=[];
      do {
        const {data}=await request('folders',{session,offset:all.length});
        if(!active) return;
        all.push(...data.folders);
        if(all.length>=data.total) break;
        if(!data.folders.length) throw Error('incomplete folders');
      } while(active);
      setFolders(all);setFoldersReady(true);
    }
    load().catch(e=>{if(active)setFolderError(problem(e.message));});
    return ()=>{active=false;};
  },[session]);
  useEffect(()=>{if(foldersReady) setFolder(prev=>folderList.some(f=>f.nid===prev)?prev:firstFolder(folderList));},
    [folderList,foldersReady]);
  const [view,setView]=useState(defaultListView);
  const search=useMailboxSearch(session,folder),scan=search.scan;
  const list=useRef(null);
  const model=useMailWindow(session,folder,scan,view,list);
  const pendingResults=scan && model.applied<scan.matches;
  const [start,end]=model.range(),selected=model.selected;
  const rows=Array.from({length:end-start},(_,i)=>model.row(start+i));
  const [detail,setDetail]=useState(null),[pendingOpen,setPendingOpen]=useState(null);
  const [menu,setMenu]=useState(null);
  const [folderMenu,setFolderMenu]=useState(null);
  const [checking,setChecking]=useState(false);
  const group=useMailSelection(model,e=>notifyFiles({key:problem(e.message),level:'alert'}));
  const ready=detail?.model===model && detail.nid===selected?.nid && !!detail.data;
  useEffect(()=>{
    if(!pendingOpen)return;
    if(pendingOpen.model!==model || pendingOpen.nid!==selected?.nid){setPendingOpen(null);return;}
    if(detail?.model!==model || detail.nid!==pendingOpen.nid)return;
    setPendingOpen(null);
    if(detail.data)request('reader_open',{session,nid:pendingOpen.nid,lang,terms:scan?.terms?.body||[]})
      .catch(e=>notifyFiles({key:problem(e.message),level:'alert'}));
  },[pendingOpen,model,selected?.nid,detail,session,lang,notifyFiles,scan?.terms]);
  async function context(e,index,row) {
    e.preventDefault();
    if(row.item_kind)return;
    const rect=new DOMRect(e.clientX,e.clientY,0,0),epoch=model.epoch;
    if(await group.settled()===false)return;
    if(model.epoch!==epoch || !model.notify)return;
    if(!group.has(row.nid))group.select(index);
    const items=group.current();
    if(items.size===1 && model.selected?.nid!==row.nid)model.choose(index);
    setMenu({model,items,point:{getBoundingClientRect:()=>rect}});
  }
  function closeMenu(){setMenu(null);list.current?.focus({preventScroll:true});}
  function popout() {
    request('reader_open',{session,nid:selected.nid,lang,terms:scan?.terms?.body||[]}).catch(e=>notifyFiles({key:problem(e.message),level:'alert'}));
  }
  const listDate=useMemo(()=>listDateFormatter(lang),[lang]);
  function navigate(e) {
    if(e.ctrlKey && !e.shiftKey && !e.altKey && !e.metaKey && e.key.toLowerCase()==='a') {
      e.preventDefault();if(!e.repeat)group.selectAll();return;
    }
    if (!model.total || model.error && !selected) return;
    if (e.key==='Enter' && selected) {setPane('reader');return;}
    const current=model.target??selected?.index??0;
    const moves={ArrowDown:current+1,ArrowUp:current-1,Home:0,End:model.total-1};
    if (!Object.hasOwn(moves,e.key)) return;
    e.preventDefault();
    const next=Math.max(0,Math.min(model.total-1,moves[e.key])),el=e.currentTarget;
    if(next*ROW<model.top) el.scrollTop=model.scrollOffset(next*ROW,el.clientHeight);
    else if((next+1)*ROW>model.top+el.clientHeight) el.scrollTop=model.scrollOffset((next+1)*ROW-el.clientHeight,el.clientHeight);
    group.reset();model.readScroll(el.scrollTop,el.clientHeight);model.choose(next);
  }
  function changeView(next) {
    if (next.filter===view.filter && next.by===view.by && next.descending===view.descending) return;
    setView(next);
  }
  function switchFolder(id){search.clear();setFolder(id);setPane('list');}
  function toggleFolders() {
    const next=!showAll,list=folderTree(folders,next,file.kind);
    if(!list.some(f=>f.nid===folder)) switchFolder(firstFolder(list));
    setShowAll(next);
  }
  return <>
    {checking&&<PstCheck file={file} t={t} dismiss={()=>setChecking(false)}/>}
    <div className="pane-switch">{['nav','list','reader'].map((p,i)=><button key={p} aria-pressed={pane===p} onClick={()=>setPane(p)}>{t(['folders','normal','pane'][i])}</button>)}</div>
    <main className="workspace" data-active={pane}>
      <nav className="navigation" aria-label={t('folders')} data-pane="nav">
        {!recoveryPreview && <div className="collection"><Menu positioning="below-start"><MenuTrigger disableButtonEnhancement>
          <button className="mailbox-menu"><span className="mailbox-name"><b>{file.name}</b><small>{file.kind.toUpperCase()} · {t('viewer_readonly')}</small></span><ChevronDown16Regular className="mailbox-chevron"/></button>
        </MenuTrigger><MenuPopover><MenuList><MenuItem onClick={open}>{t('openOst')}</MenuItem>
          <MenuItem onClick={()=>open('file')}>{t('openMailFile')}</MenuItem>
          {file.kind==='ost'&&<MenuItem onClick={()=>convert(session)}>{t('convertToPst')}</MenuItem>}
          {file.kind==='pst'&&!file.preview&&<MenuItem onClick={()=>setChecking(true)}>{t('checkPst')}</MenuItem>}
          {module==='mail'&&<MenuItem onClick={toggleFolders}>{t(showAll?'closeAllOstFoldersView':'showAllOstFolders')}</MenuItem>}
          <MenuItem onClick={close}>{t('viewer_close_mailbox')}</MenuItem></MenuList></MenuPopover></Menu></div>}
        <div className="folder-heading eyebrow">{t(showAll&&!recoveryPreview?'allOstFolders':'folders')}</div>
        {folderList.map(f=><div className="folder-line" key={f.nid} data-current={f.nid===folder} style={{marginInlineStart:Math.min(4,f.depth)*10}}>
          <button data-folder={f.nid} onClick={()=>switchFolder(f.nid)} onContextMenu={e=>{
            if(!file.export_eml&&!file.export_msg)return;
            e.preventDefault();const rect=new DOMRect(e.clientX,e.clientY,0,0);
            setFolderMenu({nid:f.nid,point:{getBoundingClientRect:()=>rect}});
          }} aria-current={f.nid===folder?'page':undefined}><Folder20Regular/><span>{f.name||t('viewer_folder')}</span><small>{f.normal}</small></button></div>)}
        {folderMenu&&<FolderExport target={folderMenu} close={()=>setFolderMenu(null)} {...{folders,file,t}} notify={notifyFiles}/>}
        {folderError ? <State>{t(folderError)}</State> : !foldersReady ? <State>{t('viewer_loading')}</State> :
          !showAll && !folderList.length && folders.length>0 && (module==='mail'?<Button onClick={toggleFolders}>{t('showAllOstFolders')}</Button>:<State>{t('viewer_empty_folder')}</State>)}
      </nav>
      <Splitter value={layout.nav} update={layout.setNav} min={layout.navMin} max={layout.navMax} label={t('folders')}/>
      <section className="listing" data-pane="list" aria-label={t('normal')}>
        <SearchHeader embedded ready={!!folder} active={!!scan} {...search} t={t} listRef={list}
          prompt={t(module==='people'?'findContacts':module==='calendar'?'findCalendar':'search_prompt')}
          people={[...new Set(rows.map(row=>row?.sender).filter(Boolean))].slice(0,3)}/>
        <ListBar view={view} change={changeView} t={t}/>
        {scan && !scan.error && <div className="list-search-status">
          <span data-hint={scan.text}>{t(scan.status==='running'?'search_scanning':scan.status==='stopped'?'search_canceled':'search_finished')} · {t('search_counts',scan.scanned,scan.matches)}</span>
          {scan.status==='running' && <button type="button" onClick={search.stop}>{t('search_cancel')}</button>}
          <small>{t(scan.bodySearch?'search_body':'bodyExcluded')}</small>
        </div>}
        {model.error && <div className="list-search-status" role="status">{t(problem(model.error.code))}
          <button onClick={()=>model.retry()}>{t('retryRecipients')}</button></div>}
        <div className="desktop-list" ref={list} role="listbox" aria-multiselectable="true" aria-label={t('normal')} tabIndex={0}
          aria-activedescendant={selected && rows.some(r=>r?.nid===selected.nid)?'m-'+selected.nid:undefined}
          aria-keyshortcuts="Control+A"
          aria-busy={group.busy || (!model.error && (!!model.load && model.total===null || pendingResults || rows.some(r=>!r)))}
          onScroll={e=>{const el=e.currentTarget;if(el.clientHeight)model.readScroll(el.scrollTop,el.clientHeight);}} onKeyDown={navigate}>
          {scan?.error ? <State>{t(problem(scan.error))}</State>
            : !model.error && !model.total && !pendingResults && scan?.status!=='running' && <State>{t(foldersReady && !folder?'noMailFolders':!file.total || model.total===0
              ? (view.filter!=='all'?'listNoMatches':scan?'search_no_matches':'viewer_empty_folder'):'viewer_loading')}</State>}
          <div className="row-space" style={{height:model.scrollHeight(),overflow:'clip'}}>
          {rows.map((row,i)=>{const index=start+i,style={top:model.scrollOffset()+(index*ROW-model.top),height:ROW};
            if(!row) return <div key={index} className="message-row row-pending" aria-hidden="true" style={style}/>;
        const m=mail(row);if(row.item_kind){m.person=t(row.item_kind);if(row.item_kind==='contact'||row.item_kind==='group')m.subject=row.display_name||m.subject;}
        const outgoing=row.from_me && module==='mail';
        const person=outgoing?(m.to||'').trim():m.person;
        const avatar=outgoing?{...m,person:person.split(/[;；]/u,1)[0]}:m;
        return <div className="message-row" role="option" id={'m-'+row.nid} key={index} style={style}
            data-active-row={selected?.nid===row.nid}
            aria-posinset={index+1} aria-setsize={model.total} aria-selected={group.has(row.nid)} data-unread={row.read===false}
            onMouseDown={e=>{if(e.button===0 && (e.shiftKey||e.ctrlKey))e.preventDefault();}}
            onContextMenu={e=>context(e,index,row)}
            onDoubleClick={()=>{model.choose(index);setPendingOpen({model,nid:row.nid});}}
            onClick={e=>{group.select(index,e);if(!e.ctrlKey&&!e.shiftKey)setPane('reader');list.current?.focus({preventScroll:true});}}>
            <Avatar item={avatar}/><div className="row-lines"><div className="row-top"><strong data-hint={outgoing?person:undefined}><SearchHit value={person} terms={outgoing?scan?.terms.to:scan?.terms.from}/>{!person && '—'}</strong><time>{listDate(m.date)}</time></div>
            <div className="row-subject"><span>{m.subject?<SearchHit value={m.subject} terms={scan?.terms.subject}/>:t('viewer_no_subject')}</span>{row.attachment && <Attach16Regular/>}</div>
            <small>{row.match_excerpt?<SearchExcerpt value={row.match_excerpt} t={t} terms={scan?.terms} compact/>:
              outgoing && row.item_kind?m.person:
              outgoing?<>{t('viewer_sender')} · <SearchHit value={m.person} terms={scan?.terms.from}/></>:
              <SearchHit value={m.to} terms={scan?.terms.to}/>}</small></div></div>;})}
          </div>
        </div>
        <RowSaveMenu menu={menu?.model===model?menu:null} close={closeMenu} t={t} file={file} ready={ready}
          pdf={mode=>{closeMenu();savePdf({session,items:menu.items,mode,lang,t,notify:notifyFiles,model,name:file.name});}}
          save={format=>{closeMenu();saveRows(session,menu.items,format,notifyFiles);}}/>
      </section>
      <Splitter value={layout.list} update={layout.setList} min={layout.listMin} max={layout.listMax} label={t('normal')}/>
      <section className="reading" data-pane="reader" aria-label={t('pane')} key={selected?.nid ?? 0}>
        <SourceReader source={file} nid={selected?.nid} selection={model} onDetail={setDetail} excerpt={selected?.excerpt} terms={scan?.terms} {...{t,lang,notifyFiles,popout}}/>
      </section>
    </main>
  </>;
}

const moduleIcons={mail:Mail24Regular,people:Person24Regular,calendar:Calendar24Regular,center:Attach24Regular};

function ModuleStart({name,label,lang,choosing,open,home}){
  const Icon=moduleIcons[name],w=key=>workspaceText(lang,key);
  return <main className="multi module-start" aria-label={label}>
    <header>
      <h2><Icon/>{label}</h2>
      <button type="button" className="leave" disabled={choosing} onClick={home}><Home20Regular/>{w('returnHome')}</button>
    </header>
    <MailboxStart title={w(name)} hint={w('selectFile')} badge={name==='mail'?null:Icon}>
      <button type="button" className="accent" disabled={choosing} onClick={()=>open('module',name)}>
        <Add20Regular/>{w('loadFile')}
      </button>
    </MailboxStart>
  </main>;
}

function Desktop() {
  const started=useRef(false);
  const layout=useMailLayout();
  const [lang,setLang]=useState(()=>resolveLanguage(navigator.languages)), t=useMemo(()=>translate(lang),[lang]);
  const [file,setFile]=useState(null),[progress,setProgress]=useState(null);
  const [module,setModule]=useState('mail');
  const [startModule,setStartModule]=useState(null);
  const moduleLabel=key=>key==='center'?centerText(lang,'center'):t(key==='people'?'contacts':key);
  // Keep the mailbox tree and selection mounted while viewing MCP.
  const [showMcp,setShowMcp]=useState(false);
  const [mcpNotice,setMcpNotice]=useState(false);
  async function enterMcp(){
    if(showMcp)return;
    const response=await request('mcp',{action:'notice'}).catch(()=>null);
    if(response?.data?.acknowledged===true)setShowMcp(true);
    else setMcpNotice(true);
  }
  const [choosing,setChoosing]=useState(false);
  const [tools,setTools]=useState(false);
  const [workspace,setWorkspace]=useState(null);
  const [workspaceError,setWorkspaceError]=useState('');
  const scanStep=useRef(null);
  useEffect(()=>{
    if(!workspaceError)return;
    const timer=setTimeout(()=>setWorkspaceError(''),4000);
    return ()=>clearTimeout(timer);
  },[workspaceError]);
  const lastReader=useRef(null);
  const dashboard=!!workspace&&(!file||!!workspace.retained);
  const canReopen=dashboard&&!file&&!workspace.saving&&workspace.sources.some(s=>
    s.id===lastReader.current&&!['invalid','error','queued','active'].includes(s.state));
  const restoreReader=useCallback(()=>{
    setShowMcp(false);
    setWorkspace(current=>file?.workspace&&current?{...current,retained:false}:null);
  },[file?.workspace]);
  const showModule=useCallback(key=>{
    setShowMcp(false);
    if(workspace?.retained)restoreReader();
    setModule(key);
  },[workspace?.retained,restoreReader]);
  async function commitWorkspace(){
    const {data}=await request('workspace',{action:'enter',offset:workspace?.offset||0});
    setWorkspace(data);setFile(null);
  }
  const canStart=!file&&(!workspace||(!workspace.sources.length&&!workspace.busy&&!workspace.saving));
  function moduleDisabled(key){
    if(choosing||tools)return true;
    if(file)return key==='center'&&!file.center;
    return !canStart&&!(key==='mail'&&(canReopen||showMcp&&!workspace));
  }
  async function selectModule(key){
    if(file)return showModule(key);
    if(!canStart&&!canReopen)return setShowMcp(false);
    setChoosing(true);setWorkspaceError('');
    try{
      if(canReopen){
        await activateSource({job:workspace.job,revision:workspace.revision,source:lastReader.current});
        return;
      }
      if(workspace){
        // The native file picker is unavailable until the empty dashboard is closed.
        await request('workspace',{action:'leave'});
        setWorkspace(null);
      }
      setShowMcp(false);setStartModule(key);
    }catch(e){setWorkspaceError(workspaceBlock(e.message)||'error');}
    finally{setChoosing(false);}
  }
  const multiTitle=workspaceText(lang,file?.workspace?'back':'workspace');
  async function enterWorkspace(){
    if(choosing)return;
    setChoosing(true);setWorkspaceError('');
    try{
      // Stop scheduling new scan steps and let the in-flight read settle.
      // A slow worker must not lock navigation indefinitely.
      if(scanStep.current){
        let timeout;
        try{
          await Promise.race([scanStep.current,new Promise(resolve=>{timeout=setTimeout(resolve,1200);})]);
        }finally{clearTimeout(timeout);}
      }
      const {data}=await request('workspace',{action:file?'inspect':'enter',offset:workspace?.offset||0});
      lastReader.current=file?data.current:null;
      setStartModule(null);
      setWorkspace(data);
      if(!data.retained)setFile(null);
    }catch(e){setWorkspaceError(workspaceBlock(e.message)||'error');}
    finally{setChoosing(false);}
  }
  async function activateSource(fields){
    setChoosing(true);
    try{
      const {session,data}=await request('workspace',{action:'activate',lang,...fields},setProgress);
      setShowMcp(false);setModule('mail');
      lastReader.current=fields.source;
      setFile({...data,session,kind:data.source_kind,total:data.folders});
    }finally{setChoosing(false);setProgress(null);}
  }
  const [prompt,setPrompt]=useState(null);
  const [fileNotice,setFileNotice]=useState(null);
  const [dock,setDock]=useState(null);
  useEffect(()=>onConversion(d=>setDock(d.docked?d:null)),[]);
  const convert=session=>(Number.isSafeInteger(session)?request('conversion_current',{lang,session}):
    request('conversion_open',{lang})).catch(e=>setFileNotice({key:problem(e.message),level:'alert'}));
  const recover=failed=>request(failed?'recovery_failed':'recovery_open',{lang})
    .catch(e=>setFileNotice({key:problem(e.message),level:'alert'}));
  const verify=()=>request('recovery_current',{session:file.session,lang})
    .catch(e=>setFileNotice({key:problem(e.message),level:'alert'}));
  const activePick=useRef(null);
  useEffect(()=>{document.documentElement.lang=lang;publishLanguage(lang);},[lang]);
  const open=useCallback(async(event,token)=>{
    if (activePick.current && event!=='rebuilt') return;
    const ticket=Symbol();activePick.current=ticket;setChoosing(true);setFileNotice(null);
    try {
      const [op,fields]=event==='recent'?['recent_open',{lang,token}]:event==='startup'?['startup',{lang}]:
        event==='rebuilt'?['open_rebuilt',{ticket:token}]:event==='file'?['pick_file',{lang}]:['pick',{}];
      const m=await request(op,fields,update=>{
        if (activePick.current===ticket) {setFile(null);setProgress(update);}
      });
      if (activePick.current===ticket && m.status==='ok') {
        if(m.data.detached)return;
        const center=m.data.center===true&&!m.data.preview;
        const target=event==='module'?token:'mail';
        setStartModule(null);
        showModule(target==='center'&&!center?'mail':target);
        setFile({kind:m.data.source_kind??'',session:m.session,name:m.data.name,total:m.data.folders,
          center,preview:m.data.preview,export_eml:m.data.export_eml===true,export_msg:m.data.export_msg===true});
      }
    } catch(e){if(activePick.current===ticket && e.message!=='canceled'){
      if(event==='recent' && e.message==='recent.missing')return 'missing';
      const reason=problem(e.message,e.kind);
      if(e.recoverable)setPrompt({reason,name:e.sourceName});
      else setFileNotice({key:reason,level:'alert'});
    }}
    finally {if(activePick.current===ticket){activePick.current=null;setChoosing(false);setProgress(null);}}
  },[lang,showModule]);
  useEffect(()=>onSession((reason,data)=>{
    if(reason==='close_busy'){setFileNotice({key:'viewer_busy',level:'warning'});return;}
    if(reason==='workspace_return'){setWorkspace(data);setFile(null);return;}
    if (reason==='rebuilt_ready') {setPrompt(null);open('rebuilt',data.ticket);return;}
    // Retain the old view until the worker actually reads the replacement.
    if (reason==='replacing') return;
    setFile(null);
    if (reason!=='closed') {
      activePick.current=null;setChoosing(false);setProgress(null);setPrompt(null);setFileNotice({key:problem(reason),level:'alert'});
    }
  }),[open]);
  useEffect(()=>{if(!started.current && location.pathname==='/open.html'){
    started.current=true;open('startup');
  }},[open]);
  async function close() {
    activePick.current=null;setChoosing(false);setProgress(null);setFile(null);setFileNotice(null);
    try {
      await request('close');
      if(file?.workspace){
        if(workspace?.sources.length<=1)setWorkspace(null);
        else setWorkspace((await request('workspace',{action:'list'})).data);
      }
    }catch(e){setFileNotice({key:problem(e.message),level:'alert'});}
  }
  return <FluentProvider theme={webLightTheme}><WorkspaceHints/><div className="app desktop" style={layout.style}>
    <SupportReminder launch lang={lang} t={t} blocked={!!(choosing||prompt||mcpNotice||tools||workspace?.saving)}/>
    <FileNotifications value={fileNotice} t={t}/>
    {mcpNotice&&<McpNotice lang={lang} cancel={t('dialogCancel')} onDismiss={()=>setMcpNotice(false)}
      onContinue={()=>{setMcpNotice(false);setShowMcp(true);}}/>}
    {prompt && <RecoveryPrompt title={t(prompt.reason)} name={prompt.name} question={t('recoveryQuestion')}
      cancel={t('dialogCancel')} confirm={t('openRecovery')} dismiss={()=>setPrompt(null)} accept={()=>{setPrompt(null);recover(true);}}/>}
    <div className="app-frame"><aside className="view-rail">{Object.entries(moduleIcons).map(([key,Icon])=>
      <IconCommand key={key} className="module-button" data-module={key} tooltipPosition="after"
        aria-pressed={!showMcp&&!dashboard&&(file?module:startModule)===key}
        disabled={moduleDisabled(key)} label={moduleLabel(key)} onClick={()=>selectModule(key)} icon={<Icon/>}/>)}
      {!file?.preview&&<IconCommand className="module-button" data-workspace="enter" tooltipPosition="after"
        label={multiTitle} icon={<MailboxesIcon/>} aria-pressed={!showMcp&&dashboard}
        disabled={choosing||dashboard&&!showMcp||tools} onClick={()=>{
          setShowMcp(false);
          if(!dashboard)enterWorkspace();
        }}/>}
      <IconCommand className="module-button" data-module="mcp" tooltipPosition="after"
        label={mcpText(lang).title} icon={<PlugConnected24Regular/>}
        aria-pressed={showMcp} disabled={choosing||tools}
        onClick={enterMcp}/>
      <div className="rail-preferences">
        <LanguageMenu label={t('language')} lang={lang} setLang={setLang}/><AboutProduct t={t} lang={lang}/></div>
    </aside><div className="module-stage" ref={layout.stage}>
      {showMcp&&<McpWindow lang={lang}/>}
      {!showMcp&&workspaceError&&<button role="alert" className="multi-error" onClick={()=>setWorkspaceError('')}>
        {workspaceError==='error'?t('workspaceFailed'):workspaceText(lang,workspaceError)} ×</button>}
      {workspace&&<MultiWorkspace {...{lang,t,choosing,progress,activateSource,commitWorkspace,restoreReader}} hidden={showMcp||!dashboard}
        data={workspace} update={setWorkspace}/>}
      {showMcp&&!file?null
      :file ? <div className="mail-view" hidden={showMcp||dashboard} inert={choosing||showMcp||dashboard}>{file.preview && <aside className="index-preview">
          <div><strong role="status">{t('previewFound',file.preview.found.toLocaleString(lang))}</strong>
            <details><summary>{t('reviewDamage')}</summary><p>{t('previewExplanation')}</p>
              <p>{t('indexFindings',...[file.preview.relocated,file.preview.missing,file.preview.ambiguous].map(n=>n.toLocaleString(lang)))}</p>
              <code>{file.preview.field} · 0x{file.preview.offset.toString(16).toUpperCase()}</code></details></div>
          <Button onClick={verify}>{t('repairPreview')}</Button></aside>}
          {module!=='center'&&<Box key={file.session+':'+module} {...{file,layout,t,lang,open,close,convert,module}} notifyFiles={setFileNotice}/>}
          {file.center&&<AttachmentCenter key={file.session} active={module==='center'} pauseScan={choosing||dashboard}
            {...{file,lang,t,scanStep}}/>}</div>
        : workspace?null:
          startModule&&!progress?<ModuleStart name={startModule} label={moduleLabel(startModule)} {...{lang,choosing,open}} home={()=>setStartModule(null)}/>:
          <main className={progress?'session-state':'session-state launch-home'}><img className="launch-mark" src={mark} width="72" height="72" alt=""/><h2 id="open-status" role="status">{progress?t(progress.phase==='preview_index'?(progress.step===2?'scanLocateIndex':'scanWalkIndex'):progress.phase==='read'?'readingOst':'indexingOst'):'OpenMailStudio'}</h2>
          {progress && <div className="open-progress"><ProgressBar thickness="large" aria-labelledby="open-status" value={progress.completed??progress.bytes} max={progress.total||1}/>
            {progress.total>0 && <span>{Math.floor(100*(progress.completed??progress.bytes)/progress.total)}%</span>}</div>}
          {progress?<Button onClick={close}>{t('viewer_cancel')}</Button>:<div className="launch-actions">
            {[[FolderOpen24Regular,'OST / PST','openOst',open],[Mail24Regular,'EML / MSG','openMailFile',()=>open('file')],
              [MailboxesIcon,workspaceText(lang,'launchDetail'),'workspace',enterWorkspace],
              [ArrowSwap24Regular,t('launchConvertDetail'),'conversion',convert],
              [ArrowCounterclockwise24Regular,t('launchRepairDetail'),'pst_recovery',()=>recover(false)]].map(([Icon,format,key,act])=>
              <button key={key} data-launch={key} disabled={choosing||key==='workspace'&&tools} onClick={act}
                aria-description={format}>
                <Icon aria-hidden="true"/><small aria-hidden="true">{format}</small>
                <strong>{key==='workspace'?workspaceText(lang,'launch'):t(key==='conversion'?'launchConvertTitle':key)}</strong></button>)}
            <ArchiveLaunch lang={lang} disabled={choosing} open={async()=>{
              try{
                const {data}=await request('archive',{action:'reset'});
                if(data?.error)throw new Error(data.error);
                setTools(true);
              }catch(e){setFileNotice({key:problem(e.message),level:'alert'});}
            }}/>
          </div>}
          {tools&&<ArchiveTools lang={lang} t={t} close={()=>setTools(false)}/>}
          {!progress && <RecentFiles t={t} disabled={choosing} open={id=>open('recent',id)}/>}
          </main>}
    </div></div>
    {dock&&<footer><button className="conversion-dock" onClick={convert}>
      OST → PST · {phaseLabel(dock,t)}</button></footer>}
  </div></FluentProvider>;
}
createRoot(document.getElementById('root')).render(location.pathname==='/convert.html'?<Conversion/>:
  location.pathname==='/recovery.html'?<Recovery Mailbox={Box} problem={problem}/>:location.pathname==='/reader.html'?<DetachedReader/>:<Desktop/>);
