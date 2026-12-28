import {useRef,useState} from 'react';
import {BookOpen16Regular,Info24Regular} from '@fluentui/react-icons';
import mark from '../../../resources/OpenMailStudio/about-128.png';

const scopes=new Map([['@fluentui','Fluent UI'],['@floating-ui','Floating UI'],['@griffel','Griffel']]);
const reactPackages=new Set(['react','react-dom','scheduler','use-sync-external-store']);

function groupNotices(entries) {
  const groups=new Map();
  for(const entry of entries) {
    const {name}=entry;
    const project=scopes.get(name?.split('/')[0]) ?? (reactPackages.has(name)?'React':name) ?? entry.label;
    if(!groups.has(project))groups.set(project,[]);
    groups.get(project).push(entry);
  }
  // Other packages also share a row if the bundle contains more than one version.
  return Array.from(groups,([label,packages])=>packages.length===1?packages[0]:{label,packages});
}

function LicenseNotice({entry}) {
  return <details>
    <summary translate="no">{entry.label}</summary>
    {entry.packages?entry.packages.map(pkg=><LicenseNotice key={pkg.label} entry={pkg}/>):
      <pre translate="no">{entry.terms}</pre>}
  </details>;
}

export function AboutProduct({t}) {
  const dialog=useRef(null),trigger=useRef(null),close=useRef(null),licenses=useRef(null),heading=useRef(null);
  const [entries,setEntries]=useState(null);
  function showLicenses() {
    const data=document.getElementById('component-notices')?.content.textContent;
    setEntries(data?groupNotices(JSON.parse(data)):[]);
    requestAnimationFrame(()=>heading.current?.focus());
  }
  function back() {setEntries(null);requestAnimationFrame(()=>licenses.current?.focus());}
  // The formatted body has its own HWND. Notify its layout when a shell modal opens/closes.
  const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
  return <>
    <button ref={trigger} type="button" className="icon-command about-trigger" aria-haspopup="dialog"
      title={t('aboutProduct')} aria-label={t('aboutProduct')} onClick={()=>{dialog.current.showModal();close.current.focus();changed();}}>
      <Info24Regular/>
    </button>
    <dialog ref={dialog} className={'about-product'+(entries?' about-licenses':'')} aria-label={t(entries?'aboutLicenses':'aboutProduct')}
      onCancel={event=>{if(entries){event.preventDefault();back();}}}
      onClose={()=>{setEntries(null);changed();trigger.current?.focus();}}>
      {entries?<><h2 ref={heading} tabIndex={-1}>{t('aboutLicenses')}</h2>
        <div className="license-list">
          {entries.length?entries.map(entry=><LicenseNotice key={entry.label} entry={entry}/>):
            <p>{t('aboutNoticesFile')}</p>}
        </div></>:<><div className="about-identity">
        <img width="60" height="60" src={mark} alt=""/>
        <div><h2 translate="no">OpenMailStudio</h2><p>{t('aboutSubtitle')}</p></div>
      </div>
      <div className="about-version"><span>{t('aboutVersion')}</span><bdi translate="no">{__OPENMAILSTUDIO_VERSION__}</bdi></div>
      <div className="about-version"><span>{t('aboutLicenses')}</span><strong translate="no">GPL-3.0-only</strong></div>
      <p className="about-description">{t('aboutDescription')}</p>
      </>}
      <div className="about-actions">
        {entries?<button type="button" onClick={back}>{t('back')}</button>:
          <button ref={licenses} type="button" onClick={showLicenses}><BookOpen16Regular/>{t('aboutLicenses')}</button>}
        <button ref={close} type="button" onClick={()=>dialog.current.close()}>{t('close')}</button>
      </div>
    </dialog>
  </>;
}
