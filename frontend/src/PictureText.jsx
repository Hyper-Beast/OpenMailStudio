import {Fragment,useEffect,useLayoutEffect,useMemo,useRef,useState} from 'react';
import {request} from './desktopBridge.js';

// Recognize only the displayed picture. A prior request may still be finishing
// in the native reader when the user steps through several pictures quickly.
export function usePictureText(gallery,index,ready) {
  const cache=useRef(new Map());
  const [result,setResult]=useState(null);
  useEffect(()=>{
    if(!ready)return;
    const entries=cache.current;
    if(entries.has(index)){setResult(entries.get(index));return;}
    let stopped=false,timer;
    const read=async()=>{
      try {
        const {data}=await request('body_ocr',{session:gallery.session,nid:gallery.nid,gallery:gallery.id,index});
        if(stopped)return;
        const value={index,...(data.boxes?.length?data:{message:'ocrEmpty'})};
        if(entries.size>=4)entries.delete(entries.keys().next().value);
        entries.set(index,value);
        setResult(value);
      } catch(e) {
        if(stopped)return;
        if(e.message==='busy'){timer=setTimeout(read,150);return;}
        setResult({index,message:e.message==='unavailable'?'ocrUnavailable':'ocrFailed'});
      }
    };
    read();
    return ()=>{stopped=true;clearTimeout(timer);};
  },[gallery,index,ready]);
  return ready && result?.index===index ? result : null;
}

export function selectPictureText(layer) {
  const range=document.createRange();
  range.selectNodeContents(layer);
  const selection=window.getSelection();
  selection.removeAllRanges();
  selection.addRange(range);
}

// Range.toString() reads the original separators between words. WebView's
// default copy would introduce extra line breaks between positioned spans.
export function pictureSelection(layer) {
  const selection=window.getSelection();
  if(!layer || !selection.rangeCount || selection.isCollapsed || !layer.contains(selection.anchorNode))return '';
  const range=selection.getRangeAt(0).cloneRange();
  if(!layer.contains(range.startContainer))range.setStart(layer,0);
  if(!layer.contains(range.endContainer))range.setEnd(layer,layer.childNodes.length);
  return range.toString();
}

function words(data) {
  let end=0;
  return data.boxes.map(([start,length,x,y])=>{
    const gap=data.text.slice(end,start);
    end=start+length;
    return <Fragment key={start}>{gap}<span style={{left:x,top:y}}>{data.text.slice(start,end)}</span></Fragment>;
  });
}

export function PictureText({data,layer,width,height}) {
  const runs=useMemo(()=>words(data),[data]);
  useLayoutEffect(()=>{
    const node=layer.current;
    // Measure once at a fixed font size. Fit each transparent run to its
    // Windows word box, then scale the entire layer with the image.
    const spans=Array.from(node.children);
    const widths=spans.map(el=>el.offsetWidth);
    spans.forEach((span,i)=>{
      const [,,,,w,h,rotation=0]=data.boxes[i];
      span.style.transform='rotate('+rotation/1000+'deg) scale('+w/Math.max(1,widths[i])+','+h/32+')';
    });
    const copy=e=>{
      const text=pictureSelection(node);
      if(!text || !e.clipboardData)return;
      e.preventDefault();
      e.clipboardData.setData('text/plain',text);
    };
    document.addEventListener('copy',copy,true);
    return ()=>document.removeEventListener('copy',copy,true);
  },[data,layer]);
  const transform='translate(-50%,-50%) rotate('+Number(data.angle||0)+'deg) scale('+
    width/data.width+','+height/data.height+')';
  return <div className="picture-text" ref={layer} data-engine={data.engine} style={{width:data.width,height:data.height,transform}}>
    {runs}
  </div>;
}
