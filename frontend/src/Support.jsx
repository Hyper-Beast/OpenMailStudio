import {useEffect,useRef,useState} from 'react';
import {Button,Checkbox} from '@fluentui/react-components';
import {Dismiss20Regular,Open16Regular} from '@fluentui/react-icons';
import {onSupport,recordSupport,request} from './desktopBridge.js';
import {messages} from './supportStrings.mjs';

export function LetterArt(){
  return <svg className="letterArt" viewBox="0 0 260 168" fill="none" aria-hidden="true">
    <defs>
      <linearGradient id="sky" x1="0" y1="0" x2=".4" y2="1"><stop stopColor="#b6e3ff"/><stop offset="1" stopColor="#65aeef"/></linearGradient>
      <linearGradient id="flap" x1="0" y1="0" x2=".8" y2="1"><stop stopColor="#8bc8ff"/><stop offset="1" stopColor="#4199e8"/></linearGradient>
      <linearGradient id="fold" x1="0" y1="0" x2=".7" y2="1"><stop stopColor="#3f9ae5"/><stop offset="1" stopColor="#1260ac"/></linearGradient>
      <linearGradient id="heart" x1="0" y1="0" x2=".65" y2="1"><stop stopColor="#ff918b"/><stop offset="1" stopColor="#e24363"/></linearGradient>
      <linearGradient id="sheet" x1="0" y1="0" x2=".3" y2="1"><stop stopColor="#fff"/><stop offset=".58" stopColor="#fff"/><stop offset="1" stopColor="#cae6ff"/></linearGradient>
      <filter id="shade" x="-50%" y="-50%" width="200%" height="200%"><feDropShadow dx="1" dy="6" stdDeviation="6" floodColor="#175eae" floodOpacity=".18"/></filter>
      <filter id="heartShadow" x="-50%" y="-50%" width="200%" height="200%"><feDropShadow dy="2" stdDeviation="2" floodColor="#aa3251" floodOpacity=".19"/></filter>
      <path id="spark" d="M0 -9Q1 -1 8 0Q1 1 0 9Q-1 1 -8 0Q-1 -1 0 -9Z"/>
    </defs>
    <path d="M7 107C27 132 68 118 61 96C56 80 36 99 62 112S194 110 216 66" stroke="#7ab7e9" strokeWidth="1.6" strokeLinecap="round" strokeDasharray="3 5"/>
    <circle cx="60" cy="68" r="3.5" fill="#a0ccf5"/><circle cx="213" cy="105" r="3" fill="#f7a897"/>
    <use href="#spark" transform="translate(82 31)" fill="#f6b453"/><use href="#spark" transform="translate(200 39) scale(1.25)" fill="#66a9e9"/>
    <use href="#spark" transform="translate(228 124) scale(.8)" fill="#f5b54f"/>
    <g transform="translate(8 0) rotate(-9 126 88)" filter="url(#shade)">
      <path d="M67 68L118 25Q126 18 135 25L185 68V128Q185 138 175 138H77Q67 138 67 128Z" fill="url(#fold)"/>
      <rect x="80" y="40" width="92" height="84" rx="8" fill="url(#sheet)" stroke="#d0e6ff"/>
      <path d="M126 92C117 86 103 76 103 65C103 52 118 48 126 59C134 48 149 52 149 65C149 76 135 86 126 92Z" fill="url(#heart)" filter="url(#heartShadow)"/>
      <path d="M67 68L129 104L73 137Q67 136 67 128Z" fill="url(#sky)"/>
      <path d="M185 68L123 104L179 137Q185 136 185 128Z" fill="url(#flap)"/>
      <path d="M69.5 135L118 103Q126 98 134 103L182.5 135Q180 138 174 138H78Q72 138 69.5 135" fill="url(#fold)"/>
      <path d="M72 134L118 103Q126 98 134 103L180 134" stroke="white" strokeOpacity=".35"/>
    </g>
  </svg>
}
function PayIcon({type}){
 if(type==='PayPal')return <svg width="44" height="44" viewBox="0 0 36 36"><path fill="#16398d" d="M11 4H21C31 4 29 19 20 20H15L14 27H7Z"/><path fill="#1091dc" d="M16 11H24C33 11 30 25 22 25H19L18 31H12Z"/><path fill="#142989" d="M16 11H24L27 11.4C27 16 24 20 20 20H14.5Z"/></svg>
 return <svg width="44" height="44" viewBox="0 0 44 44"><circle cx="22" cy="22" r="21" fill="#202634"/><path d="M26 14h5a6 6 0 0 1 0 12h-5" stroke="white" strokeWidth="3.5" fill="none"/><path d="M8 14q0-2 2-2h20v14q0 6-6 6H14q-6 0-6-6Z" fill="white"/><path d="M19 28l-5-5c-5-5 1-10 5-5 4-5 10 0 5 5Z" fill="#ff5d65"/></svg>
}
export const legal={
 'zh-Hans':['可按本许可修改和再分发本程序。本程序不提供担保。','查看许可全文','第三方声明'],
 'zh-Hant':['您可依本授權修改及再散布本程式。本程式不提供擔保。','檢視授權全文','第三方聲明'],
 en:['You may modify and redistribute this program under this license. It comes without warranty.','Read the full license','Third-party notices'],
 ja:['本ライセンスに従って本ソフトウェアを改変・再配布できます。本ソフトウェアは無保証です。','ライセンス全文を表示','サードパーティに関する通知'],
 fr:['Vous pouvez modifier et redistribuer ce logiciel selon les termes de cette licence. Il est fourni sans garantie.','Lire la licence complète','Mentions des tiers'],
 it:['Puoi modificare e ridistribuire il programma ai sensi di questa licenza. Il programma è fornito senza garanzia.','Leggi la licenza completa','Note di terze parti'],
 es:['Puedes modificar y redistribuir este programa bajo esta licencia. Se ofrece sin garantía.','Ver licencia completa','Avisos de terceros'],
 de:['Sie dürfen das Programm gemäß dieser Lizenz ändern und weitergeben. Es wird ohne Gewährleistung bereitgestellt.','Vollständige Lizenz anzeigen','Hinweise zu Drittanbietern'],
 ko:['이 라이선스에 따라 프로그램을 수정하고 재배포할 수 있습니다. 이 프로그램은 보증 없이 제공됩니다.','라이선스 전문 보기','타사 고지 사항'],
 'pt-BR':['Você pode modificar e redistribuir este programa sob os termos desta licença. Ele é fornecido sem garantia.','Ver licença completa','Avisos de terceiros']
};

const channels=[['paypal','PayPal','paypal.me/KirinH93'],['kofi','Ko-fi','ko-fi.com/hyperbeast']];

export function SponsorLinks({m,t,onOpen}) {
  const [error,setError]=useState(false),[busy,setBusy]=useState(false);
  async function open(channel) {
    setBusy(true);setError(false);
    try {await request('support_open',{channel});onOpen?.();}
    catch {setError(true);}
    finally {setBusy(false);}
  }
  return <>
    <div className="ways" role="group" aria-label={m.choose}>{channels.map(([channel,name,hint])=>
      <button key={channel} type="button" disabled={busy} onClick={()=>open(channel)} aria-description={m.browser}>
        <PayIcon type={name}/><span translate="no"><strong>{name}</strong><small>{hint}</small></span>
        <Open16Regular aria-hidden="true"/>
      </button>)}</div>
    {error&&<p role="alert" className="support-error">{t('operation_error')}</p>}
  </>;
}

function Reminder({kind,lang,t,dismiss}) {
  const dialog=useRef(null),[stop,setStop]=useState(false),[error,setError]=useState(false);
  const m=messages(lang);
  useEffect(()=>{
    const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
    dialog.current.showModal();changed();
    return changed;
  },[]);
  async function close(){
    if(stop){
      try {await request('support_disable');}
      catch {setError(true);return;}
    }
    dialog.current?.close();
  }
  return <dialog ref={dialog} className="thanks notice-dialog" aria-labelledby="thanks-title"
    onCancel={e=>{e.preventDefault();close();}} onClose={dismiss}>
    <Button className="cross" aria-label={t('close')} appearance="subtle" icon={<Dismiss20Regular/>} onClick={close}/>
    <div className="ask"><LetterArt/><div><h2 id="thanks-title">{m.thanks}</h2>
      <p>{m[kind]}<br/>{m.invite}</p>
      <p className="free">{m.free}</p></div></div>
    <SponsorLinks m={m} t={t} onOpen={close}/>
    {error&&<p role="alert" className="support-error">{t('operation_error')}</p>}
    <div className="askActions"><label><Checkbox checked={stop} onChange={(_,d)=>{setError(false);setStop(d.checked);}}/>{m.never}</label>
      <Button autoFocus onClick={close}>{stop?t('close'):m.later}</Button></div>
  </dialog>;
}

export function SupportReminder({lang,t,launch=false,blocked=false}) {
  const [pending,setPending]=useState(null),[visible,setVisible]=useState(null);
  const started=useRef(false);
  useEffect(()=>{
    const off=onSupport(kind=>{
      if(kind==='disabled'){setPending(null);setVisible(null);}
      else if(['general','pst','ost'].includes(kind))setPending(kind);
    });
    if(launch&&!started.current){started.current=true;recordSupport('launch');}
    return off;
  },[launch]);
  // Let result dialogs and file pickers finish first, including the PDF notice.
  useEffect(()=>{
    if(!pending||blocked||visible)return;
    let timer;
    function schedule(){
      clearTimeout(timer);
      if(document.hidden)return;
      timer=setTimeout(()=>{
        if(document.querySelector('dialog[open]')||document.body.classList.contains('printing-mail'))return schedule();
        setVisible(pending);setPending(null);
      },350);
    }
    schedule();
    document.addEventListener('visibilitychange',schedule);
    return ()=>{clearTimeout(timer);document.removeEventListener('visibilitychange',schedule);};
  },[pending,blocked,visible]);
  return visible?<Reminder kind={visible} lang={lang} t={t} dismiss={()=>{setVisible(null);setPending(null);}}/>:null;
}
