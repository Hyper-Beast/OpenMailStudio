import {ProgressBar} from '@fluentui/react-components';
import {useEffect,useRef,useState} from 'react';
import {request} from './desktopBridge.js';

const phases={blocks:'checkBlocks',tables:'checkTables',references:'checkReferences'};
function outcome(error) {
  if(['browse.canceled','canceled'].includes(error.message))return 'checkCanceled';
  if(error.message==='pst_check.permute')return 'checkPermute';
  if(error.message==='busy')return 'checkBusy';
  if(error.kind==='io'||error.message==='browse.source_changed')return 'checkReadFailed';
  if(['bad-field','bad-crc','bad-signature','truncated'].includes(error.kind))return 'checkFinding';
  return 'checkIncomplete';
}

export function PstCheck({file,t,dismiss}) {
  const dialog=useRef(null);
  const [phase,setPhase]=useState('checkBlocks'),[result,setResult]=useState(null);
  const [stopping,setStopping]=useState(false);
  const session=file.session;
  useEffect(()=>{
    const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
    dialog.current.showModal();changed();
    request('check_pst',{session},data=>setPhase(phases[data.phase]))
      .then(reply=>setResult({key:reply.session===session && reply.data.clean===true?'checkClean':'checkIncomplete'}))
      .catch(error=>setResult({key:outcome(error),error}));
    return changed;
  },[session]);
  function cancel(){
    if(stopping)return;
    setStopping(true);
    request('cancel_pst_check',{session}).catch(()=>setStopping(false));
  }
  const detail=result?.error;
  return <dialog ref={dialog} className="recent-dialog recovery-prompt" aria-labelledby="pst-check-title"
    onCancel={e=>{if(!result){e.preventDefault();cancel();}}} onClose={dismiss}>
    <h3 id="pst-check-title">{t('checkPst')}</h3>
    <p className="recovery-filename"><bdi>{file.name}</bdi></p>
    <p role="status">{t(result?.key??(stopping?'checkStopping':phase))}</p>
    {!result&&<ProgressBar thickness="large" aria-label={t(phase)}/>}
    {detail&&Number.isSafeInteger(detail.offset)&&result.key!=='checkCanceled'&&
      <p><code>{detail.message} · 0x{detail.offset.toString(16).toUpperCase()}</code></p>}
    <div>{result?<button className="primary" onClick={()=>dialog.current.close()}>{t('close')}</button>:
      <button disabled={stopping} onClick={cancel}>{t('cancelCheck')}</button>}</div>
  </dialog>;
}
