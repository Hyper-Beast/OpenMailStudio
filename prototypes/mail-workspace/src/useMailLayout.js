import { useLayoutEffect, useRef, useState } from 'react';

const gap = 6, navMin = 148, listMin = 224, readerMin = 256;
const clamp = (n, min, max) => Math.min(Math.max(n,min),max);

export function useMailLayout() {
  const stage = useRef(null);
  const [width, setWidth] = useState(0), [preferred, setPreferred] = useState(null);
  useLayoutEffect(() => {
    const el = stage.current;
    const sync = () => setWidth(el.clientWidth);
    sync();
    const observer = new ResizeObserver(sync); observer.observe(el);
    return () => observer.disconnect();
  }, []);
  const room = Math.max(navMin + listMin, width - 2*gap - readerMin);
  const nav = clamp(preferred?.nav ?? Math.min(222,Math.round(width*.235)),navMin,room-listMin);
  const list = clamp(preferred?.list ?? Math.min(366,Math.round(width*.39)),listMin,room-nav);
  const navMax = nav + list - listMin, listMax = room - nav;
  function setNav(n) {
    const next = clamp(n,navMin,navMax);
    setPreferred({nav:next,list:nav+list-next});
  }
  function setList(n) { setPreferred({nav,list:clamp(n,listMin,listMax)}); }
  return {stage, nav, list, navMin, listMin, navMax, listMax, setNav, setList,
    style:{'--nav-width':nav+'px','--list-width':list+'px','--split-width':gap+'px'}};
}
