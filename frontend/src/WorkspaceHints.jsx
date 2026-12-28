import {useEffect,useRef,useState} from 'react';
import {Menu,MenuItem,MenuList,Tooltip} from '@fluentui/react-components';
import {Copy20Regular} from '@fluentui/react-icons';
import {MenuPopover,useOverlayBounds} from './MenuSurface.jsx';
import {onCopyMenu,finishCopy} from './desktopBridge.js';

function CopyCommands(){
  const [menu,show]=useState(null);
  const pending=useRef(null);
  function finish(choice=0){
    if(!pending.current)return;
    finishCopy(pending.current,choice);
    pending.current=null;
    show(null);
  }
  useEffect(()=>{
    const off=onCopyMenu(({x,y,labels,ticket})=>{
      const point=new DOMRect(x/devicePixelRatio,y/devicePixelRatio,0,0);
      pending.current=ticket;
      const layer=document.elementFromPoint(point.x,point.y)?.closest('dialog[open],:popover-open');
      show({ticket,labels,target:{getBoundingClientRect:()=>point},dialog:layer||document.querySelector('dialog:modal')});
    });
    const cancel=()=>finish();
    window.addEventListener('blur',cancel);
    document.addEventListener('close',cancel,true);
    return ()=>{
      off();window.removeEventListener('blur',cancel);
      document.removeEventListener('close',cancel,true);
      if(pending.current)finishCopy(pending.current,0);
    };
  },[]);
  return menu&&<Menu key={menu.ticket} open closeOnScroll persistOnItemClick mountNode={menu.dialog}
    positioning={{target:menu.target,align:'start',strategy:'fixed'}}
    onOpenChange={(_,data)=>{if(!data.open)finish();}}>
    <MenuPopover><MenuList>
      {menu.labels.map((label,i)=><MenuItem key={i} icon={<Copy20Regular/>} onClick={()=>finish(i+1)}>{label}</MenuItem>)}
    </MenuList></MenuPopover>
  </Menu>;
}

// Reuse one Fluent surface per document, including virtualized lists and portals.
// No wrappers around table cells, menu triggers, disabled controls or input refs.
export function WorkspaceHints({doc=document}) {
  return <>{doc===document&&<CopyCommands/>}<Hints doc={doc}/></>;
}

function Hints({doc}) {
  const [hint,setHint]=useState(null);
  const close=useRef(null);
  const observe=useOverlayBounds();
  useEffect(()=>{
    const win=doc.defaultView;
    // Third-party controls such as Fluent Calendar still emit title on their
    // internal navigation buttons. Preserve their hints as the grid changes.
    const migrate=node=>{
      if(node.nodeType!==1)return;
      const take=el=>{
        if(el.title)el.dataset.hint=el.title;
        el.removeAttribute('title');
      };
      if(node.hasAttribute('title'))take(node);
      node.querySelectorAll('[title]').forEach(take);
    };
    const titles=new win.MutationObserver(records=>{
      for(const r of records){
        if(r.type==='attributes'){
          if(r.target.hasAttribute('title'))migrate(r.target);
        }else r.addedNodes.forEach(migrate);
      }
    });
    migrate(doc.body);
    titles.observe(doc.body,{subtree:true,childList:true,attributeFilter:['title']});
    let target,timer;
    const dismiss=()=>{
      if(!target)return;
      win.clearTimeout(timer);
      watch.disconnect();
      target=null;
      setHint(null);
    };
    close.current=dismiss;
    const inactive=el=>!el?.isConnected || !el.getClientRects().length ||
      el.matches('[aria-expanded=true]') || el.closest('[inert],dialog:not([open])');
    const watch=new win.MutationObserver(()=>{
      if(inactive(target))dismiss();
      else if(target.dataset.hint)setHint(old=>old?.target===target&&old.text===target.dataset.hint?
        old:{target,text:target.dataset.hint});
      else dismiss();
    });
    const enter=e=>{
      if(e.pointerType==='touch'||e.buttons)return;
      const next=e.target.closest?.('[data-hint]');
      if(!next?.dataset.hint||next===target)return;
      if(e.type==='focusin'&&!next.matches(':focus-visible'))return;
      dismiss();
      target=next;
      timer=win.setTimeout(()=>{
        timer=null;
        if(inactive(next)||!next.dataset.hint)return dismiss();
        // Watch only the current anchor and its ancestors. A recycled row must
        // never leave the previous message's details on screen.
        for(let el=next;el;el=el.parentElement)
          watch.observe(el,{childList:true,attributeFilter:['data-hint','open','hidden','inert','aria-expanded']});
        setHint({target:next,text:next.dataset.hint});
      },250);
    };
    const leave=e=>{
      if(target?.contains(e.target)&&!(e.relatedTarget instanceof win.Node && target.contains(e.relatedTarget)))dismiss();
    };
    const key=e=>{if(e.key!=='Escape'||timer)dismiss();};
    const events={pointerover:enter,pointerout:leave,focusin:enter,focusout:leave,
      pointerdown:dismiss,scroll:dismiss,keydown:key,visibilitychange:dismiss,close:dismiss};
    for(const [name,fn] of Object.entries(events))doc.addEventListener(name,fn,true);
    win.addEventListener('blur',dismiss);
    return ()=>{
      win.clearTimeout(timer);watch.disconnect();titles.disconnect();
      for(const [name,fn] of Object.entries(events))doc.removeEventListener(name,fn,true);
      win.removeEventListener('blur',dismiss);
    };
  },[doc]);
  if(!hint)return null;
  // Modal dialogs are in the browser's top layer. Their hints belong there too.
  return <Tooltip visible relationship="inaccessible"
    positioning={{target:hint.target,position:'above',strategy:'fixed'}}
    mountNode={hint.target.closest('dialog[open],:popover-open')||undefined}
    onVisibleChange={(_,data)=>{if(!data.visible)close.current?.();}}
    content={{children:hint.text,ref:observe,'data-workspace-menu':'',dir:'auto',
      style:{overflowWrap:'anywhere',maxWidth:'min(24rem, calc(100vw - 16px))',pointerEvents:'none'}}}>
    <span hidden/>
  </Tooltip>;
}
