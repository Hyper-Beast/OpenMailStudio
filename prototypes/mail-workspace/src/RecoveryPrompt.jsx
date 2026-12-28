import {useEffect,useRef} from 'react';

export function RecoveryPrompt({title,name,question,cancel,confirm,dismiss,accept,busy=false,error}) {
  const dialog=useRef(null);
  useEffect(()=>{
    const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
    dialog.current.showModal();changed();return changed;
  },[]);
  return <dialog ref={dialog} role="alertdialog" className="recent-dialog recovery-prompt"
    aria-labelledby="recovery-question" aria-describedby="recovery-explanation" onClose={dismiss}>
    <h3 id="recovery-question">{title}</h3>
    {name && <p className="recovery-filename"><bdi>{name}</bdi></p>}
    <p id="recovery-explanation">{question}</p>
    {error && <p role="alert">{error}</p>}
    <div><button autoFocus onClick={()=>dialog.current.close()}>{cancel}</button>
      <button className="primary" disabled={busy} onClick={accept}>{confirm}</button></div>
  </dialog>;
}
