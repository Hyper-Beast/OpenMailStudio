import { useLayoutEffect, useMemo, useRef, useState } from 'react';
import {listDateFormatter} from './mailDisplay.mjs';
import { Attach16Regular, MailRead24Regular } from '@fluentui/react-icons';
import { items } from './mailbox.mjs';
import { Avatar } from './Reader.jsx';
import {SearchHit} from './SearchHit.jsx';

export const ROW = 86;
// Key this component by view identity. Remembered position is in CSS pixels.
export function MessageList({ ids, selected, onSelect, open, activateReader, memory, listRef, lang, label, empty, folderLabel, terms }) {
  const [top, setTop] = useState(memory.top || 0);
  const [height, setHeight] = useState(700);
  const mounted = useRef(false);
  useLayoutEffect(() => {
    const el = listRef.current;
    el.scrollTop = memory.top || 0;
    setTop(el.scrollTop); setHeight(el.clientHeight);
    mounted.current = true;
    const observer = new ResizeObserver(() => setHeight(el.clientHeight));
    observer.observe(el);
    return () => { mounted.current = false; observer.disconnect(); };
  }, [listRef, memory]);
  const start = Math.max(0, Math.min(ids.length, Math.floor(top / ROW)) - 3);
  const end = Math.min(ids.length, start + Math.ceil(height / ROW) + 7);
  const listDate=useMemo(()=>listDateFormatter(lang),[lang]);
  function navigate(e) {
    const index = ids.indexOf(selected);
    if (e.key === 'Enter' && selected) { e.preventDefault(); open(items.get(selected)); return; }
    if (!ids.length || !['ArrowDown','ArrowUp','Home','End'].includes(e.key)) return;
    e.preventDefault();
    const next = e.key === 'Home' ? 0 : e.key === 'End' ? ids.length - 1 :
      Math.max(0, Math.min(ids.length - 1, index + (e.key === 'ArrowDown' ? 1 : -1)));
    onSelect(ids[next]);
    const el = listRef.current;
    if (next * ROW < el.scrollTop) el.scrollTop = next * ROW;
    else if ((next+1) * ROW > el.scrollTop + el.clientHeight) el.scrollTop = (next+1)*ROW-el.clientHeight;
  }
  return <div className="scroll-list" ref={listRef} role="listbox" aria-label={label} tabIndex={0}
    aria-activedescendant={ids.slice(start,end).includes(selected) ? 'row-' + selected : undefined}
    onScroll={e => { if (mounted.current) { memory.top = e.currentTarget.scrollTop; setTop(memory.top); } }} onKeyDown={navigate}>
    {!ids.length && <div className="blank"><MailRead24Regular/><p>{empty}</p></div>}
    <div className="row-space" style={{ height:ids.length * ROW }}>
      {ids.slice(start,end).map((id,offset) => {
        const item = items.get(id);
        return <div key={id} role="option" id={'row-' + id} aria-selected={id === selected}
          aria-posinset={start+offset+1} aria-setsize={ids.length} className="message-row"
          style={{top:(start+offset)*ROW, height:ROW}} onClick={() => {
            listRef.current.focus({preventScroll:true}); onSelect(id); activateReader();
          }} onDoubleClick={() => open(item)}>
          <Avatar item={item}/><div className="row-lines">
            <div className="row-top"><strong><SearchHit value={item.person} terms={terms?.from}/></strong><time>{listDate(item.date)}</time></div>
            <div className="row-subject"><span><SearchHit value={item.subject} terms={terms?.subject}/></span>{item.hasAttachment && <Attach16Regular/>}</div>
            <small>{folderLabel && <b>{folderLabel(item.folder)} · </b>}<SearchHit value={item.excerpt || '—'} terms={terms?.body}/></small></div></div>;
      })}
    </div>
  </div>;
}
