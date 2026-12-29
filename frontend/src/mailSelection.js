import {useMemo,useReducer} from 'react';
import {BATCH} from './mailWindow.mjs';

// Retain identities, not viewport indexes: search results can reorder and pages are evicted.
export function useMailSelection(model,onError) {
  const [,refresh]=useReducer(n=>n+1,0);
  const group=useMemo(()=>({model,ids:null,anchor:null,revision:0,busy:false}),[model]);
  const current=()=>group.ids??new Map(model.selected?[[model.selected.nid,model.selected.subject||'']]:[]);
  function reset() {
    group.revision++;group.ids=null;group.anchor=null;group.busy=false;group.pending=null;refresh();
  }
  async function collect(first,last,next,live,through,total) {
    for(let offset=first-first%BATCH;offset<=last;offset+=BATCH) {
      const page=(model.applied===through && model.pages.get(offset)) ||
        (await model.page(offset,live,through,total))?.items;
      if(!live())return false;
      for(let i=Math.max(first,offset);i<=Math.min(last,offset+BATCH-1);i++) {
        const item=page[i-offset];next.set(item.nid,item.subject||'');
      }
    }
    group.ids=next;return true;
  }
  async function selectAll() {
    const total=model.total,through=model.applied,epoch=model.epoch;
    if(!total || !model.notify)return;
    const revision=++group.revision,live=()=>revision===group.revision && model.epoch===epoch && !!model.notify;
    group.busy=true;refresh();
    try {
      // Keep the open message and scroll position. New search hits belong to a later snapshot.
      return await collect(0,total-1,new Map(),live,through,total);
    } catch(e) {if(live())onError(e);return false;}
    finally {if(live()){group.busy=false;refresh();}}
  }
  async function select(index,{ctrlKey,shiftKey}={}) {
    const row=model.row(index);
    if(!row)return;
    const revision=++group.revision,epoch=model.epoch,through=model.applied,total=model.total;
    const live=()=>revision===group.revision && model.epoch===epoch && !!model.notify;
    const prior=current(), anchor=group.anchor??(model.selected && {...model.selected,through});
    group.busy=false;
    model.choose(index);
    if(!shiftKey || !anchor) {
      const next=ctrlKey?new Map(prior):new Map();
      if(ctrlKey && next.has(row.nid)) next.delete(row.nid); else next.set(row.nid,row.subject||'');
      group.ids=next;group.anchor={index,nid:row.nid,through};refresh();return;
    }
    group.busy=true;group.anchor=anchor;refresh();
    try {
      let from=anchor.index;
      if(through!==null && anchor.through!==through) {
        const data=await model.page(0,live,through,total,anchor.nid);
        if(!data)return;
        from=data.anchor_index;
        if(!Number.isSafeInteger(from)||from<0||from>=total)throw Error('stale_session');
      }
      const first=Math.min(from,index),last=Math.max(from,index),next=ctrlKey?new Map(prior):new Map();
      return await collect(first,last,next,live,through,total);
    } catch(e) {if(live())onError(e);return false;}
    finally {if(live()){group.busy=false;refresh();}}
  }
  function track(task) {
    group.pending=task;
    task.then(()=>{if(group.pending===task)group.pending=null;});
    return task;
  }
  return {current,has:nid=>group.ids?group.ids.has(nid):model.selected?.nid===nid,busy:group.busy,
    settled:()=>group.pending,reset,select:(...args)=>track(select(...args)),selectAll:()=>track(selectAll())};
}
