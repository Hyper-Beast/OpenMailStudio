import { useEffect, useRef, useState } from 'react';
import { createPortal } from 'react-dom';
import {createDOMRenderer,RendererProvider,FluentProvider,webLightTheme} from '@fluentui/react-components';
import {WorkspaceHints} from './WorkspaceHints.jsx';
import { attachments, readBody, stateText } from './mailbox.mjs';
import { Letter } from './Letter.jsx';
export { Avatar } from './Letter.jsx';

export function Reader({ item, t, lang, popout }) {
  return <Letter {...{item,t,lang,popout}} body={item && readBody(item)} files={item ? attachments(item) : []}
    warnings={stateText[item?.state] ? [stateText[item.state]] : []}/>;
}

// Only trusted fixture text is mounted. An actual body renderer is a separate UI1 boundary.
export function useReaders(t, lang) {
  const owned = useRef(new Map());
  const [windows, setWindows] = useState([]);
  const [blocked, setBlocked] = useState(false);
  function open(item) {
    const entries = owned.current;
    if (entries.get(item.id)?.closed) entries.delete(item.id);
    if (entries.has(item.id)) { entries.get(item.id).focus(); return; }
    if (entries.size >= 4) { setBlocked(true); return; }
    const win = window.open('', '_blank', 'popup,width=740,height=760');
    if (!win) { setBlocked(true); return; }
    setBlocked(false);
    const doc = win.document;
    doc.title = item.subject + ' · OpenMailStudio';
    for (const sheet of document.querySelectorAll('link[rel=stylesheet]')) {
      const link = doc.createElement('link');
      link.rel = 'stylesheet'; link.href = sheet.href; doc.head.append(link);
    }
    doc.body.className = 'reader-window';
    win.addEventListener('keydown', e => { if (e.key === 'Escape' && !e.defaultPrevented) win.close(); });
    win.addEventListener('pagehide', () => {
      entries.delete(item.id);
      setWindows(current => current.filter(entry => entry.win !== win));
      setBlocked(false);
    }, { once:true });
    entries.set(item.id, win);
    const renderer=createDOMRenderer(doc);
    setWindows(current => [...current, { win, item, renderer }]);
  }
  useEffect(() => {
    const entries = owned.current;
    const close = () => { for (const win of entries.values()) if (!win.closed) win.close(); entries.clear(); };
    window.addEventListener('pagehide', close);
    return () => { window.removeEventListener('pagehide', close); close(); };
  }, []);
  useEffect(() => {
    for (const {win} of windows) if (!win.closed) {
      win.document.documentElement.lang = lang;
    }
  }, [windows, lang]);
  return { open, blocked, portals: windows.filter(e => !e.win.closed).map(({win,item,renderer}) =>
    createPortal(<RendererProvider renderer={renderer} targetDocument={win.document}>
      <FluentProvider targetDocument={win.document} theme={webLightTheme} style={{display:'contents'}}>
        <WorkspaceHints doc={win.document}/><Reader item={item} t={t} lang={lang}/>
      </FluentProvider>
    </RendererProvider>, win.document.body, item.id)) };
}
