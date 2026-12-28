import {Checkbox} from '@fluentui/react-components';
import {useRef,useState} from 'react';
import {DateField} from './DateField.jsx';
import {Menu,MenuItem,MenuItemRadio,MenuList,MenuTrigger} from '@fluentui/react-components';
import {MenuPopover} from './MenuSurface.jsx';
import {Add16Regular,Bookmark16Regular,Calendar16Regular,ChevronDown16Regular,Dismiss16Regular,Search20Regular} from '@fluentui/react-icons';
import {SavedSearches} from './SavedSearches.jsx';
import {filters} from './searchFilters.mjs';

const fields=['from','to','subject'];
const without=(obj,key)=>Object.fromEntries(Object.entries(obj).filter(([k])=>k!==key));

function WorkspaceMenu({className,value,items,select,children,align='start',disabled=false,arrow=true}){
  const radio=value!==undefined;
  return <Menu positioning={{position:'below',align,offset:6}} hasCheckmarks={radio}
    checkedValues={radio?{field:[value]}:undefined}>
    <MenuTrigger disableButtonEnhancement>
      <button type="button" className={'multi-pick '+className} data-current={value} disabled={disabled||!items.length}>
        {children}{radio&&<span>{items.find(([id])=>id===value)?.[1]}</span>}
        {arrow&&<ChevronDown16Regular/>}
      </button>
    </MenuTrigger>
    <MenuPopover className="workspace-menu"><MenuList>
      {items.map(([id,label])=>radio?
        <MenuItemRadio key={id} data-field={id} name="field" value={id} onClick={()=>select(id)}>{label}</MenuItemRadio>:
        <MenuItem key={id} data-field={id} onClick={()=>select(id)}>{label}</MenuItem>)}
    </MenuList></MenuPopover>
  </Menu>;
}

export function WorkspaceSearch({lang,t,w,c,files,field,choose,query,setQuery,draft,edit,body,setBody,filter,patch,custom,
  presets,loadPreset,busy,locked,changed,data,scopeIds,run,stop,reset,hasResults}){
  const [openDates,setOpenDates]=useState({});
  const [editing,setEditing]=useState(null);
  const dates=!!openDates[files];
  const expand=open=>setOpenDates(prev=>({...prev,[files]:open}));
  const input=useRef(null);
  const text=files?filter.name:field==='any'?query:draft[field]||'';
  const labels={any:w('any'),from:t('viewer_sender'),to:t('viewer_to'),subject:t('viewer_subject'),sender:c('sender')};
  const update=value=>files?patch({name:value}):field==='any'?setQuery(value):edit({...draft,[field]:value});
  function switchField(next){
    const nextDraft=without(draft,field);
    if(next!=='any')nextDraft[next]=text;
    edit(nextDraft);setQuery(next==='any'?text:'');choose(next);
    if(next!=='any')setBody(false);
    input.current.focus();
  }
  const dateKeys=files?['start','end']:['dateMin','dateEnd'];
  const values=files?filter:draft;
  const extra=files?['sender','subject'].filter(k=>filter[k]!==undefined&&filter[k]!==null):
    Object.keys(draft).filter(k=>k!==field&&!dateKeys.includes(k));
  const available=(files?['sender','subject']:fields).filter(k=>(files||field!==k)&&!extra.includes(k));
  const setValue=(k,v)=>files?patch({[k]:v}):edit({...draft,[k]:v});
  const remove=k=>files?patch({[k]:null}):edit(without(draft,k));
  function startEditing(key){
    // Keep the previous editor in place through pointer-up so the target cannot move.
    if(editing&&!values[editing]?.trim())remove(editing);
    setEditing(key);
  }
  const range=dateKeys.map(k=>values[k]).filter(Boolean).join(' – ');
  const counts=!changed&&data.attachments?data.counts:{};
  const prompt=files?c('name')+'  ·  *.pdf':field==='any'?w(body?'promptBody':'prompt'):labels[field];
  const disabled=locked||!scopeIds.length;
  return <form className="multi-search" onSubmit={e=>{e.preventDefault();run();}}>
    <div className="multi-bar">
      <div className="multi-box">
        <Search20Regular/>
        {!files&&<WorkspaceMenu className="multi-field" value={field} select={switchField}
          items={['any',...fields].filter(k=>!extra.includes(k)).map(k=>[k,labels[k]])}/>}
        <input ref={input} className="multi-query" type="search" aria-label={prompt} placeholder={prompt}
          maxLength={256} value={text} onChange={e=>update(e.target.value)}/>
      </div>
      <button className="accent" data-ws="search" disabled={disabled}>{t('search_button')}</button>
      {busy&&<button type="button" onClick={stop}>{t(data.saving?'cancelMailSave':'search_cancel')}</button>}
    </div>
    <div className="multi-options">
      {files?[...new Set(['pdf','excel','word','images',...Object.keys(custom),...filter.types])].map(k=>
        <button type="button" className="multi-format" key={k} aria-pressed={filter.types.includes(k)} onClick={()=>
          patch({types:filter.types.includes(k)?filter.types.filter(x=>x!==k):[...filter.types,k]})}>
          {k.startsWith('@')?k.slice(1):c(k)} {counts[k]??''}</button>):
        field==='any'&&<label className="multi-body-option"><Checkbox checked={body} onChange={e=>setBody(e.target.checked)}/>{t('search_body')}</label>}
      {files&&filter.sensitive&&<button type="button" className="multi-format" aria-pressed="true"
        onClick={()=>patch({sensitive:false})}>{c('sensitive')}<Dismiss16Regular/></button>}
      <button type="button" className="multi-date" aria-expanded={dates} aria-pressed={!!range} onClick={()=>expand(!dates)}>
        <Calendar16Regular/>{range||t('listDate')}<ChevronDown16Regular/></button>
      {available.length>0&&<WorkspaceMenu className="multi-add-field" arrow={false} items={available.map(k=>[k,labels[k]])}
        select={k=>{setValue(k,'');setEditing(k);}}><Add16Regular/>{w('condition')}</WorkspaceMenu>}
      {(hasResults||text||extra.length>0||range||!files&&body||files&&(filter.types.length>0||filter.sensitive))&&
        <button type="button" className="multi-reset" disabled={locked} onClick={()=>{expand(false);reset();input.current.focus();}}>{t('filterReset')}</button>}
      {files?<WorkspaceMenu className="multi-saved" align="end" disabled={disabled} select={loadPreset}
        items={presets.filter(p=>!p.extensions).map(p=>[p.label,p.label.slice(1)])}><Bookmark16Regular/>{c('saved')}</WorkspaceMenu>:
        <SavedSearches {...{t,query,draft}} workspace scope="all" include={field==='any'&&body} searchDisabled={disabled}
          load={p=>{
            const next=p.draft||{};
            choose(!p.query&&fields.find(k=>next[k])||'any');
            const query=p.query||'',body=!!query&&!!p.include;
            setQuery(query);edit(next);setBody(body);setEditing(null);expand(false);
            run({query,draft:next,body});
            input.current?.focus();
          }}/>}
    </div>
    {(dates||extra.length>0)&&<div className="multi-conditions">
      {extra.map(k=>{
        const entry=filters.find(([id])=>[id,id+'Min',id+'End'].includes(k));
        const caption=labels[k]||(entry?t(entry[1]):k);
        const value=values[k]||'';
        const prefix=caption+(/^(zh|ja)/.test(lang)?'：':': ');
        const content=<><span>{prefix}</span><b>{value}</b></>;
        return <div key={k} data-condition={k}>
          {!labels[k]?<span>{prefix}{value}</span>:editing===k?
            <label className="condition-editor">{prefix}
              <input type="text" autoFocus maxLength={256} value={value} aria-label={caption}
                onChange={e=>setValue(k,e.target.value)}
                onKeyDown={e=>{
                  if(e.key!=='Enter'||e.nativeEvent.isComposing||e.nativeEvent.keyCode===229)return;
                  e.preventDefault();
                  e.stopPropagation();
                  e.currentTarget.blur();
                }}
                onBlur={()=>{setEditing(null);if(!value.trim())remove(k);}}/>
            </label>:
            <button className="condition-value" type="button" data-hint={prefix+value} aria-label={prefix+value}
              onMouseDown={e=>e.preventDefault()} onClick={()=>startEditing(k)}>{content}</button>}
          <button type="button" className="condition-remove" aria-label={c('close')+' '+caption}
            onMouseDown={e=>e.preventDefault()} onClick={()=>{if(editing===k)setEditing(null);remove(k);}}><Dismiss16Regular/></button></div>;
      })}
      {dates&&dateKeys.map((k,i)=><label key={k}>{t(i?'untilValue':'fromValue')}
        <DateField t={t} lang={lang} label={t(i?'untilValue':'fromValue')} value={values[k]||''} onChange={v=>setValue(k,v)}/></label>)}
    </div>}
  </form>;
}
