import {useEffect,useRef,useState} from 'react';
import {request} from './desktopBridge.js';

export function ResourceStatus({t}) {
  const [info,setInfo]=useState(null),[memory,setMemory]=useState(25),[cpu,setCpu]=useState(50);
  const [busy,setBusy]=useState(false),[error,setError]=useState(false);
  const [polling,setPolling]=useState(false);
  const pending=useRef(false),alive=useRef(true),panel=useRef(null);
  useEffect(()=>{
    alive.current=true;
    async function read() {
      if(pending.current) return;
      pending.current=true;setPolling(true);
      try {const r=await request('resource_info');if(alive.current)setInfo(r.data);}
      catch { /* Keep the last reading until the next poll. */ }
      finally {pending.current=false;if(alive.current)setPolling(false);}
    }
    read();const timer=setInterval(read,5000);
    return ()=>{alive.current=false;clearInterval(timer);};
  },[]);
  const memoryPercent=info?.memory_percent,cpuPercent=info?.cpu_percent;
  useEffect(()=>{if(memoryPercent!=null)setMemory(memoryPercent);},[memoryPercent]);
  useEffect(()=>{if(cpuPercent!=null)setCpu(cpuPercent);},[cpuPercent]);
  async function apply() {
    if(pending.current) return;
    pending.current=true;setBusy(true);setError(false);
    try {
      const r=await request('resource_settings',{memory_percent:memory,cpu_percent:cpu});
      if(alive.current) {
        setInfo(r.data);
        if(panel.current) {
          panel.current.open=false;
          panel.current.querySelector('summary')?.focus();
        }
      }
    } catch {if(alive.current)setError(true);}
    finally {pending.current=false;if(alive.current)setBusy(false);}
  }
  const mib=value=>Math.round(value/1048576);
  return <details className="resource-status" ref={panel}>
    <summary title={t('resources')}>{info?t('resourceSummary',mib(info.committed),mib(info.budget),info.threads):t('resources')}</summary>
    <div className="resource-panel">
      <strong>{t('resources')}</strong>
      {info && <p>{t('resourceAvailable',(info.available/1073741824).toFixed(1),info.logical)}</p>}
      <label>{t('resourceMemory')}<select value={memory} onChange={e=>setMemory(Number(e.target.value))} disabled={busy}>
        {[25,50,75].map(n=><option key={n} value={n}>{n}%</option>)}
      </select></label>
      <label>{t('resourceCpu')}<select value={cpu} onChange={e=>setCpu(Number(e.target.value))} disabled={busy}>
        {[25,50,75].map(n=><option key={n} value={n}>{n}%</option>)}
      </select></label>
      <p>{t('resourceHelp')}</p>
      {info?.deferred && <p role="status">{t('resourceDeferred')}</p>}
      {error && <p role="status">{t('resourceRetry')}</p>}
      <button type="button" onClick={apply} disabled={busy || polling}>{t('resourceApply')}</button>
    </div>
  </details>;
}
