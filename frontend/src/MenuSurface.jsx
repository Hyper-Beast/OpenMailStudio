import {useCallback,useRef} from 'react';
import {MenuPopover as FluentMenuPopover} from '@fluentui/react-components';

// The formatted mail lives in a sibling HWND above the shell. Publish the actual
// portal bounds, including position flips, for as long as the menu is mounted.
export function useOverlayBounds() {
  const cleanup=useRef(null);
  return useCallback(node=>{
    cleanup.current?.();cleanup.current=null;
    if(!node || !window.chrome?.webview)return;
    const changed=()=>window.dispatchEvent(new Event('workspace-menu-change'));
    const size=new ResizeObserver(changed),position=new MutationObserver(changed);
    size.observe(node);position.observe(node,{attributes:true,attributeFilter:['style','class']});
    node.addEventListener('animationend',changed);node.addEventListener('transitionend',changed);
    changed();
    cleanup.current=()=>{
      size.disconnect();position.disconnect();node.removeEventListener('animationend',changed);
      node.removeEventListener('transitionend',changed);changed();
    };
  },[]);
}

export function MenuPopover(props) {
  const observe=useOverlayBounds();
  return <FluentMenuPopover {...props} ref={observe} data-workspace-menu=""/>;
}
