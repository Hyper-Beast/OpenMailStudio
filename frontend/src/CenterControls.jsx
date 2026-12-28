import {Checkbox} from '@fluentui/react-components';
import {ChoiceField} from './ChoiceField.jsx';
import {useEffect,useId,useLayoutEffect,useMemo,useRef,useState} from 'react';
import {ChevronDown16Regular} from '@fluentui/react-icons';
import {folderTree} from './folderView.mjs';
import {Splitter} from './Splitter.jsx';
import {useColumnWidths,useListWidth} from './useColumnWidths.js';

const columns=['name','type','size','subject','sender','date','folder'];
const minimum=[130,52,68,110,115,78,82];
const base=[220,62,86,205,192,104,124];
export function useColumns(list,onError){
  const width=useListWidth(list);
  const padding=28+30+8*columns.length;
  const extra=Math.max(0,width-padding-base.reduce((a,b)=>a+b));
  const defaults=base.map((n,i)=>n+Math.floor(extra*[.32,0,0,.32,.22,0,.14][i]));
  const {sizes,grip}=useColumnWidths('center',columns,minimum,defaults,onError);
  return {
    style:{'--ac-cols':'30px '+sizes.map(n=>n+'px').join(' '),'--ac-width':(padding+sizes.reduce((a,b)=>a+b))+'px'},
    headers:(c,sort,sortBy)=>columns.map((k,i)=>
      <div key={k} role="columnheader" data-column={k} aria-sort={sort.sort===k?(sort.descending?'descending':'ascending'):'none'}>
        <button data-hint={c(k)} onClick={()=>sortBy(k)}><span>{c(k)}</span>{sort.sort===k?(sort.descending?'↓':'↑'):''}</button>
        <Splitter {...grip(i)} label={c(k)}/>
      </div>)
  };
}

export function FolderPicker({folders,kind,value,change,c,t}){
  const id=useId(),popup=useRef(),input=useRef();
  const [query,type]=useState(null),[index,highlight]=useState(0);
  const open=query!==null;
  const options=useMemo(()=>{
    const parents=[];
    return folderTree(folders,false,kind)
      .map(f=>{
        parents.length=f.depth;
        parents.push(f.name.trim());
        return {id:String(f.nid),text:parents.slice(-5).filter(Boolean).join(' / '),name:f.name.trim()};
      }).filter(x=>x.name);
  },[folders,kind]);
  const all={id:'',text:c('folder')+' · '+c('all')};
  const matches=query?.trim()?options.filter(f=>f.text.toLowerCase().includes(query.trim().toLowerCase())):[all,...options];
  const current=options.find(x=>x.id===value)||all;
  function choose(option){
    if(option)change({folder:option.id});
    type(null);
  }
  function begin(){
    if(!open){type('');highlight(0);}
  }
  useLayoutEffect(()=>{
    if(!open)return;
    const el=popup.current;
    el.showPopover();
    return ()=>el.hidePopover();
  },[open]);
  useLayoutEffect(()=>{
    if(open)popup.current.children[index]?.scrollIntoView({block:'nearest'});
  },[index,open]);
  return <div className="ac-folder">
    <input ref={input} role="combobox" aria-autocomplete="list" aria-label={c('folder')} aria-expanded={open}
      aria-controls={id} aria-activedescendant={open&&matches[index]?id+'-'+index:undefined}
      placeholder={open?c('findFolder'):all.text} value={open?query:current.text} data-hint={current.text}
      onFocus={begin} onClick={begin} onBlur={()=>type(null)}
      onChange={e=>{type(e.target.value);highlight(0);}}
      onKeyDown={e=>{
        if(e.nativeEvent.isComposing)return;
        if(e.key==='Escape'&&open){e.stopPropagation();type(null);}
        if(e.key==='Enter'){e.preventDefault();if(open)choose(matches[index]);else begin();}
        if(['ArrowDown','ArrowUp'].includes(e.key)){
          e.preventDefault();begin();
          if(open)highlight(Math.max(0,Math.min(matches.length-1,index+(e.key==='ArrowDown'?1:-1))));
        }
      }}/>
    <ChevronDown16Regular/>
    <div className="ac-folders" id={id} popover="manual" role="listbox" ref={popup}
      onMouseDown={e=>e.preventDefault()}>
      {open&&matches.map((f,i)=><div key={f.id} role="option" id={id+'-'+i} aria-selected={value===f.id}
        data-active={i===index} data-hint={f.text} onClick={()=>choose(f)}>{f.text}</div>)}
      {open&&!matches.length&&<div>{t('search_no_matches')}</div>}
    </div>
  </div>;
}

export function IssueDialog({problem,close,c,t}){
  const ref=useRef();
  useEffect(()=>{ref.current.showModal();},[]);
  const {row,code}=problem;
  const shell={oversize:'attachmentLimit',no_association:'attachmentNoApp',save_only:'attachmentSaveOnly',
    exists:'attachmentExists',openFailed:'attachmentOpenFailed',saveFailed:'attachmentFailed'};
  const descriptions={unsupported:'notFile',unavailable:'unreadableFile',readErrors:'unreadableFile',writeErrors:'cannotWrite'};
  return <dialog ref={ref} className="ac-dialog ac-options" aria-label={row.name} onCancel={close}>
    <strong>{row.name}</strong>
    <p>{shell[code]?t(shell[code]):c(descriptions[code]||code)}</p>
    <div className="ac-bar"><button onClick={close}>{c('close')}</button></div>
  </dialog>;
}

export function SaveDialog({mode,c,t,data,opts,options,working,run,close,result}){
  const dialog=useRef();
  useEffect(()=>{dialog.current.showModal();},[]);
  const csv=mode==='csv',sample=data.sample||data.rows.find(x=>x.selected);
  const date=Number(sample?.date)?new Date(Number(sample.date)/10000-11644473600000).toLocaleDateString('sv-SE'):'unknown';
  const folder=({year:date.slice(0,4),month:date.slice(0,7),sender:sample?.address,folder:sample?.folder})[opts.group];
  const display=opts.naming==='{subject}_{name}'?sample?.subjectName:
    (opts.naming.replace(/\{(name|sender|date)\}/g,(_,key)=>key==='date'?date:
    key==='sender'?sample?.address||'unknown':sample?.name||'')).replace(/[<>:"/\\|?*]/g,'_');
  const choices=[['{name}',c('original')],['{date}_{name}',c('date')+' + '+c('name')],
    ['{subject}_{name}',c('subject')+' + '+c('name')],
    ['{sender}_{name}',c('sender')+' + '+c('name')],['{date}_{sender}_{name}',c('date')+' + '+c('sender')+' + '+c('name')]];
  const [prefix,customize]=useState(null);
  const skipped=data.selected-data.supported;
  return <dialog ref={dialog} className="ac-dialog ac-options" aria-labelledby="ac-save-title"
    onCancel={e=>{e.preventDefault();if(!working)close();}}>
    <strong id="ac-save-title">{c(csv?'listExport':'batchSave')}</strong>
    <p>{c('selected')} {data.selected}{!csv&&skipped>0&&' · '+c('skipCount')+' '+skipped}</p>
    {csv?<p>{c('listHelp')}</p>:<fieldset disabled={working}>
      <label>{c('organize')}<ChoiceField label={c('organize')} value={opts.group} disabled={working}
        onChange={group=>options({...opts,group})} items={['','year','month','sender','folder'].map(k=>[k,c(k||'oneFolder')])}/></label>
      <label>{c('name')}<ChoiceField label={c('name')} disabled={working} value={prefix===null?opts.naming:'custom'}
        items={[...choices,['custom',c('prefix')]]} onChange={v=>{
          const custom=v==='custom';
          customize(custom?'':null);options({...opts,naming:custom?'{name}':v});
        }}/></label>
      {prefix!==null&&<label>{c('prefix')}<input maxLength="64" value={prefix} onChange={e=>{
        const text=e.target.value.replace(/[{}<>:"/\\|?*]/g,'_');
        customize(text);options({...opts,naming:text+'{name}'});
      }}/></label>}
      <div className="ac-preview"><small>{c('example')}</small><div>{opts.group?(folder||'unknown')+' / ':''}{display}</div></div>
      {['dedup','time'].map(k=><label key={k}><Checkbox checked={opts[k]} onChange={e=>options({...opts,[k]:e.target.checked})}/>{c(k)}</label>)}
    </fieldset>}
    <div className="ac-bar">{working&&<span>{data.selected-(result?.remaining??data.selected)} / {data.selected}</span>}
      <button onClick={close}>{t(working?'cancelMailSave':'dialogCancel')}</button>
      <button className="ac-confirm" disabled={working} onClick={run}>{c('chooseFolder')}</button>
    </div>
  </dialog>;
}
