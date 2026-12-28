import { memo, useEffect, useLayoutEffect, useRef, useState } from 'react';
import { Button } from '@fluentui/react-components';
import { ChevronLeft16Regular, ChevronRight16Regular } from '@fluentui/react-icons';
import { MailboxMenu } from './MailboxMenu.jsx';

// The grid takes dated occurrences. UI0 supplies single, non-recurring UTC fixtures.
const events = [
  {title:'North Pier · Field walk', start:'2026-11-24T09:30Z', end:'2026-11-24T10:15Z', place:'North Pier · East gate', host:'Mira Lin'},
  {title:'November proof review', start:'2026-11-24T14:00Z', end:'2026-11-24T15:00Z', place:'Northline Studio · Room 2', host:'Ada Chen'},
  {title:'Field guide · Photo edit', start:'2026-11-27T11:00Z', end:'2026-11-27T11:45Z', place:'Northline Studio · Photo desk', host:'Eli Park'},
].map(e => ({...e,start:Date.parse(e.start),end:Date.parse(e.end)}));
const day = 86400000;
const monday = date => date - (new Date(date).getUTCDay()+6)%7 * day;
const monthOf = (date, offset=0) => Date.UTC(new Date(date).getUTCFullYear(),new Date(date).getUTCMonth()+offset,1);
const days = (start,count) => Array.from({length:count}, (_,i) => start+i*day);
const fmt = (lang, opts, value) => new Intl.DateTimeFormat(lang,{...opts,timeZone:'UTC'}).format(value);
function Arrows({ label, move, t }) {
  return [-1,1].map(n => <button className="icon-button" type="button" key={n} aria-label={t(n < 0 ? 'previous' : 'next') + ' · ' + label}
    onClick={() => move(n)}>{n < 0 ? <ChevronLeft16Regular/> : <ChevronRight16Regular/>}</button>);
}
function EventDialog({event, close, t, lang}) {
  const ref = useRef(null);
  useEffect(() => {
    const dialog = ref.current; dialog.showModal(); return () => dialog.close();
  }, []);
  const times = new Intl.DateTimeFormat(lang,{dateStyle:'medium',timeStyle:'short',timeZone:'UTC'});
  return <dialog ref={ref} aria-labelledby="event-heading" onCancel={e => {e.preventDefault(); close();}}>
    <h2 id="event-heading">{event.title}</h2>
    <dl><dt>{t('viewer_date')}</dt><dd>{times.formatRange(event.start,event.end)} UTC</dd>
      <dt>{t('location')}</dt><dd>{event.place}</dd><dt>{t('organizer')}</dt><dd>{event.host}</dd></dl>
    <Button onClick={close}>{t('close')}</Button>
  </dialog>;
}
export const CalendarView = memo(function CalendarView({active, lang, t, onAction}) {
  const [date, setDate] = useState(monday(events[0].start - events[0].start % day));
  const [month, setMonth] = useState(monthOf(date)), [period,setPeriod] = useState('workWeek');
  const [event, setEvent] = useState(null);
  const scroll = useRef(null), initialScroll = useRef(false);
  useLayoutEffect(() => {
    if (active && !initialScroll.current) {
      scroll.current.scrollTop = 8 * scroll.current.querySelector('.hour-tick').offsetHeight;
      initialScroll.current = true;
    }
  }, [active]);
  const pick = (d, mode=period) => {
    if (mode === 'workWeek' && [0,6].includes(new Date(d).getUTCDay())) mode = 'week';
    setPeriod(mode); setDate(d); setMonth(monthOf(d));
  };
  const first = period === 'day' ? date : monday(date);
  const columns = days(first,period === 'day' ? 1 : period === 'week' ? 7 : 5);
  const mini = days(monday(month),42);
  const range = new Intl.DateTimeFormat(lang,{year:'numeric',month:'short',day:'numeric',timeZone:'UTC'}).formatRange(first,columns.at(-1));
  return <main hidden={!active} className="schedule" aria-label={t('calendar')}>
    <aside className="calendar-side">
      <div className="month-bar"><b>{fmt(lang,{year:'numeric',month:'long'},month)}</b>
        <Arrows t={t} label={t('month')} move={n => setMonth(monthOf(month,n))}/></div>
      <div className="mini-month">
        {mini.slice(0,7).map(d => <small key={d}>{fmt(lang,{weekday:'short'},d)}</small>)}
        {mini.map(d => <button type="button" key={d} aria-label={fmt(lang,{dateStyle:'full'},d)} aria-pressed={d === date}
          data-other={monthOf(d)!==month} data-visible={columns.includes(d)} onClick={() => pick(d)}>{new Date(d).getUTCDate()}</button>)}
      </div>
      <div className="calendar-source"><MailboxMenu t={t} onAction={onAction}/></div>
    </aside>
    <section className="schedule-main">
      <div className="calendar-tools"><MailboxMenu className="mobile-source" t={t} onAction={onAction}/>
        <Button size="small" onClick={() => {const n = Date.now(); pick(n - n%day);}}>{t('today')}</Button>
        <Arrows t={t} label={t(period)} move={n => pick(date+n*(period === 'day' ? 1 : 7)*day)}/>
        <h1>{range}</h1>
        <div className="periods">{['day','workWeek','week'].map(mode => <button type="button" key={mode}
          aria-pressed={period===mode} onClick={() => pick(mode==='workWeek' && date >= monday(date)+5*day ? monday(date) : date,mode)}>{t(mode)}</button>)}</div>
      </div>
      <div ref={scroll} className="schedule-scroll" tabIndex={0} aria-label={range}>
        <div className="time-grid" style={{'--days':columns.length}}>
          <div className="day-head"><small>UTC</small>{columns.map(d => <div key={d} data-current={d===date}>
            <b>{new Date(d).getUTCDate()}</b><small>{fmt(lang,{weekday:'long'},d)}</small></div>)}</div>
          <div className="hour-track">{Array.from({length:24}, (_,h) => <span className="hour-tick" key={h}>{String(h).padStart(2,'0')}:00</span>)}</div>
          {columns.map(d => <div className="day-track" key={d}>
            {events.filter(e => e.start < d+day && e.end > d).map(e => {
              const from = Math.max(e.start,d), to = Math.min(e.end,d+day);
              return <button className="calendar-event" key={e.title} type="button" onClick={() => setEvent(e)}
                style={{top:100*(from-d)/day+'%',height:100*(to-from)/day+'%'}}>
                <b>{e.title}</b><small>{fmt(lang,{timeStyle:'short'},e.start)} · {e.host}</small>
              </button>;
            })}
          </div>)}
        </div>
      </div>
    </section>
    {event && <EventDialog event={event} t={t} lang={lang} close={() => setEvent(null)}/>}
  </main>;
});
