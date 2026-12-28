import {useEffect,useRef,useState} from 'react';
import {History20Regular,Delete16Regular,Document20Regular} from '@fluentui/react-icons';
import {onRecent,request} from './desktopBridge.js';

export function RecentFiles({t,disabled,open}) {
  const [history,setHistory]=useState({revision:-1,files:[]});
  const [confirm,setConfirm]=useState(null),[busy,setBusy]=useState(false),[failed,setFailed]=useState(false);
  const dialog=useRef(null),heading=useRef(null);
  function apply(data) {
    if(Array.isArray(data?.files))setHistory(old=>data.revision>=old.revision?data:old);
  }
  useEffect(()=>{
    let alive=true;
    const refresh=()=>request('recent_list').then(m=>{if(alive)apply(m.data);}).catch(()=>{
      if(alive)setHistory(old=>old.revision<0?{revision:0,files:[]}:old);
    });
    const off=onRecent(apply);refresh();window.addEventListener('focus',refresh);
    return ()=>{alive=false;off();window.removeEventListener('focus',refresh);};
  },[]);
  useEffect(()=>{if(confirm)dialog.current?.showModal();},[confirm]);
  async function commit() {
    const item=confirm.item;
    dialog.current.close();setBusy(true);setFailed(false);
    try {apply((await (item?request('recent_remove',{token:item.id}):request('recent_clear'))).data);}
    catch {setFailed(true);}
    finally {setBusy(false);heading.current?.focus();}
  }
  return <section className="recent-files" aria-labelledby="recent-title">
    <header><h3 ref={heading} tabIndex={-1} id="recent-title"><History20Regular/>{t('recentTitle')}</h3>
      <button type="button" className="recent-clear" disabled={!history.files.length||disabled||busy}
        onClick={()=>setConfirm({})}><Delete16Regular/>{t('recentClear')}</button></header>
    {history.files.length?<ul>{history.files.map(item=><li key={item.id}>
      <button type="button" data-hint={item.path} disabled={disabled||busy} onClick={async()=>{
        setFailed(false);
        if(await open(item.id)==='missing')setConfirm({item});
      }}><Document20Regular/><strong dir="auto">{item.name}</strong><small dir="auto">{item.path}</small></button>
    </li>)}</ul>:<p className="recent-empty">{history.revision>=0 && t('recentEmpty')}</p>}
    {failed && <p role="alert">{t('operation_error')}</p>}
    {confirm && <dialog ref={dialog} className="recent-dialog" aria-labelledby="recent-question" aria-describedby={confirm.item?'recent-path':undefined}
      onClose={()=>setConfirm(null)}>
      <h3 id="recent-question">{t(confirm.item?'recentMissing':'recentClearQuestion')}</h3>
      {confirm.item && <p id="recent-path" dir="auto">{confirm.item.path}</p>}
      <div><button type="button" autoFocus onClick={()=>dialog.current.close()}>{t('dialogCancel')}</button>
        <button type="button" onClick={commit}>{t(confirm.item?'recentRemove':'recentClear')}</button></div>
    </dialog>}
  </section>;
}
