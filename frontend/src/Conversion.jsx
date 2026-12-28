import {Checkbox,ProgressBar} from '@fluentui/react-components';
import {useEffect,useRef,useState} from 'react';
import {FluentProvider,webLightTheme} from '@fluentui/react-components';
import {FolderOpen24Regular,ArrowSwap24Regular} from '@fluentui/react-icons';
import {onConversion,recordSupport,request} from './desktopBridge.js';
import {SupportReminder} from './Support.jsx';
import {translate,resolveLanguage} from './locale.mjs';
import {WorkspaceHints} from './WorkspaceHints.jsx';
import mark from '../../resources/OpenMailStudio/about-128.png';

export const phaseLabel=(s,t)=>t(s.phase)+(s.percent!=null?' · '+s.percent+'%':'');
export function Conversion() {
  const [s,set]=useState(null),[pending,busy]=useState(false),[problem,fail]=useState(''),[details,show]=useState(null);
  const lang=s?.lang||resolveLanguage(navigator.languages),t=translate(lang);
  const completed=useRef(null);
  useEffect(()=>{
    const off=onConversion(data=>{
      if(data.finished&&data.phase==='complete'&&data.run!=null&&completed.current!==data.run){
        completed.current=data.run;recordSupport('ost');
      }
      set(data);
    });
    request('convert_info').then(r=>set(r.data)).catch(()=>fail('operation_error'));
    return off;
  },[]);
  useEffect(()=>{document.documentElement.lang=lang;},[lang]);
  useEffect(()=>{show(null);},[s?.run,s?.source,s?.output,s?.phase]);
  async function act(op) {
    busy(true);fail('');
    try {
      const r=await request('convert_'+op);
      if(op==='details')show(r.data.text);
      else if(op==='report')show([r.data.path,r.data.items,JSON.stringify(r.data.report,null,2)].join('\n'));
      else if(r.status==='ok' && r.data.phase){set(r.data);show(null);}
    }catch{fail('operation_error');}finally{busy(false);}
  }
  return <FluentProvider theme={webLightTheme}><WorkspaceHints/>
    <SupportReminder lang={lang} t={t} blocked={!!(pending||s?.running)}/><main className="convert-page">
    <header><img src={mark} width="48" height="48" alt=""/><div><small translate="no">OpenMailStudio</small>
      <h1>OST <span>→</span> PST</h1></div></header>
    <p>{t('source_intro')}</p>
    <section className="convert-paths">
      {['source','output'].map((key,i)=><button key={key} data-pick={key} data-hint={s?.[key]} disabled={!s||s.running||pending||(!s.source&&i===1)} onClick={()=>act(key)}>
        <span className="format-tag">{i?'PST':'OST'}</span><span><small>{t(i?'destination':'source')}</small>
        <strong>{s?.[key]||t(i?'destination_title':'source_title')}</strong></span><FolderOpen24Regular/></button>)}
    </section>
    <div className="convert-compatibility">
      <label><Checkbox checked={!!s?.outlook_compatibility}
        disabled={!s?.source||pending||s.running||s.phase==='complete'}
        aria-describedby="compat-hint" onChange={()=>act('compatibility')}/>
        {t('compatibility')}</label>
      <small id="compat-hint">{t('compat_hint')}</small>
    </div>
    {s && s.phase!=='conversion' && <section className="convert-status" aria-live="polite">
      <strong>{phaseLabel(s,t)}</strong>
      {s.running && <ProgressBar thickness="large" aria-label={t('conversion')} value={s.percent??undefined} max={100}/>}
      {(s.running||s.finished)&&<small>{t('processed')} · {s.processed}</small>}
      {s.finished&&s.outcomes&&<ConversionReport data={s.outcomes} t={t} open={()=>act('report')}/>}
      {s.finished&&!s.outcomes&&<p>{t('noRunReport')}</p>}
      {s.finished&&s.resume&&<p>{t('retained')}</p>}
    </section>}
    {(problem||s?.error)&&<p role="alert">{t(problem||s.error)}</p>}
    {s?.finished&&s.failure_detail&&<p>{s.failure_detail}</p>}
    {s?.finished && <button onClick={()=>details===null?act('details'):show(null)}>{t('details')}</button>}
    {details!==null&&<pre>{details||'—'}</pre>}
    <footer><button className="convert-primary" data-run disabled={!s||pending||s.stopping||!s.source||!s.output||s.phase==='complete'}
        onClick={()=>act(s.running?'stop':s.resume?'resume':'start')}><ArrowSwap24Regular/>{t(s?.running?s.stopping?'stopping':'stop':s?.resume?'resume':'start')}</button>
    </footer>
  </main></FluentProvider>;
}

export function ConversionReport({data:d,t,open}) {
  return <div className="conversion-report">
    <p>{t('runCounts',d.converted_normal+d.converted_fai,d.skipped_corrupt+d.skipped_unsupported,d.failed)}</p>
    <p>{t('skipReasons',d.skipped_corrupt,d.skipped_unsupported)}</p>
    {(d.source_gaps>0||d.unknown_source_populations>0)&&<p>{t('sourceGaps',d.source_gaps,d.unknown_source_populations)}</p>}
    <p>{t('runEvidence')}</p><button onClick={open}>{t('runReport')}</button>
  </div>;
}
