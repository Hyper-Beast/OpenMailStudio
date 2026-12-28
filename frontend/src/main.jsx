import { useCallback, useEffect, useLayoutEffect, useMemo, useRef, useState } from 'react';
import {WorkspaceHints} from './WorkspaceHints.jsx';
import { createRoot } from 'react-dom/client';
import { Badge, Button, FluentProvider, Spinner, webLightTheme } from '@fluentui/react-components';
import { Archive20Regular, Beaker20Regular, ChevronDown16Regular, ChevronRight16Regular,
  Dismiss20Regular, Document20Regular, Folder20Regular, Mail20Regular, MailInbox20Regular,
  Send20Regular, ShieldLock20Regular, Warning24Regular } from '@fluentui/react-icons';
import { folders, items, lists, source } from './mailbox.mjs';
import { beginScan, nextBatch, parseQuery } from './search.mjs';
import { defaultIncludeBody } from './query.mjs';
import { resolveLanguage, translate } from './locale.mjs';
import { Reader, useReaders } from './Reader.jsx';
import { MessageList } from './MessageList.jsx';
import {highlightTerms} from './query.mjs';
import { SearchHeader } from './SearchHeader.jsx';
import { useMailLayout } from './useMailLayout.js';
import { Splitter } from './Splitter.jsx';
import { RecordView, ViewRail } from './MailboxViews.jsx';
import { MailboxMenu } from './MailboxMenu.jsx';
import { LanguageMenu } from './Appearance.jsx';
import './workspace.css';
import './controls.css';

const folderIcons = { inbox: MailInbox20Regular, sent: Send20Regular, archive: Archive20Regular,
  empty: Document20Regular, samples: Beaker20Regular };
function Mark() { return <span className="mark" aria-hidden="true"><Mail20Regular/></span>; }
function Modal({ title, children, close, closeLabel, trigger }) {
  const ref = useRef(null);
  useEffect(() => {
    const el = ref.current; el.showModal();
    return () => { el.close(); if (trigger?.isConnected) trigger.focus({preventScroll:true}); };
  }, [trigger]);
  return <dialog ref={ref} aria-labelledby="dialog-title" onCancel={e => { e.preventDefault(); close(); }}>
    <div className="dialog-heading"><h2 id="dialog-title">{title}</h2>
      <Button appearance="subtle" icon={<Dismiss20Regular/>} aria-label={closeLabel} onClick={close}/></div>
    {children}
  </dialog>;
}

const panes = ['nav','list','reader'];
function Workspace({ active, t, lang, clearDraft, scan, setScan, scanKey, folder, setFolder, onAction, layout, listRef }) {
  const [expanded, setExpanded] = useState(true);
  const [, refresh] = useState(0);
  const [mobilePane, setMobilePane] = useState('list');
  const navRef = useRef(null), readRef = useRef(null);
  const positions = useRef(new Map());
  const searchPosition = useRef({key:null, value:null});
  if (searchPosition.current.key !== scanKey) searchPosition.current = { key:scanKey, value:{top:0, selected:null} };
  if (!positions.current.has(folder)) positions.current.set(folder, { top:0, selected:lists[folder][0] ?? null });
  const memory = scan ? searchPosition.current.value : positions.current.get(folder);
  const ids = scan ? scan.hits : lists[folder];
  const selected = memory.selected ?? ids[0] ?? null;
  const selectedItem = items.get(selected);
  const readers = useReaders(t, lang);
  function chooseFolder(id) {
    clearDraft(); setFolder(id); setMobilePane('list');
    if (matchMedia('(max-width:760px)').matches) focusPane(1);
  }
  const focusPane = useCallback(i => {
    setMobilePane(panes[i]);
    requestAnimationFrame(() => [navRef,listRef,readRef][i].current?.focus({preventScroll:true}));
  }, [listRef]);
  useEffect(() => {
    if (!active) return;
    function key(e) {
      if (document.querySelector('dialog[open]')) return;
      if (e.key === 'F6') {
        e.preventDefault();
        const current = panes.indexOf(document.activeElement?.closest('[data-pane]')?.dataset.pane);
        focusPane(current < 0 ? (e.shiftKey ? 2 : 0) : (current + (e.shiftKey ? 2 : 1)) % 3);
      }
      if (e.ctrlKey && e.altKey && ['ArrowLeft','ArrowRight'].includes(e.key)) {
        e.preventDefault(); const d = e.key === 'ArrowLeft' ? -16 : 16;
        if (e.shiftKey) layout.setList(layout.list+d);
        else layout.setNav(layout.nav+d);
      }
    }
    window.addEventListener('keydown', key); return () => window.removeEventListener('keydown',key);
  }, [active,layout,focusPane]);
  useLayoutEffect(() => { if (readRef.current) readRef.current.scrollTop = 0; }, [selected]);
  useLayoutEffect(() => { if (scanKey > 0) setMobilePane('list'); }, [scanKey]);
  const searchLabel = scan && t({running:'search_scanning',done:'search_finished',canceled:'search_canceled'}[scan.status]);
  return <>
    <div className="pane-switch">{panes.map((p,i) => <button key={p} aria-pressed={p === mobilePane}
      onClick={() => focusPane(i)}>{t(['folders','normal','pane'][i])}</button>)}</div>
    <main className="workspace" data-active={mobilePane}>
      <nav className="navigation" data-pane="nav" aria-label={t('folders')}>
        <div className="collection"><MailboxMenu identity t={t} onAction={onAction}/></div>
        <div className="folder-heading eyebrow">{t('folders')}</div>
        {folders.filter(f => !f.parent || expanded).map(f => {
          const Icon = folderIcons[f.id] || Folder20Regular;
          return <div key={f.id} className={'folder-line' + (f.parent ? ' child' : '')} data-current={f.id === folder}>
            {f.id === 'projects' && <button className="disclosure" ref={!expanded && folders.some(child => child.id === folder && child.parent === f.id) ? navRef : undefined}
              aria-label={t('projects')} aria-expanded={expanded}
              onClick={() => setExpanded(!expanded)}>{expanded ? <ChevronDown16Regular/> : <ChevronRight16Regular/>}</button>}
            <button ref={f.id === folder ? navRef : undefined} aria-current={f.id === folder ? 'page' : undefined}
              data-folder={f.id} onClick={() => chooseFolder(f.id)}><Icon/><span>{t(f.id)}</span><small>{f.count}</small></button>
          </div>;
        })}
        <div className="nav-base"><ShieldLock20Regular/>{t('viewer_readonly')}</div>
      </nav>
      <Splitter value={layout.nav} update={layout.setNav} min={layout.navMin} max={layout.navMax} label={t('folders')}/>
      <section className="listing" data-pane="list" aria-label={t('normal')}
        onKeyDown={e => { if (scan && e.key === 'Escape') {
          e.preventDefault(); clearDraft(); requestAnimationFrame(() => listRef.current?.focus({preventScroll:true}));
        } }}>
        {scan && <div className="search-progress">
          <div className="search-context"><strong>{scan.query || t('listFilter')}</strong> · {scan.scope === 'all' ? t('allFolders') : t(scan.folder)}{scan.scope === 'subfolders' && ' + ' + t('subfolders')} · {t(scan.criteria.body || (scan.query && scan.includeBody) ? 'search_body' : 'bodyExcluded')}</div>
          <div role="status"><b>{searchLabel}</b><br/>{t('search_counts',scan.checked,scan.hits.length)}</div>
          {scan.status === 'running' && <Button size="small" onClick={() => setScan(s => s && {...s,status:'canceled'})}>{t('search_cancel')}</Button>}
          <Button size="small" onClick={clearDraft}>{t('search_clear')}</Button></div>}
        <MessageList key={scan ? 'search:'+scanKey : folder} ids={ids} selected={selected} lang={lang} terms={scan && highlightTerms(scan.query,scan.criteria,scan.includeBody)}
          folderLabel={scan && scan.scope !== 'folder' ? t : null}
          onSelect={id => { memory.selected = id; refresh(v => v+1); }} memory={memory} listRef={listRef}
          activateReader={() => { if (matchMedia('(max-width:760px)').matches) focusPane(2); }} open={readers.open} label={t(scan ? 'results' : 'normal')}
          empty={scan ? (scan.status === 'running' ? searchLabel : t('search_no_matches')) : t('viewer_empty_folder')}/>
      </section>
      <Splitter value={layout.list} update={layout.setList} min={layout.listMin} max={layout.listMax} label={t('normal')}/>
      <section className="reading" ref={readRef} data-pane="reader" tabIndex={0} aria-label={t('pane')}>
        {readers.blocked && <div className="notice" role="alert">{t('windowError')}</div>}
        <Reader item={selectedItem} t={t} lang={lang} popout={readers.open}/>
      </section>
    </main>
    {readers.portals}
  </>;
}

function App() {
  const [lang, setLang] = useState(() => resolveLanguage(navigator.languages));
  const t = useMemo(() => translate(lang), [lang]);
  const [mode, setMode] = useState('ready'), [generation, reset] = useState(0);
  const [modal, setModal] = useState(null);
  const [query,setQuery] = useState(''), [scope,setScope] = useState('folder'), [include,setInclude] = useState(defaultIncludeBody);
  const [recent,setRecent] = useState([]);
  const [draft,setDraft]=useState({});
  const layout = useMailLayout();
  const listRef = useRef(null);
  const [scan, setScan] = useState(null), [scanKey, setScanKey] = useState(0);
  const [folder,setFolder] = useState('inbox');
  const [view,setView] = useState('mail');
  const mailActive = view === 'mail';
  const ready = mode === 'ready';
  useEffect(() => { document.documentElement.lang = lang; document.title = 'OpenMailStudio · ' + t('demo'); }, [lang,t]);
  useEffect(() => {
    if (mode !== 'loading') return;
    const timer = setTimeout(() => setMode('ready'),650);
    return () => clearTimeout(timer);
  }, [mode,generation]);
  useEffect(() => {
    if (scan?.status !== 'running') return;
    const timer = setTimeout(() => setScan(current => current === scan ? nextBatch(current) : current),135);
    return () => clearTimeout(timer);
  }, [scan]);
  function clearDraft() {
    setQuery(''); setScan(null); setDraft({}); setInclude(defaultIncludeBody);
  }
  function changeSession(next) {
    clearDraft(); setRecent([]); setScope('all'); setInclude(defaultIncludeBody); setFolder('inbox'); setView('mail');
    reset(g => g+1); setMode(next); setModal(null);
  }
  function submit(value,criteria) {
    const terms = value.trim()?parseQuery(value):[];
    if (!ready || !terms || (!terms.length && !Object.keys(criteria).length)) return false;
    const text = value.trim();
    setQuery(text); setScanKey(k => k+1);
    if(text) setRecent(prev => [text,...prev.filter(s => s !== text)].slice(0,6));
    setScan(beginScan(text,terms,folder,scope,include,criteria)); return true;
  }
  const modeText = {loading:'viewer_loading', changed:'viewer_source_changed', exited:'viewer_worker_failed', closed:'sampleHint'};
  return <FluentProvider theme={webLightTheme}><WorkspaceHints/><div className="app" style={layout.style}>
    {mailActive && <SearchHeader key={generation} active={!!scan} {...{t,ready,query,scope,setScope,include,setInclude,recent,submit,listRef,draft,setDraft}}
      people={[...new Set((lists[scope==='all'?'inbox':folder]??[]).slice(0,6).map(id=>items.get(id).person))]} changeQuery={setQuery} clear={clearDraft}/>}
    <div className="app-frame">
    <ViewRail view={view} ready={ready} t={t} change={setView}>
      <LanguageMenu label={t('language')} lang={lang} setLang={setLang}/>
    </ViewRail>
    <div className="module-stage" ref={layout.stage}>
    {ready ? <>
      <div className="mail-view" hidden={!mailActive}><Workspace key={generation} active={mailActive} onAction={setModal} {...{t,lang,clearDraft,scan,setScan,scanKey,folder,setFolder,layout,listRef}}/></div>
      <RecordView key={generation} view={view} lang={lang} t={t} onAction={setModal}/>
    </> :
      <main className="session-state" role="status">{mode === 'loading' ? <Spinner/> : <Warning24Regular/>}
        <h2>{t(modeText[mode])}</h2><Button onClick={() => mode === 'loading' ? changeSession('closed') : changeSession('loading')}>
          {t(mode === 'loading' ? 'viewer_cancel' : 'open')}</Button></main>}
    </div></div>
    <footer><span><i/>{t('local')}</span><span>{t('demo')}</span></footer>
    {modal && <Modal title={t({open:'open',convert:'convertToPst',scenarios:'scenarios'}[modal.action])} close={() => setModal(null)} closeLabel={t('close')} trigger={modal.trigger}>
      {modal.action === 'open' && <><p>{t('sampleHint')}</p><div className="source-card"><Mark/><strong>{source}</strong><Badge>{t('demo')}</Badge></div>
        <Button appearance="primary" onClick={() => changeSession('loading')}>{t('open')}</Button></>}
      {modal.action === 'convert' && <><Badge color="informative">{t('simulation')}</Badge><dl><dt>{t('source')}</dt><dd>{source}</dd>
        <dt>{t('destination')}</dt><dd>{t('noTarget')}</dd></dl><p>{t('handoff')}</p><Button onClick={() => setModal(null)}>{t('back')}</Button></>}
      {modal.action === 'scenarios' && <div className="scenario-choices">
        {['changed','exited','closed'].map(s => <Button key={s} onClick={() => changeSession(s)}>{t(s === 'closed' ? 'viewer_close_mailbox' : s)}</Button>)}</div>}
    </Modal>}
  </div></FluentProvider>;
}
createRoot(document.getElementById('root')).render(<App/>);
