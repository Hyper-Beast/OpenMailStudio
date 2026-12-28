import {useLayoutEffect,useRef} from 'react';
import {mailRuns} from './mailDisplay.mjs';
import {SearchHit} from './SearchHit.jsx';

export function PlainBody({text,terms}) {
  const body=useRef(null);
  useLayoutEffect(()=>{
    if(!terms?.length)return;
    const hit=body.current.querySelector('mark.search-hit');
    const pane=hit?.closest('.native-body-fallback,.reading,.reader-window,.structured-card');
    if(!pane)return;
    function center(){
      const line=hit.getClientRects()[0];
      if(!line?.height || !pane.clientHeight)return false;
      const top=pane.getBoundingClientRect().top+pane.clientTop;
      pane.scrollBy({top:line.top+line.height/2-top-pane.clientHeight/2,behavior:'instant'});
      return true;
    }
    if(center())return;
    // A narrow window can load the selected message before its reading pane is shown.
    const observer=new ResizeObserver(()=>{if(center())observer.disconnect();});
    observer.observe(pane);return ()=>observer.disconnect();
  },[text,terms]);
  return <p ref={body} className="plain-body" id="message-first-paragraph">
    {mailRuns(text.replace(/\r\n?/g,'\n')).map((r,n)=>r.url?<a className="mail-url" key={n} href={r.text} onClick={e=>e.preventDefault()}><SearchHit value={r.text} terms={terms}/></a>:<SearchHit key={n} value={r.text} terms={terms}/>)}
  </p>;
}
