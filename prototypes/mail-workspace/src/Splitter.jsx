import { useRef } from 'react';
export function Splitter({ value, update, commit, min, max, label }) {
  const drag = useRef(null);
  const clamp = n => Math.max(min, Math.min(n, max));
  return <div role="separator" tabIndex={0} aria-label={label} aria-orientation="vertical"
    aria-valuemin={min} aria-valuemax={max} aria-valuenow={value} className="splitter"
    onPointerDown={e => {
      if(e.button!==0)return;
      drag.current = {x:e.clientX,value,last:value};
      e.currentTarget.setPointerCapture(e.pointerId);
    }}
    onPointerMove={e => {
      const d=drag.current;
      if(!d)return;
      d.last=clamp(Math.round(d.value+e.clientX-d.x));
      update(d.last);
    }}
    onLostPointerCapture={() => {
      const d=drag.current;
      drag.current=null;
      if(d&&d.last!==d.value)commit?.(d.last);
    }}
    onKeyDown={e => { if (!e.altKey && !e.ctrlKey && ['ArrowLeft','ArrowRight'].includes(e.key)) {
      e.preventDefault(); e.stopPropagation();
      const next=clamp(value + (e.key === 'ArrowRight' ? 16 : -16));
      update(next);commit?.(next);
    } }}/>;
}
