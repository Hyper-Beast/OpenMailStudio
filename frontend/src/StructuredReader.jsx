import {PopoutButton} from './PopoutButton.jsx';
import {DateField} from './DateField.jsx';
import {RecipientEnvelope} from './RecipientEnvelope.jsx';
import {displaySubject} from './mailDisplay.mjs';

const labels={CompanyName:'company',representedName:'organizer',representedSmtp:'organizer',representedAddress:'organizer',
  start:'starts',end:'ends',startZone:'starts',endZone:'ends',zoneDescription:'sourceZone',seriesZone:'series',
  wallStart:'starts',wallEnd:'ends',ruleStart:'starts',ruleEnd:'ends',Body:'notesField'};
function label(k,t){
  if(/^Email[123]/.test(k))return t('email')+' '+k[5]+(k.endsWith('Type')?' · '+t('listType'):'');
  if(/TelephoneNumber|PagerNumber|FaxNumber|TelexNumber|ISDNNumber/.test(k)){
    const prefix=k.replace(/TelephoneNumber|Number/g,'');
    const place={Business:'business',Business2:'business',Home:'home',Home2:'home',Mobile:'mobile',Other:'otherField'}[prefix];
    return t('phone')+' · '+(place?t(place)+(prefix.endsWith('2')?' 2':''):prefix.replace(/([a-z])([A-Z])/g,'$1 $2'));
  }
  if(labels[k])return t(labels[k]);
  if(k==='PostalAddress')return t('addressField');
  if(k.includes('Address')){
    const [prefix,part]=k.split('Address');
    const suffix={Street:'street',City:'city',State:'stateField',Country:'country',PostalCode:'postal',PostOfficeBox:'poBox'}[part];
    return t({Business:'business',Home:'home',Other:'otherField'}[prefix]||'addressField')+' · '+t(suffix||'addressField');
  }
  return t(labels[k]||k);
}
export function StructuredReader({record:r,t,lang,session,popout,onWindow,children}){
  const fields=r.fields||[],f=Object.fromEntries(fields.map(p=>[p.key,p.value]));
  const person=r.item_kind==='contact',group=r.item_kind==='group',event=!person&&!group;
  const title=r.display_name||displaySubject(r.subject)||t(person?'contact':r.item_kind);
  const sourceKeys=new Set(['stateFlags','meetingType','sequence','allDay','recurring','window','wallStart','wallEnd','start','end']);
  const local=new Intl.DateTimeFormat(lang,{dateStyle:'medium',timeStyle:'long'});
  const row=(key,value,title=label(key,t),id=key)=><div key={id}><dt>{title}</dt><dd data-field={key}>{value}</dd></div>;
  return <article className="structured-card" data-kind={r.item_kind} data-record={r.nid}>
    <header><span className="eyebrow">{t(r.item_kind)}</span>
      <div className="subject-group"><h1>{title}</h1>{popout&&<PopoutButton label={t('popout')} onClick={popout}/>}</div>
    </header>
    {children}
    {r.structured_partial||r.truncated||r.state!=='ok'?<p role="status">{t('partialFields')}</p>:null}
    {group&&<section data-group-roster=""><h2>{t('groupMembers')}{r.group_members&&' ('+r.group_members.length+')'}</h2>
      {r.group_members?<ul className="group-members">{r.group_members.map((m,i)=><li key={i} data-group-member="">
        {m.name&&<strong data-member-name="">{m.name}</strong>}
        {m.address&&<div>{m.address_type&&m.address_type.toUpperCase()!=='SMTP'&&<span>{m.address_type}: </span>}
          <span data-member-address="">{m.address}</span></div>}
        {!m.name&&!m.address&&t('memberUnavailable')}
      </li>)}</ul>:<p>{t(r.structured_partial?'memberUnavailable':'noGroupRoster')}</p>}
    </section>}
    <dl>{fields.filter(p=>!sourceKeys.has(p.key)).map(({key,value},i)=>{
      let heading=label(key,t),shown=value;
      if(['startZone','endZone','seriesZone'].includes(key))heading=t('sourceZone')+' · '+heading;
      if(key==='weekMask')shown=Array.from({length:7},(_,d)=>(Number(value)&1<<d)?new Intl.DateTimeFormat(lang,{weekday:'short',timeZone:'UTC'}).format(Date.UTC(2026,2,1+d)):null).filter(Boolean).join(', ');
      return row(key,shown,heading,key+i);
    })}
    {['request','cancel','meetingOther'].includes(r.item_kind) && (r.sender || r.sender_address) &&
      row('sender',r.sender && r.sender_address && r.sender !== r.sender_address
        ? r.sender+' <'+r.sender_address+'>' : r.sender || r.sender_address,t('viewer_sender'))}
    {person&&!f.FullName&&row('FullName',t('notStored'))}
    {person&&![1,2,3].some(n=>f['Email'+n+'Address'])&&row('missingEmail',t('notStored'),t('email'))}
    {event && ['start','end'].map((k,i)=>{
      const wall=i?'wallEnd':'wallStart',zone=i?f.endZone:f.startZone;
      return <div className="time-entry" key={k}><dt>{t(i?'ends':'starts')}{f.allDay==='1'?' · '+t('allDay'):''}</dt>
        {f[wall]&&<dd data-field={wall}>{f.allDay==='1'?f[wall].slice(0,10):f[wall]} {zone||f.zoneDescription||''}</dd>}
        {f[k]?<><dd data-field={k}>{f[k]}</dd>{f.allDay!=='1'&&<dd data-local={k}>{t('localTime')} · {local.format(new Date(f[k]))}</dd>}</>:<dd>{t('notStored')}</dd>}
      </div>;
    })}
    {r.body&&row('Body',r.body)}
    </dl>
    {r.body_state?.includes('partial')&&<p role="status">{t('viewer_simplified_partial')}</p>}
    {event&&(r.item_kind!=='appointment'||r.calendar_roster)&&<section><h2>{t('attendees')}</h2><RecipientEnvelope key={session+':'+r.nid} meeting calendarRoster={r.calendar_roster} session={session} nid={r.nid} to={r.recipients} cc={r.cc} t={t}/></section>}
    {f.recurring&&<section><h2>{t('series')}</h2>{f.window?<><label>{t('occurrenceDates')} <DateField t={t} lang={lang} label={t('occurrenceDates')} value={f.window}
      min="1601-01-02" max="9767-01-01" onChange={(v,valid)=>{if(valid&&v)onWindow(Math.floor(Date.parse(v)/86400000)+134774);}}/></label>
      {' – '}{new Date(Date.parse(f.window+'T00:00Z')+30*86400000).toISOString().slice(0,10)}
      <ol>{r.occurrences.map(o=><li key={o.start} data-occurrence="" data-start={o.start} data-end={o.end} data-wall-start={o.wallStart} data-wall-end={o.wallEnd}>
        <b>{displaySubject(o.subject)||t('appointment')}</b><br/>{o.wallStart} – {o.wallEnd} {f.seriesZone||f.startZone||f.zoneDescription}<br/>{o.start} – {o.end}<br/>{o.location}</li>)}</ol>
      {!r.occurrences.length&&<p>0</p>}</>:<p>{t('partialFields')}</p>}</section>}
  </article>;
}
