import {useEffect,useLayoutEffect,useRef,useState} from 'react';
import {Bookmark16Regular,Save16Regular,CheckmarkCircle16Regular,ChevronDown16Regular,Delete16Regular,Dismiss16Regular} from '@fluentui/react-icons';
import {request} from './desktopBridge.js';
import {choices,compileFilters,filters} from './searchFilters.mjs';
import {parseQuery} from './query.mjs';
import './savedSearches.css';

function describe({query,draft,include,scope},t,workspace){
  const parts=[];
  if(query)parts.push(t('presetKeyword')+' · '+query);
  if(query&&include)parts.push(t('search_body'));
  for(const [key,label,type] of filters){
    if(type==='date'||type==='size'){
      const lo=draft[key+'Min'],hi=draft[key+'End'];
      if(lo||hi)parts.push(t(label)+' · '+(lo&&hi?lo+' – '+hi:lo?'≥ '+lo:'≤ '+hi)+(type==='size'?' KiB':''));
    }else if(draft[key]){
      const choice=choices[type]?.find(([id])=>id===draft[key]);
      parts.push(t(label)+' · '+(choice?t(choice[1]):draft[key]));
    }
  }
  if(!workspace)parts.push(t(({all:'allFolders',folder:'currentFolder',subfolders:'subfolders'})[scope]));
  return parts;
}

export function SavedSearches({t,query,draft,scope,include,load,workspace=false,searchDisabled=false}){
  const [rows,setRows]=useState(null),[mode,show]=useState(''),[name,setName]=useState('');
  const [error,fail]=useState(''),[busy,setBusy]=useState(false),[removing,confirm]=useState(''),[saved,notice]=useState('');
  const root=useRef(null),panel=useRef(null),trigger=useRef(null);
  useEffect(()=>{
    let live=true;
    request('preset_list').then(r=>{if(live)setRows(r.data.presets||[]);})
      .catch(()=>{if(live)fail('presetLoadFailed');});
    return ()=>{live=false;};
  },[]);
  function close(restore=true){
    show('');confirm('');notice('');
    if(restore)trigger.current?.focus({preventScroll:true});
  }
  useLayoutEffect(()=>{
    if(!mode)return;
    const el=panel.current;
    if(workspace){
      el.showPopover();
      const place=()=>{
        const box=root.current.getBoundingClientRect();
        const below=innerHeight-box.bottom-16;
        const above=below<280&&box.top-16>below;
        el.style.maxHeight=Math.max(100,above?box.top-16:below)+'px';
        el.style.left=Math.max(8,Math.min(innerWidth-8,box.right)-el.offsetWidth)+'px';
        el.style.top=(above?box.top-6-el.offsetHeight:box.bottom+6)+'px';
      };
      place();
      const observer=new ResizeObserver(place);
      observer.observe(el);
      window.addEventListener('resize',place);
      const outside=e=>{if(!root.current?.contains(e.target))close(false);};
      document.addEventListener('pointerdown',outside,true);
      document.addEventListener('focusin',outside,true);
      el.querySelector('input')?.select();
      if(mode==='list')el.focus({preventScroll:true});
      return ()=>{
        observer.disconnect();
        window.removeEventListener('resize',place);
        document.removeEventListener('pointerdown',outside,true);
        document.removeEventListener('focusin',outside,true);
        if(el.matches(':popover-open'))el.hidePopover();
      };
    }
    el.scrollIntoView({block:'nearest'});
    el.querySelector('input')?.select();
  },[mode,workspace]);

  const clean=Object.fromEntries(Object.entries(draft).filter(([k,v])=>v.trim()&&filters.some(([id,,type])=>
    type==='size'||type==='date'?k===id+'Min'||k===id+'End':k===id)));
  const preset={query:query.trim(),draft:clean,scope,include};
  const empty=!preset.query&&!Object.keys(clean).length;
  const title=name.trim();
  const duplicate=rows?.some(row=>row.name.toUpperCase()===title.toUpperCase());
  const warning=empty?'emptySearch':!compileFilters(clean)||(preset.query&&!parseQuery(preset.query))?'invalidFilters':
    duplicate?'presetDuplicate':rows?.length>=32?'presetLimit':'';
  function open(next,button=trigger.current){
    if(mode===next)return close();
    trigger.current=button;
    if(rows)fail('');
    notice('');confirm('');
    if(next==='save'){
      const suggestion=[preset.query,...Object.entries(clean).map(([key,value])=>{
        const type=filters.find(([id])=>id===key)?.[2];
        const option=choices[type]?.find(([id])=>id===value);
        return option?t(option[1]):value;
      })].filter(Boolean).join(' · ');
      setName(suggestion.slice(0,80).replace(/[\uD800-\uDBFF]$/,''));
    }
    show(next);
  }
  async function change(remove){
    if(busy||!rows||(!remove&&(!title||warning)))return;
    setBusy(true);fail('');
    try{
      const r=await request(remove?'preset_delete':'preset_save',remove?{name:removing}:{name:title,preset});
      const list=r.data.presets||[];
      setRows(remove?list:[...list.filter(p=>p.name===title),...list.filter(p=>p.name!==title)]);
      notice(remove?'':title);confirm('');
      if(panel.current){
        show('list');
        if(remove)panel.current.focus({preventScroll:true});
      }
    }catch{fail(remove?'presetRemoveFailed':'presetSaveFailed');}finally{setBusy(false);}
  }
  return <div className="saved-searches" ref={root} onKeyDown={e=>{
    if(mode&&e.key==='Escape'&&!e.nativeEvent.isComposing){
      e.stopPropagation();e.preventDefault();
      if(removing)confirm('');else close();
    }
  }}>
    <button type="button" className="preset-save-trigger" aria-expanded={mode==='save'} disabled={busy}
      onClick={e=>open('save',e.currentTarget)}><Save16Regular/>{t('saveCurrent')}</button>
    <button type="button" className="preset-list-trigger" aria-expanded={mode==='list'} disabled={busy}
      onClick={e=>open('list',e.currentTarget)}><Bookmark16Regular/>{t('savedSearches')}{!!rows?.length&&<b>{rows.length}</b>}<ChevronDown16Regular/></button>
    {mode&&<section ref={panel} className="preset-panel" popover={workspace?'manual':undefined} role="dialog" tabIndex={-1}
      aria-label={t(mode==='save'?'saveCurrent':'savedSearches')}>
      <div className="preset-heading"><strong>{t(mode==='save'?'saveCurrent':'savedSearches')}</strong>
        <button type="button" aria-label={t('close')} onClick={()=>close()}><Dismiss16Regular/></button></div>
      {error&&<div role="alert">{t(error)}</div>}
      {mode==='save'?<>
        {!empty&&<>
          <div className="preset-preview"><span>{t('presetConditions')}</span>
            <div>{describe(preset,t,workspace).map((part,i)=><span key={i}>{part}</span>)}</div>
          </div>
          <label className="preset-name">{t('presetName')}
            <input value={name} maxLength={80} onChange={e=>setName(e.target.value)}
              onKeyDown={e=>{
                if(e.key!=='Enter'||e.nativeEvent.isComposing||e.nativeEvent.keyCode===229)return;
                e.preventDefault();e.stopPropagation();change(false);
              }}/>
          </label>
        </>}
        {warning?<div className="preset-note" role="status">{t(warning)}</div>:
          workspace&&<div className="preset-note">{t('presetScope')}</div>}
        <div className="preset-actions"><button type="button" onClick={()=>close()}>{t('dialogCancel')}</button>
          {!empty&&<button type="button" className="preset-submit" disabled={busy||!rows||!title||!!warning}
            onClick={()=>change(false)}>{t('savePreset')}</button>}</div>
      </>:<>
        {saved&&<div className="preset-success" role="status"><CheckmarkCircle16Regular/>{t('presetSaved')} · {saved}</div>}
        {rows?.length===0&&<div className="preset-empty"><Bookmark16Regular/><strong>{t('presetEmpty')}</strong>
          {empty?<span>{t('presetHint')}</span>:<button type="button" onClick={()=>open('save')}>
            <Save16Regular/>{t('saveCurrent')}</button>}</div>}
        {rows?.map(p=>{
          const info=describe(p,t,workspace).join('  /  ');
          return <div key={p.name} className="preset-row">
            {removing===p.name?<div className="preset-question">
              <span>{t('presetRemove',p.name)}</span>
              <div className="preset-actions"><button type="button" onClick={()=>confirm('')}>{t('dialogCancel')}</button>
                <button type="button" className="preset-confirm" disabled={busy} onClick={()=>change(true)}>{t('recentRemove')}</button>
              </div></div>:<>
              <button type="button" className="preset-use" disabled={busy||searchDisabled} data-hint={info}
                onClick={()=>{close(false);load(p);}}>
                <span><strong>{p.name}</strong><small>{info}</small></span>
                <span>{t('search_button')}</span>
              </button>
              <button type="button" className="preset-remove" disabled={busy} aria-label={t('recentRemove')+' '+p.name}
                data-hint={t('recentRemove')} onClick={()=>{notice('');confirm(p.name);}}><Delete16Regular/></button>
            </>}
          </div>;
        })}
      </>}
    </section>}
  </div>;
}
