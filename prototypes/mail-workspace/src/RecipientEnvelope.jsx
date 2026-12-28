import {useEffect,useRef,useState} from 'react';
import {request} from './desktopBridge.js';
import {SearchHit} from './SearchHit.jsx';
import {collapsedRecipients as collapsedLimit,recipientGroups} from './recipientDisplay.mjs';

const roles=[['to','viewer_to'],['cc','viewer_cc'],['bcc','bcc'],['other','otherRecipients']];
export function RecipientEnvelope({session,nid,to,cc,t,terms,meeting=false,calendarRoster=false}) {
  const [expanded,expand]=useState(false),[attempt,retry]=useState(0);
  const cache=useRef(null);
  const [view,setView]=useState({rows:[],total:null,partial:false,status:'loading'});
  useEffect(()=>{
    let active=true;
    if(cache.current?.session!==session || cache.current?.nid!==nid || cache.current?.calendarRoster!==calendarRoster)
      cache.current={session,nid,calendarRoster,rows:[],total:null,partial:false};
    const c=cache.current;
    const target=()=>Math.min(c.total??Infinity,expanded?Infinity:collapsedLimit);
    function publish(status) {
      setView({rows:c.rows.slice(0,target()),total:c.total,partial:c.partial,status});
    }
    async function load() {
      if(c.total===null || c.rows.length<target()) publish('loading');
      try {
        while(c.total===null || c.rows.length<target()) {
          const offset=c.rows.length,count=Math.min(64,target()-offset);
          const {data}=await request('recipients',{session,nid,offset,count,...(calendarRoster?{calendar_guests:true}:{})});
          if(!active) return;
          if(data.nid!==nid || data.offset!==offset || (c.total!==null && c.total!==data.total) ||
             (!data.rows.length && offset<data.total)) throw Error('recipients');
          c.total=data.total;c.partial=data.partial;c.rows.push(...data.rows);
        }
        publish('ready');
      } catch {if(active) publish('error');}
    }
    load();return ()=>{active=false;};
  },[session,nid,calendarRoster,expanded,attempt]);
  const groups=recipientGroups(view.rows,expanded);
  if(view.status==='error' && !view.rows.length) {
    let left=collapsedLimit;
    for(const [role,text] of [['to',to],['cc',cc]]) {
      groups[role]=(text||'').split(';').map(s=>s.trim()).filter(Boolean).slice(0,left);
      left-=groups[role].length;
    }
  }
  const guestLabels={to:'requiredGuests',cc:'optionalGuests',bcc:'roomGuests',organizer:'organizer',other:'otherRecipients'};
  const guests=meeting?view.rows.map(row=>({...row,role:row.organizer?'organizer':row.role})):null;
  return <div className="recipient-envelope" data-status={view.status} data-total={view.total}>
    {meeting?<dl className="envelope expanded">{Object.entries(guestLabels).map(([role,key])=>{
      const matching=guests.filter(r=>r.role===role);
      return matching.length>0&&<div key={role}><dt>{t(key)}</dt><dd>{matching.map((r,i)=><span key={i} data-guest={role}>
        {r.name}{r.name&&r.address&&r.name!==r.address?' <':''}{r.address!==r.name?r.address:''}{r.name&&r.address&&r.name!==r.address?'>':''}
      </span>)}</dd></div>;
    })}</dl>:
    <dl className={'envelope'+(expanded?' expanded':'')}>{roles.map(([role,key])=>
      (role==='to' || groups[role].length>0) && <div key={role}><dt>{t(key)}</dt>
        <dd><SearchHit value={groups[role].join('; ') || (role==='to' && view.total===null && view.status==='loading'?'…':'')} terms={terms?.[role]}/></dd></div>)}</dl>}
    {view.total>collapsedLimit && <button type="button" className="recipient-link" aria-expanded={expanded}
      onClick={()=>expand(!expanded)}>{expanded?t('collapseRecipients'):t(view.partial?'expandKnownRecipients':'expandRecipients',view.total)}</button>}
    {expanded && view.status==='loading' && <small role="status">{t('viewer_loading')}</small>}
    {(view.partial || view.status==='error') && <small role="status">{t('recipientPartial')}
      {view.status==='error' && <button type="button" className="recipient-link" onClick={()=>retry(n=>n+1)}>{t('retryRecipients')}</button>}</small>}
  </div>;
}
