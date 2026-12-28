import {useLayoutEffect,useRef,useState} from 'react';
import {createPortal} from 'react-dom';
import {ChevronLeft20Regular,ChevronRight20Regular,ZoomIn20Regular,ZoomOut20Regular,
  Dismiss20Regular,FullScreenMaximize20Regular,Copy20Regular,Checkmark20Regular} from '@fluentui/react-icons';
import {PictureText,usePictureText,pictureSelection,selectPictureText} from './PictureText.jsx';

const sizes=[.01,.025,.05,.1,.15,.25,.33,.5,.67,.75,.9,1,1.1,1.25,1.5,1.75,2,2.5,3,4,5,6,8];
const modalChange=()=>window.dispatchEvent(new Event('workspace-modal-change'));

export function ImageGallery({gallery,t,close}) {
  const dialog=useRef(),stage=useRef(),image=useRef(),drag=useRef(),anchor=useRef(),layer=useRef();
  const [index,setIndex]=useState(gallery.index),[size,setSize]=useState(null);
  const [failed,setFailed]=useState(false);
  const [zoom,setZoom]=useState(1),[fit,setFit]=useState(false);
  const ocr=usePictureText(gallery,index,!!size);
  const [copied,setCopied]=useState(false),[popup,setPopup]=useState(null);
  const resetCopy=useRef(),popupButton=useRef();
  const width=size?.width*zoom,height=size?.height*zoom;
  useLayoutEffect(()=>{
    const node=dialog.current;
    node.showModal();modalChange();
    const hide=()=>setPopup(null);
    const selection=()=>{if(window.getSelection().isCollapsed)hide();};
    window.addEventListener('resize',hide);
    document.addEventListener('selectionchange',selection);
    return ()=>{
      document.removeEventListener('selectionchange',selection);
      window.removeEventListener('resize',hide);
      clearTimeout(resetCopy.current);
      node.close();modalChange();
    };
  },[]);
  useLayoutEffect(()=>setPopup(null),[zoom,fit]);
  useLayoutEffect(()=>{
    const button=popupButton.current;
    if(!button || !popup)return;
    const inset=button.offsetWidth/2+6;
    button.style.left=Math.max(inset,Math.min(stage.current.clientWidth-inset,popup.left))+'px';
  },[popup]);
  useLayoutEffect(()=>{
    if(!fit||!size)return;
    const box=stage.current;
    const resize=()=>setZoom(Math.min(box.clientWidth/size.width,box.clientHeight/size.height,1));
    const observer=new ResizeObserver(resize);
    observer.observe(box);resize();return ()=>observer.disconnect();
  },[fit,size]);
  useLayoutEffect(()=>{
    if(!size)return;
    const box=stage.current,a=anchor.current;
    if(a){
      const rect=image.current.getBoundingClientRect();
      box.scrollBy(rect.left+a.x*rect.width-a.clientX,rect.top+a.y*rect.height-a.clientY);
      anchor.current=null;
    }else box.scrollTo((box.scrollWidth-box.clientWidth)/2,(box.scrollHeight-box.clientHeight)/2);
  },[zoom,size,fit]);
  function scale(value,e) {
    if(!size || value==null)return;
    if(value!==zoom) {
      const r=image.current.getBoundingClientRect(),b=stage.current.getBoundingClientRect();
      const clientX=e?.clientX??b.left+b.width/2,clientY=e?.clientY??b.top+b.height/2;
      anchor.current={clientX,clientY,x:(clientX-r.left)/r.width,y:(clientY-r.top)/r.height};
    }
    setFit(false);setZoom(value);
  }
  function step(up,e) {scale(up?sizes.find(n=>n>zoom):sizes.findLast(n=>n<zoom),e);}
  function move(delta) {
    const next=index+delta;
    if(next<0 || next>=gallery.count)return;
    window.getSelection().removeAllRanges();
    setPopup(null);setCopied(false);
    anchor.current=null;drag.current=null;
    setFailed(false);setSize(null);setZoom(1);setFit(false);setIndex(next);
  }
  function key(e) {
    e.stopPropagation();
    if((e.ctrlKey||e.metaKey) && e.key.toLowerCase()==='a'){
      if(layer.current)selectPictureText(layer.current);
    }else if(e.key==='ArrowLeft')move(-1);
    else if(e.key==='ArrowRight')move(1);
    else if(e.key==='+'||e.key==='=')step(true);
    else if(e.key==='-')step(false);
    else if(e.key==='0')scale(1);
    else return;
    e.preventDefault();
  }
  function showCopy(e) {
    if(e.button!==0 || drag.current || !pictureSelection(layer.current))return;
    const r=stage.current.getBoundingClientRect();
    const word=e.target.closest('.picture-text span')?.getBoundingClientRect();
    const above=(word?.top??e.clientY)-r.top-44;
    const below=(word?.bottom??e.clientY)-r.top+10;
    setPopup({left:e.clientX-r.left,top:above>=6?above:Math.min(below,stage.current.clientHeight-40)});
  }
  function copyText(all) {
    if(!layer.current)return;
    if(!all && !pictureSelection(layer.current))return;
    if(all)selectPictureText(layer.current);
    const ok=document.execCommand('copy');
    if(ok && all)window.getSelection().removeAllRanges();
    setPopup(null);
    setCopied(ok);
    clearTimeout(resetCopy.current);
    resetCopy.current=setTimeout(()=>setCopied(false),1500);
  }
  const button=(name,icon,action,disabled=false,pressed)=>(
    <button type="button" data-hint={t(name)} aria-label={t(name)} disabled={disabled}
      aria-pressed={pressed} onClick={action}>{icon}</button>);
  return createPortal(<dialog ref={dialog} className="image-gallery" aria-label={t('picturePreview')}
    onCancel={e=>{e.preventDefault();close();}} onKeyDown={key} onClick={e=>{if(e.target===dialog.current)close();}}>
    <div className="picture-bar">
      {button('previousPicture',<ChevronLeft20Regular/>,()=>move(-1),index===0)}
      <span aria-live="polite">{index+1} / {gallery.count}</span>
      {button('nextPicture',<ChevronRight20Regular/>,()=>move(1),index+1===gallery.count)}
      <i/>
      {button('pictureSmaller',<ZoomOut20Regular/>,()=>step(false),!size||zoom<=sizes[0])}
      {button('originalTables',Math.round(zoom*100)+'%',()=>scale(1),!size)}
      {button('pictureLarger',<ZoomIn20Regular/>,()=>step(true),!size||zoom>=sizes.at(-1))}
      {button('fitTables',<FullScreenMaximize20Regular/>,()=>fit?scale(1):setFit(true),!size,fit)}
      <i/>
      {ocr?.text?<button type="button" className="picture-copy" aria-description={t('copyAllOcrHint')} data-hint={t('copyAllOcrHint')}
        onMouseDown={e=>e.preventDefault()} onClick={()=>copyText(true)}>
        {copied?<Checkmark20Regular/>:<Copy20Regular/>} {t('copyAllOcr')}
      </button>:!failed && <span className="picture-status" role="status" data-hint={ocr?.message?t(ocr.message):undefined}>
        {ocr?.message==='ocrEmpty'?'':t(ocr?.message?'recognitionFailed':'recognizingText')}
      </span>}
      {button('close',<Dismiss20Regular/>,close)}
    </div>
    <div className="picture-content">
      <div className="picture-stage" ref={stage}
        onScroll={()=>setPopup(null)} onPointerUp={showCopy}
        onWheel={e=>{if(e.deltaY)step(e.deltaY<0,e);}}
        onDoubleClick={e=>{if(e.target===image.current)fit?scale(1):setFit(true);}}
        onPointerDown={e=>{
          if(e.button!==0 || e.shiftKey)return;
          setPopup(null);
          window.getSelection().removeAllRanges();
          if(e.target!==image.current)return;
          const box=stage.current;box.setPointerCapture(e.pointerId);
          drag.current=[box.scrollLeft+e.clientX,box.scrollTop+e.clientY];
        }}
        onLostPointerCapture={()=>drag.current=null}
        onPointerMove={e=>{if(drag.current)stage.current.scrollTo(drag.current[0]-e.clientX,drag.current[1]-e.clientY);}}>
        {failed?<span role="alert">{t('viewer_unavailable')}</span>:
        <div className="picture-frame" key={index} style={size?{width,height}:{visibility:'hidden'}}>
          <img ref={image} src={'/picture/'+gallery.id+'/'+index} draggable={false} onError={()=>setFailed(true)}
            alt={t('picturePreview')} onLoad={({currentTarget:img})=>setSize({width:img.naturalWidth,height:img.naturalHeight})}/>
          {ocr?.text && <PictureText data={ocr} {...{layer,width,height}}/>}
        </div>}
      </div>
      {popup && ocr?.text && <button ref={popupButton} type="button" className="picture-copy-selection"
        style={popup} onMouseDown={e=>e.preventDefault()} onClick={()=>copyText(false)}>
        <Copy20Regular/>{t('copyOcr')}
      </button>}
    </div>
  </dialog>,document.body);
}
