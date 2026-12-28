import {useLayoutEffect,useRef,useState} from 'react';
import {bodyLayout,onBody} from './desktopBridge.js';
import {PlainBody} from './PlainBody.jsx';
import {ImageGallery} from './ImageGallery.jsx';

// The shell receives presentation state only. Mail HTML stays in the native child.
export function BodyViewport({session,nid,phase,setPhase,text,terms,t}) {
  const slot=useRef(null);
  const [external,setExternal]=useState(false);
  const [encodingFallback,setEncodingFallback]=useState(false);
  const [tableMode,setTableMode]=useState(null);
  const [gallery,setGallery]=useState(null);
  useLayoutEffect(()=>{bodyLayout('body_highlight',{session,nid,terms:terms||[]});},[session,nid,terms]);
  useLayoutEffect(()=>{
    const el=slot.current, pane=el.closest('.reading');
    let last='', raf=0;
    const stop=onBody(m=>{if(m.session===session && m.data.nid===nid) {
      setExternal(m.data.external_images===true);setPhase(m.data.phase);
      setEncodingFallback(m.data.html_encoding_fallback===true);
      setTableMode(m.data.table_mode);
      if(m.data.gallery)setGallery({...m.data.gallery,nid,session});
    }});
    function measure() {
      raf=0;
      const a=el.getBoundingClientRect(), b=pane.getBoundingClientRect(), scale=window.devicePixelRatio;
      const px=v=>Math.max(0,Math.round(v*scale));
      let left=px(Math.max(a.left,b.left)),top=px(Math.max(a.top,b.top)),
        right=px(Math.min(a.right,b.right,innerWidth)),bottom=px(Math.min(a.bottom,b.bottom,innerHeight));
      // Bottom toasts float over the shell; keep the native child below their stacking layer.
      for(const toast of document.querySelectorAll('.file-toast')) {
        const rect=toast.getBoundingClientRect();
        if(rect.width && rect.height && left<px(rect.right) && right>px(rect.left) &&
          top<px(rect.bottom) && bottom>px(rect.top)) bottom=Math.min(bottom,px(rect.top)-8);
      }
      if (right<=left || bottom<=top || document.hidden || document.querySelector('.resource-status[open],dialog[open]')) left=top=right=bottom=0;
      let menu;
      for(const node of document.querySelectorAll('[data-workspace-menu]')) {
        const r=node.getBoundingClientRect();
        if(!r.width || !r.height)continue;
        // Include the menu shadow. Round outwards at fractional Windows scaling.
        const l=Math.max(left,Math.floor((r.left-8)*scale)),u=Math.max(top,Math.floor((r.top-8)*scale)),
          v=Math.min(right,Math.ceil((r.right+8)*scale)),d=Math.min(bottom,Math.ceil((r.bottom+8)*scale));
        if(l<v && u<d)menu=menu?{left:Math.min(menu.left,l),top:Math.min(menu.top,u),right:Math.max(menu.right,v),bottom:Math.max(menu.bottom,d)}:{left:l,top:u,right:v,bottom:d};
      }
      const signature=[left,top,right,bottom,...Object.values(menu||{})].join(':');
      if (signature!==last) {last=signature;bodyLayout('body_rect',{session,nid,left,top,right,bottom,...(menu&&{menu})});}
    }
    const schedule=()=>{if(!raf)raf=requestAnimationFrame(measure);};
    const ro=new ResizeObserver(schedule);
    for(const node of [el,pane,...(el.closest('.workspace')?.children || [])])ro.observe(node);
    const byline=el.closest('.letter')?.querySelector('.byline');if(byline)ro.observe(byline);
    ro.observe(el.parentElement);
    document.addEventListener('scroll',schedule,true); window.addEventListener('resize',schedule);
    window.addEventListener('workspace-toast-change',schedule);
    window.addEventListener('workspace-menu-change',schedule);
    window.addEventListener('workspace-modal-change',measure);
    document.addEventListener('visibilitychange',measure);document.addEventListener('toggle',measure,true);measure();
    return ()=>{stop();ro.disconnect();cancelAnimationFrame(raf);window.removeEventListener('resize',schedule);
      window.removeEventListener('workspace-toast-change',schedule);
      window.removeEventListener('workspace-menu-change',schedule);
      window.removeEventListener('workspace-modal-change',measure);
      document.removeEventListener('scroll',schedule,true);document.removeEventListener('visibilitychange',measure);document.removeEventListener('toggle',measure,true);
      bodyLayout('body_detach',{session,nid});};
  },[session,nid,setPhase]);
  const visible=['shown','partial','simplified'].includes(phase);
  return <>{external && visible && <p role="note" className="remote-image-note">{t('remoteImagesOffline')}</p>}
  {encodingFallback && visible && <p role="note" className="remote-image-note">{t('htmlEncodingFallback')}</p>}
  {visible && (tableMode==='fit'||tableMode==='original') &&
    <div className="table-sizing" role="group" aria-label={t('wideTables')}>
      <span>{t('wideTables')}</span>
      {['fit','original'].map(mode=><button key={mode} type="button" aria-pressed={tableMode===mode}
        onClick={()=>bodyLayout('body_tables',{session,nid,mode})}>
        {t(mode==='fit'?'fitTables':'originalTables')}
      </button>)}
    </div>}
  <div className="native-body-slot" ref={slot}>
    {phase!=='shown' && phase!=='partial' && phase!=='simplified' && <div className="native-body-fallback">
      {phase==='unavailable' && text ? <PlainBody text={text} terms={terms}/> :
        <span role="status">{t(phase==='loading'?'viewer_loading':'viewer_unavailable')}</span>}
    </div>}
  </div>
  {visible && gallery?.nid===nid && gallery.session===session &&
    <ImageGallery key={gallery.id} {...{gallery,t}} close={()=>setGallery(null)}/>}
  </>;
}
