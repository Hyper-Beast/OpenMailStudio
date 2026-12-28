import {useCallback,useLayoutEffect,useMemo,useReducer,useRef} from 'react';
import {MailWindow} from './mailWindow.mjs';
import {clearSelection,request} from './desktopBridge.js';

export function useMailWindow(session,folder,scan,view,list) {
  const queue=useRef(Promise.resolve()), [,redraw]=useReducer(n=>n+1,0);
  const make=useCallback((op,id)=>new MailWindow(id && ((offset,count,live,through,anchor)=>{
    // Coalesce scroll and discard queued requests for views the user has left.
    const job=queue.current.then(async()=>live()?(await request(op,{session,offset,count,view,
      ...(op==='page'?{nid:id}:{token:id,through,anchor})})).data:null);
    queue.current=job.catch(()=>{});return job;
  }),op==='search_page'),[session,view]);
  const token=scan?.token??0;
  // A change in access rights invalidates the folder page cache even for the same NID.
  const folderWindow=useMemo(()=>({model:make('page',folder)}),[make,folder]);
  const resultWindow=useMemo(()=>make('search_page',token),[make,token]);
  const model=scan?resultWindow:folderWindow.model;
  useLayoutEffect(()=>{
    const el=list.current;
    clearSelection(session);
    el.scrollTop=model.scrollOffset(model.top,el.clientHeight);
    const measure=()=>{if(el.clientHeight) model.readScroll(el.scrollTop,el.clientHeight);};
    model.connect(redraw);measure();
    const observer=new ResizeObserver(measure);observer.observe(el);
    return ()=>{observer.disconnect();model.disconnect();};
  },[session,model,list]);
  // Growing search results may change the scale while the user reads a row.
  useLayoutEffect(()=>{const el=list.current;
    if(el?.clientHeight) el.scrollTop=model.scrollOffset(model.top,el.clientHeight);
  },[model,model.total,list]);
  useLayoutEffect(()=>{if(token) resultWindow.reveal(scan.matches);},[resultWindow,token,scan?.matches]);
  return model;
}
