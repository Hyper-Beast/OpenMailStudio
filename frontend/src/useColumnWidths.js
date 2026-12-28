import {useEffect,useLayoutEffect,useState} from 'react';
import {request} from './desktopBridge.js';

export function useListWidth(list,hidden=false){
  const [width,measure]=useState(0);
  useLayoutEffect(()=>{
    const el=list.current;
    if(hidden||!el)return;
    const sync=()=>measure(el.clientWidth);
    sync();
    const observer=new ResizeObserver(sync);
    observer.observe(el);
    return ()=>observer.disconnect();
  },[hidden,list]);
  return width;
}

// Keep the responsive defaults until a user resizes a column. Save on release,
// not on every pointer move. A late read must never replace an ongoing drag.
export function useColumnWidths(view,keys,minimum,defaults,onError){
  const [layouts,set]=useState({});
  useEffect(()=>{
    let live=true;
    request('column_layout',{view}).then(({data})=>{
      if(!live||!keys.every(k=>Number.isInteger(data?.[k])))return;
      const sizes=keys.map((k,i)=>Math.min(8192,Math.max(minimum[i],data[k])));
      set(prev=>prev[view]?prev:{...prev,[view]:sizes});
    }).catch(()=>{});
    return ()=>{live=false;};
  },[view,keys,minimum]);
  const sizes=layouts[view]||defaults;
  const resize=(i,value)=>sizes.map((w,j)=>i===j?value:w);
  function grip(i){
    return {value:sizes[i],min:minimum[i],max:8192,
      update:value=>set(prev=>({...prev,[view]:resize(i,value)})),
      commit:value=>{
        const next=resize(i,value);
        const widths=Object.fromEntries(keys.map((k,j)=>[k,next[j]]));
        request('column_layout',{view,widths}).catch(onError);
      }};
  }
  return {sizes,grip,custom:!!layouts[view]};
}
