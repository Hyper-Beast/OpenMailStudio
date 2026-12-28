import {useLayoutEffect,useRef} from 'react';
import {request} from './desktopBridge.js';

const batch=100,limit=8*1024*1024;

// Native pages are limited by bytes as well as row count. Assemble only enough
// consecutive rows to cover the viewport, all from the same index revision.
export async function readWorkspaceWindow(data,offset,through,current){
  const {job,revision,matches}=data;
  const rows=offset===data.offset?[...data.rows]:[];
  let snapshot=data;
  while(offset+rows.length<through){
    const start=offset+rows.length;
    for(let attempt=0;;attempt++){
      if(!current())return;
      try{
        snapshot=(await request('workspace',{action:'page',job,revision,offset:start})).data;
        break;
      }catch(e){
        if(e.message!=='busy'||attempt>=2)throw e;
        await new Promise(resolve=>setTimeout(resolve,60*2**attempt));
      }
    }
    if(!current())return;
    if(snapshot.job!==job||snapshot.revision!==revision||snapshot.matches!==matches||
      snapshot.offset!==start||!snapshot.rows.length)throw new Error('workspace.page');
    rows.push(...snapshot.rows);
  }
  return {...snapshot,offset,rows:rows.slice(0,Math.max(batch,through-offset))};
}

// One overlapping result window. The native index owns the rest, including selections.
export function useWorkspaceScroll(data,active,locked,load){
  const list=useRef(null),loading=useRef(null),failed=useRef(null);
  const {matches,offset,rows,attachments,busy}=data;
  const row=attachments?88:64;
  const height=Math.min(limit,matches*row);
  useLayoutEffect(()=>{
    const el=list.current;
    if(!el||!active||!matches)return;
    function measure(){
      const visible=el.clientHeight-(el.querySelector('thead')?.offsetHeight||0);
      if(visible<=0)return;
      // Compress the scroll track for very large mailboxes, never the rows.
      const top=el.scrollTop*Math.max(1,(matches*row-visible)/(limit-visible));
      const before=Math.max(0,Math.min(height-rows.length*row,offset*row-top+el.scrollTop));
      el.style.setProperty('--before',before+'px');
      el.style.setProperty('--after',Math.max(0,height-before-rows.length*row)+'px');
      if(locked||loading.current===data||rows.length===matches)return;
      const start=Math.max(0,Math.floor(top/row)),end=Math.min(matches,Math.ceil((top+visible)/row));
      const capacity=Math.max(end-start,rows.length);
      const buffer=Math.max(0,Math.min(16,Math.floor((capacity-(end-start))/4)));
      const covered=start>=offset&&end<=offset+rows.length;
      const buffered=(!offset||start>=offset+buffer)&&(offset+rows.length===matches||end<=offset+rows.length-buffer);
      if(covered&&(rows.length<batch||buffered))return;
      const next=Math.max(0,Math.min(matches-capacity,start-2*buffer));
      if((next===offset&&(busy||covered))||failed.current===data)return;
      loading.current=data;
      load(next,end).then(ok=>{if(ok===false)failed.current=data;}).finally(()=>{
        if(loading.current===data)loading.current=null;
      });
    }
    function scroll(){failed.current=null;measure();}
    measure();
    const observer=new ResizeObserver(measure);
    observer.observe(el);
    el.addEventListener('scroll',scroll,{passive:true});
    return ()=>{observer.disconnect();el.removeEventListener('scroll',scroll);};
  },[active,locked,load,data,height,matches,offset,row,rows.length,busy]);
  return {ref:list,style:{'--row':row+'px'}};
}
