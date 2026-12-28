import {useState} from 'react';
import {choices,defaultFields,filters,keepFields,sampleFields} from './searchFilters.mjs';

export const initialFields=['scope',...defaultFields];
export function SearchFilters({t,real,shown,setShown,draft,setDraft,include,setInclude,scope,setScope,
  picking,setPicking,run,reset,error,clearError}) {
  const [selection,setSelection]=useState(shown);
  const available=filters.filter(([id])=>real || sampleFields.has(id));
  function update(id,value) {clearError();setDraft(prev=>({...prev,[id]:value}));}
  function pick() {setSelection(shown);setPicking(true);}
  function apply() {
    setShown(selection);setDraft(prev=>keepFields(prev,selection));clearError();setPicking(false);
  }
  return <form className="advanced-search" aria-label={t(picking?'addFilters':'options')} onSubmit={e=>{
    e.preventDefault();if(picking)apply();else run();
  }}>
    <div className="filter-title"><strong>{t(picking?'addFilters':'options')}</strong></div>
    <div className="filter-scroll" key={picking?'picker':'fields'}>
      {picking ? [['scope','searchScope'],...available].map(([id,label])=>
        <label className="filter-check" key={id}><input type="checkbox" checked={selection.includes(id)}
          onChange={e=>setSelection(e.target.checked?[...selection,id]:selection.filter(key=>key!==id))}/>{t(label)}</label>) : <>
        <label className="filter-check body-toggle"><input type="checkbox" checked={include}
          onChange={e=>setInclude(e.target.checked)}/>{t('search_body')}</label>
        <p className="filter-note">{t(include || draft.body?.trim()?'search_body_hint':'bodyHint')}</p>
        {shown.includes('scope') && <label className="filter-row"><span>{t('searchScope')}</span><select value={scope} onChange={e=>setScope(e.target.value)}>
          {[['all','allFolders'],['folder','currentFolder'],['subfolders','subfolders']].map(([v,k])=><option key={v} value={v}>{t(k)}</option>)}</select></label>}
        {available.filter(([id])=>shown.includes(id)).map(([id,label,type])=>{
          const caption=t(label);
          if(type==='date' || type==='size') return <fieldset className="filter-range" key={id}>
            <legend>{caption}{type==='size'?' (KiB)':''}</legend>
            <div>{['Min','End'].map((suffix,i)=><label key={suffix}><span>{t(i?'untilValue':'fromValue')}</span>
              <input type={type==='date'?'date':'number'} min={type==='date'?'1602-01-01':0} max={type==='date'?'9999-12-31':4194303}
                value={draft[id+suffix]??''} onChange={e=>update(id+suffix,e.target.value)}/></label>)}</div>
          </fieldset>;
          return <label key={id} className="filter-row"><span>{caption}</span>
            {type ? <select value={draft[id]??''} onChange={e=>update(id,e.target.value)}>
              <option value="">{t('filterAny')}</option>{choices[type].map(([v,k])=><option key={v} value={v}>{t(k)}</option>)}</select> :
              <input type="text" maxLength={256} value={draft[id]??''} onChange={e=>update(id,e.target.value)}/>}</label>;
        })}
      </>}
    </div>
    {error && !picking && <p role="alert">{t(error)}</p>}
    <div className="filter-actions">
      {picking ? <><button type="button" className="filter-link" onClick={()=>setSelection(initialFields)}>{t('filterReset')}</button>
        <button type="button" onClick={()=>setPicking(false)}>{t('dialogCancel')}</button><button className="primary">{t('filterApply')}</button></> :
        <><button type="button" className="filter-link" onClick={pick}>{t('addFilters')}</button>
        <button type="button" onClick={reset}>{t('search_clear')}</button><button className="primary">{t('search_button')}</button></>}
    </div>
  </form>;
}
