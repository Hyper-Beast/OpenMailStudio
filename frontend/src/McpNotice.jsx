import {Checkbox} from '@fluentui/react-components';
import {useLayoutEffect,useRef,useState} from 'react';
import {PlugConnected24Regular} from '@fluentui/react-icons';
import {request} from './desktopBridge.js';
import {noticeText} from './mcpNoticeText.mjs';

export function McpNotice({lang,cancel,onDismiss,onContinue}){
  const dialog=useRef(null);
  const [remember,setRemember]=useState(false);
  const [saving,setSaving]=useState(false);
  const [failed,setFailed]=useState(false);
  const text=noticeText(lang);
  useLayoutEffect(()=>{
    const el=dialog.current;
    const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
    el.showModal();
    el.querySelector('h2').focus();
    changed();
    return ()=>{el.close();changed();};
  },[]);
  async function proceed(){
    if(remember){
      setSaving(true);
      const reply=await request('mcp',{action:'rememberNotice'}).catch(()=>null);
      if(reply?.data?.acknowledged!==true){
        setSaving(false);
        setFailed(true);
        return;
      }
    }
    onContinue();
  }
  return <dialog className="notice-dialog mcp-notice" ref={dialog} lang={lang}
    aria-labelledby="mcp-notice-title" aria-describedby="mcp-notice-text"
    onCancel={e=>{e.preventDefault();if(!saving)onDismiss();}}>
    <h2 id="mcp-notice-title" tabIndex={-1}><PlugConnected24Regular/>{text.title}</h2>
    <dl id="mcp-notice-text">
      {text.sections.map(([heading,body])=><div key={heading}><dt>{heading}</dt><dd>{body}</dd></div>)}
    </dl>
    {failed&&<p role="alert">{text.error}</p>}
    <div className="mcp-notice-footer">
      <label><Checkbox disabled={saving} checked={remember}
        onChange={e=>{setRemember(e.target.checked);setFailed(false);}}/>{text.remember}</label>
      <div>
        <button type="button" disabled={saving} onClick={onDismiss}>{cancel}</button>
        <button type="button" disabled={saving} onClick={proceed}>{text.enter}</button>
      </div>
    </div>
  </dialog>;
}
