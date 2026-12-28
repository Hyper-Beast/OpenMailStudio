import { memo, useState } from 'react';
import { CalendarLtr24Regular, Folder20Regular, Mail24Regular, People24Regular } from '@fluentui/react-icons';
import { MailboxMenu } from './MailboxMenu.jsx';
import { Avatar } from './Reader.jsx';
import { CalendarView } from './CalendarView.jsx';
import { IconCommand } from './Appearance.jsx';

const icons = {mail:Mail24Regular, calendar:CalendarLtr24Regular, contacts:People24Regular};
export function ViewRail({view, change, ready, t, children}) {
  return <aside className="view-rail"><nav className="view-links" aria-label={t('modules')}>
    {Object.entries(icons).map(([name, Icon]) => <IconCommand key={name} disabled={!ready}
      label={t(name)} tooltipPosition="after" aria-current={view === name ? 'page' : undefined}
      onClick={() => change(name)} icon={<Icon/>}/>)}
  </nav><div className="rail-preferences">{children}</div></aside>;
}

// Separate fictional records: contacts are not inferred from message participants.
const people = [
  {id:'ada', folder:'yourContacts', person:'Ada Chen', role:'Copy editor', company:'Northline Studio', email:'ada.chen@example.invalid', color:3},
  {id:'eli', folder:'pier', person:'Eli Park', role:'Photographer', company:'Northline Studio', email:'eli.park@example.invalid', color:1},
  {id:'mira', folder:'yourContacts', person:'Mira Lin', role:'Field editor', company:'Northline Studio', email:'mira.lin@example.invalid', color:0},
];

export const RecordView = memo(function RecordView({view, t, lang, onAction}) {
  const [folder,setFolder] = useState('yourContacts'), [filter,setFilter] = useState(''), [selected,setSelected] = useState(null);
  const needle = filter.trim().toLocaleLowerCase(lang);
  const records = people.filter(r => r.folder === folder && [r.person,r.email,r.company].some(s => s.toLocaleLowerCase(lang).includes(needle)));
  const current = records.find(r => r.id === selected) ?? records[0];
  return <><CalendarView active={view==='calendar'} t={t} lang={lang} onAction={onAction}/>
    <main hidden={view!=='contacts'} className="record-view" aria-label={t('contacts')}>
    <nav className="contacts-nav" aria-label={t('folders')}><MailboxMenu t={t} onAction={onAction}/>
      {['yourContacts','pier','archive'].map(id => <button type="button" key={id} aria-current={id===folder?'page':undefined}
        onClick={() => {setFolder(id); setFilter(''); setSelected(null);}}><Folder20Regular/>{t(id)}</button>)}
    </nav>
    <section className="record-list">
      <header><strong>{t(folder)}</strong></header>
      <div className="contact-filter"><input type="search" aria-label={t('findContacts')} placeholder={t('findContacts')}
        value={filter} onChange={e=>setFilter(e.target.value)}/></div>
      {!records.length && <p className="contact-empty" role="status">{t(needle ? 'search_no_matches' : 'noContacts')}</p>}
      {records.map(r => <button key={r.id} type="button" aria-pressed={r.id === current.id}
        onClick={() => setSelected(r.id)}><Avatar item={r}/>
        <span><b>{r.person}</b><small>{r.role}</small></span>
      </button>)}
    </section>
    {current && <article className="record-sheet">
      <header><Avatar item={current}/>
        <div><h1>{current.person}</h1><span>{current.role}</span></div>
      </header>
      <dl>{['email','company'].map(key => <div key={key}><dt>{t(key)}</dt><dd>{current[key]}</dd></div>)}</dl>
    </article>}
  </main></>;
});
