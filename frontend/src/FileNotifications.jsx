import {Checkbox} from '@fluentui/react-components';
import {useEffect,useId,useLayoutEffect,useRef,useState} from 'react';
import {request} from './desktopBridge.js';
import {Button,Toast,ToastBody,Toaster,ToastTitle,ToastTrigger,useToastController} from '@fluentui/react-components';
import {Dismiss16Regular} from '@fluentui/react-icons';
import {BatchProgress,BatchResult} from './BatchStatus.jsx';

function PdfAttachmentNotice({t}) {
  const dialog=useRef(null),check=useRef(null);
  const [failed,setFailed]=useState(false);
  const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
  useEffect(()=>{
    dialog.current.showModal();changed();
    return changed;
  },[]);
  async function close(){
    if(check.current.checked){
      try {await request('pdf_notice_ack');}
      catch {setFailed(true);check.current.checked=false;return;}
    }
    dialog.current?.close();
  }
  return <dialog ref={dialog} className="notice-dialog" aria-labelledby="pdf-notice-title"
    aria-describedby="pdf-notice-description" onClose={changed}>
    <h2 id="pdf-notice-title">{t('pdfNoticeTitle')}</h2>
    <div className="notice-description" id="pdf-notice-description">
      <p>{t('pdfNoticeReader')}</p>
      <p>{t('pdfNoticeBrowser')}</p>
      {failed&&<p role="alert">{t('pdfNoticeError')}</p>}
    </div>
    <div className="about-actions">
      <label><Checkbox ref={check}/> {t('pdfNoticeDismiss')}</label>
      <button type="button" autoFocus onClick={close}>{t('close')}</button>
    </div>
  </dialog>;
}

function FileToast({value,t}) {
  const root=useRef(null);
  useLayoutEffect(()=>{
    // Native child WebViews do not obey the shell's CSS z-index. Recheck their bounds.
    const changed=()=>window.dispatchEvent(new Event('workspace-toast-change'));
    const observer=new ResizeObserver(changed);observer.observe(root.current);changed();
    return ()=>{observer.disconnect();changed();};
  },[]);
  const code=/^[a-zA-Z0-9_.-]{1,128}$/.test(value.code||'')?value.code:null;
  const hasDetails=Boolean(value.subject || code || value.failureReport || value.skipped || value.notices?.length);
  return <Toast ref={root} className="file-toast" data-level={value.level||'status'}>
    <ToastTitle className="file-toast-title" action={!value.progress&&<ToastTrigger><Button appearance="subtle" icon={<Dismiss16Regular/>}
      aria-label={t('dismissNotification')} data-hint={t('dismissNotification')}/></ToastTrigger>}>{t(value.key,...(value.args||[]))}</ToastTitle>
    {value.progress?<ToastBody className="file-toast-body"><BatchProgress progress={value.progress} cancel={value.cancel} t={t}/></ToastBody>:
      hasDetails && <ToastBody className="file-toast-body">
      {value.batchLog?<BatchResult value={value} t={t}/>:<>
      {code==='export.destination_changed'&&value.key!=='destination_changed'&&<div>{t('destination_changed')}</div>}
      {value.subject && <div className="file-toast-subject" data-hint={value.subject}>{value.subject}</div>}
      {value.notices?.map(key=><div key={key}>{t(key)}</div>)}
      {!!value.skipped && <div>{t('skippedCount',value.skipped)}</div>}
      {value.failureReport && <div style={{overflowWrap:'anywhere',userSelect:'text'}}>{t('exportFailureReport')} <bdi>{value.failureReport}</bdi></div>}
      {code && <details><summary>{t('mailFailureDetails')}</summary><code>{code}</code></details>}
      </>}
    </ToastBody>}
  </Toast>;
}

// One bounded lane for mail and attachment operations, independent of reader selection.
export function FileNotifications({value,t}) {
  const toasterId=useId(),sequence=useRef(0),active=useRef(null),lastValue=useRef(null);
  const {dispatchToast,dismissToast,updateToast}=useToastController(toasterId);
  useEffect(()=>{
    const changed=value!==lastValue.current;lastValue.current=value;
    if(!value) {
      if(active.current) dismissToast(active.current);
      active.current=null;
      return;
    }
    // Locale changes update a visible result, without reviving a dismissed result.
    if(!active.current && !changed) return;
    const pending=value.key==='savingMail' || value.key==='readingAttachment' || value.key==='pdfPreparing';
    const content=<FileToast value={value} t={t}/>;
    const options={
      intent:value.level==='alert'?'error':value.level==='warning'?'warning':pending?'info':'success',
      timeout:value.level==='alert' || value.level==='warning' || pending?-1:5000};
    if(active.current) updateToast({...options,toastId:active.current,content});
    else {
      const toastId=toasterId+'-'+(++sequence.current);
      active.current=toastId;
      dispatchToast(content,{...options,toastId,onStatusChange:(_,data)=>{
        if((data.status==='dismissed' || data.status==='unmounted') && active.current===toastId)
          active.current=null;
        // Recheck the native child after the toast's enter/exit motion as well as resize.
        window.dispatchEvent(new Event('workspace-toast-change'));
      }});
    }
  },[value,t,toasterId,dispatchToast,dismissToast,updateToast]);
  useEffect(()=>()=>{
    if(active.current)dismissToast(active.current);
    active.current=null;lastValue.current=null;
  },[dismissToast]);
  return <>{value?.showAttachmentNotice&&<PdfAttachmentNotice t={t}/>}
    <Toaster className="file-toaster" toasterId={toasterId} position="bottom-end" limit={1}
    offset={{horizontal:16,vertical:48}} pauseOnHover pauseOnWindowBlur/></>;
}
