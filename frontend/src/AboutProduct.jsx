import {useRef,useState} from 'react';
import {BookOpen16Regular,Info24Regular,ChevronRight20Regular,Open16Regular,Mail20Regular,
  Search20Regular,Database20Regular,PlugConnected20Regular} from '@fluentui/react-icons';
import {Button} from '@fluentui/react-components';
import {LetterArt,legal,SponsorLinks} from './Support.jsx';
import {messages} from './supportStrings.mjs';
import {IconCommand} from './Appearance.jsx';
import mark from '../../resources/OpenMailStudio/about-128.png';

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
    <summary translate="no">{entry.label}{entry.packages&&<small>{entry.packages.length}</small>}</summary>
    {entry.packages?entry.packages.map(pkg=><LicenseNotice key={pkg.label} entry={pkg}/>):
      <pre translate="no">{entry.terms}</pre>}
  </details>;
}

function Licenses({entries,t,lang}) {
  const [product,...thirdParty]=entries;
  const [notice,read,third]=legal[lang];
  return <div className="license-list" id="licenses" tabIndex={0} aria-label={t('aboutLicenses')}>
    {product?<><section className="project-license">
      <h3 translate="no">{product.label}</h3>
      <small translate="no">© 2026 OpenMailStudio and OST2PST contributors</small>
      <p>{notice}</p>
      <details className="terms"><summary>{read}</summary><pre translate="no">{product.terms}</pre></details>
    </section>
    <h3 className="third-party">{third} <small>{thirdParty.length}</small></h3>
    {groupNotices(thirdParty).map(entry=><LicenseNotice key={entry.label} entry={entry}/>)}</>:
    <p>{t('aboutNoticesFile')}</p>}
  </div>;
}

export function AboutProduct({t,lang}) {
  const dialog=useRef(null),trigger=useRef(null),close=useRef(null),licenses=useRef(null);
  const m=messages(lang);
  const [entries,setEntries]=useState(null);
  const [opened,setOpened]=useState(false);
  function showLicenses() {
    const data=document.getElementById('component-notices')?.content.textContent;
    setEntries(data?JSON.parse(data):[]);
  }
  function back() {setEntries(null);requestAnimationFrame(()=>licenses.current?.focus());}
  // The formatted body has its own HWND. Notify its layout when a shell modal opens/closes.
  const changed=()=>window.dispatchEvent(new Event('workspace-modal-change'));
  return <>
    <IconCommand ref={trigger} className="about-trigger" aria-haspopup="dialog" tooltipPosition="after"
      label={t('aboutProduct')} icon={<Info24Regular/>}
      onClick={()=>{setOpened(true);dialog.current.showModal();close.current.focus();changed();}}/>
    <dialog ref={dialog} className="about-product combined" aria-label={t(entries?'aboutLicenses':'aboutProduct')}
      onCancel={event=>{if(entries){event.preventDefault();back();}}}
      onClose={()=>{setOpened(false);setEntries(null);changed();trigger.current?.focus();}}>
      <div className="overview">
        <div className="about-identity">
          <img width="56" height="56" src={mark} alt=""/>
          <div><h2 translate="no">OpenMailStudio</h2><p>{m.subtitle}</p></div>
          <div className="badges">
            <span className="about-version">{t('aboutVersion')} <bdi translate="no">{__OPENMAILSTUDIO_VERSION__}</bdi></span>
            <button ref={licenses} className="licensePill" type="button" aria-expanded={!!entries}
              aria-controls={entries?'licenses':undefined} onClick={entries?back:showLicenses}>
              <BookOpen16Regular/>{t('aboutLicenses')}<ChevronRight20Regular/>
            </button>
          </div>
        </div>
        {!entries&&<ul className="features">{[Mail20Regular,Search20Regular,Database20Regular,PlugConnected20Regular].map((Icon,i)=>
          <li key={i}><Icon aria-hidden="true"/><span>{m.features[i]}</span></li>)}</ul>}
      </div>
      {entries?<Licenses entries={entries} t={t} lang={lang}/>:opened&&
        <section className="giving">
          <div className="givingIntro"><div><h3>{m.support}</h3><p>{m.invite}</p><small>{m.free}</small></div><LetterArt/></div>
          <SponsorLinks m={m} t={t}/>
        </section>}
      <div className="about-actions">
        {!entries&&<span><Open16Regular/>{m.browser}</span>}
        <Button ref={close} onClick={()=>entries?back():dialog.current.close()}>{t('close')}</Button>
      </div>
    </dialog>
  </>;
}
