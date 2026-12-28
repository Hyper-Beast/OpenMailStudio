import {Checkbox} from '@fluentui/react-components';
import {useState} from 'react';
import {DateField} from './DateField.jsx';
import {ChoiceField} from './ChoiceField.jsx';
import {SizeField} from './SizeField.jsx';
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
        <label className="filter-check" key={id}><Checkbox checked={selection.includes(id)}
          onChange={e=>setSelection(e.target.checked?[...selection,id]:selection.filter(key=>key!==id))}/>{t(label)}</label>) : <>
        <label className="filter-check body-toggle"><Checkbox checked={include}
          onChange={e=>setInclude(e.target.checked)}/>{t('search_body')}</label>
        <p className="filter-note">{t(include || draft.body?.trim()?'search_body_hint':'bodyHint')}</p>
        {shown.includes('scope') && <label className="filter-row"><span>{t('searchScope')}</span>
          <ChoiceField label={t('searchScope')} value={scope} onChange={setScope}
            items={[['all',t('allFolders')],['folder',t('currentFolder')],['subfolders',t('subfolders')]]}/></label>}
        {available.filter(([id])=>shown.includes(id)).map(([id,label,type])=>{
          const caption=t(label);
          if(type==='date' || type==='size') return <fieldset className="filter-range" key={id}>
            <legend>{caption}{type==='size'?' (KiB)':''}</legend>
            <div>{['Min','End'].map((suffix,i)=><label key={suffix}><span>{t(i?'untilValue':'fromValue')}</span>
              {type==='date'?<DateField t={t} label={t(i?'untilValue':'fromValue')} min="1602-01-01"
                value={draft[id+suffix]??''} onChange={v=>update(id+suffix,v)}/>:
                <SizeField min={0} max={4194303} label={t(i?'untilValue':'fromValue')}
                  value={draft[id+suffix]??''} onChange={v=>update(id+suffix,v)}/>}</label>)}</div>
          </fieldset>;
          return <label key={id} className="filter-row"><span>{caption}</span>
            {type ? <ChoiceField label={caption} value={draft[id]??''} onChange={v=>update(id,v)}
              items={[['',t('filterAny')],...choices[type].map(([v,k])=>[v,t(k)])]}/> :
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
