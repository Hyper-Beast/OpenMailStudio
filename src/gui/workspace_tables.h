#pragma once
#include <string_view>

namespace openmailstudio::gui {
// Runs only in the isolated reading surface. Keep the originals on this document,
// never in mail attributes, so a resize starts from the author's layout.
inline constexpr std::string_view workspace_tables_script = R"JS((fit,url)=>{
  if(location.href!==url || !document.body) return;
  const key=Symbol.for('openmailstudio.reader.tables');
  const originals=globalThis[key]??=new Map();
  for(const [el,style] of originals) {
    // Flush Chromium's lazy CSSOM serialization before removing an added attribute.
    if(style===null){el.getAttribute('style');el.removeAttribute('style');}
    else el.setAttribute('style',style);
  }
  originals.clear();
  const remember=el=>{
    if(!originals.has(el))originals.set(el,el.getAttribute('style'));
  };
  // Word can place hanging indents outside the scrollable left edge. Leave
  // ordinary indents, RTL paragraphs and deliberately offscreen text alone.
  const corrections=[];
  // Reply separators often combine 100% width with a left margin. Some
  // signatures also reserve a fixed-width block around much shorter content.
  // Let ordinary blocks use their available width, preserving the indent.
  const root=document.scrollingElement || document.documentElement;
  // Chromium gives every blockquote two 40px gutters. A chain of replies
  // can leave the innermost block with no line width, even without overflow.
  if(fit){
    const quotes=document.getElementsByTagName('blockquote');
    const compressed=new Set();
    for(let i=0;i<Math.min(4096,quotes.length);i++){
      const q=quotes[i];
      if(q.clientWidth>=Math.min(240,root.clientWidth*.55) ||
         !q.parentElement?.closest('blockquote') || q.closest('table,pre'))continue;
      for(let el=q;el && !compressed.has(el);el=el.parentElement?.closest('blockquote')){
        compressed.add(el);
        const s=getComputedStyle(el);
        if(s.display!=='block' || s.position!=='static' || s.float!=='none' ||
           s.writingMode!=='horizontal-tb' || el.style.width)continue;
        if(parseFloat(s.marginInlineStart)>12)corrections.push([el,'margin-inline-start','min(12px,3vw)']);
        if(parseFloat(s.marginInlineEnd)>4)corrections.push([el,'margin-inline-end','min(4px,1vw)']);
      }
    }
  }
  if(root.scrollWidth>root.clientWidth){
    // Wrap only ordinary text that actually crosses the viewport edge. Keep
    // explicit no-wrap text, preformatted content and table sizing intact.
    const run=new Range();
    for(const tag of ['span','font','div','p']){
      const elements=document.getElementsByTagName(tag);
      for(let i=0;i<Math.min(4096,elements.length);i++){
        const el=elements[i];
        if((tag==='span' || tag==='font') ? el.getBoundingClientRect().right+scrollX<=root.clientWidth :
           el.scrollWidth<=el.clientWidth)continue;
        const css=getComputedStyle(el);
        // A full-bleed banner can use negative margins to cancel padding
        // from a different host. Pull in only the gutter outside our pane.
        if(fit && tag==='span' && css.display==='flex' && css.position==='static' &&
           !el.closest('table') && css.direction==='ltr'){
          const box=el.getBoundingClientRect();
          const left=parseFloat(css.marginLeft),right=parseFloat(css.marginRight);
          if(left<0 && right===left && parseFloat(css.paddingLeft)>=-left &&
             parseFloat(css.paddingRight)>=-right && box.left+scrollX<0){
            corrections.push([el,'margin-left','0px'],[el,'margin-right','0px']);
          }
        }
        if(css.whiteSpace!=='normal' || css.overflowWrap!=='normal' ||
           !['inline','block'].includes(css.display) || el.closest('table,pre'))continue;
        for(const node of el.childNodes){
          if(node.nodeType!==Node.TEXT_NODE || !node.data.trim())continue;
          run.selectNodeContents(node);
          if(run.getBoundingClientRect().right+scrollX>root.clientWidth){
            corrections.push([el,'overflow-wrap','break-word']);
            break;
          }
        }
      }
    }
    // Keep literal whitespace and source line breaks in forwarded plain text.
    const pres=document.getElementsByTagName('pre');
    for(let i=0;i<Math.min(4096,pres.length);i++){
      const pre=pres[i];
      if(!pre.clientWidth || pre.scrollWidth<=pre.clientWidth || pre.closest('table'))continue;
      const css=getComputedStyle(pre);
      if(css.whiteSpace==='pre' && css.overflowX==='visible')
        corrections.push([pre,'white-space','pre-wrap'],[pre,'overflow-wrap','anywhere']);
    }
    for(const tag of ['hr','div']){
      const blocks=document.getElementsByTagName(tag);
      for(let i=0;i<Math.min(4096,blocks.length);i++){
        const el=blocks[i],rect=el.getBoundingClientRect();
        if(rect.left+scrollX<0)continue;
        const css=getComputedStyle(el);
        const separator=tag==='hr' && css.display==='inline-block';
        const after=separator ? Math.max(0,parseFloat(css.marginRight)||0) : 0;
        if(rect.right+scrollX+after<=root.clientWidth)continue;
        if((css.display!=='block' && !separator) || css.float!=='none' || css.direction!=='ltr' ||
           !['static','relative'].includes(css.position) || el.closest('table'))continue;
        if(separator)corrections.push([el,'display','block']);
        // Nested quote margins can leave a separator with no usable line.
        if(!rect.width && tag==='div' && parseFloat(css.marginLeft)>0 && el.querySelector('hr'))
          corrections.push([el,'margin-left','0px']);
        else if(rect.width)corrections.push([el,'width','auto']);
      }
    }
  }
  // With height:auto a broken banner in quirks mode becomes a square.
  // Limit only completed, unavailable images with explicit pixel dimensions.
  const images=document.images;
  const floating=new Map();
  for(let i=0;i<Math.min(4096,images.length);i++){
    const img=images[i];
    if(root.scrollWidth>root.clientWidth && img.naturalWidth && !img.closest('table')){
      // The gallery adds a layout-transparent link around an inline picture.
      const parent=img.parentElement;
      const holder=parent?.localName==='a' && parent.style.display==='contents'
        ? parent.parentElement : parent;
      const box=img.getBoundingClientRect(),left=box.left+scrollX;
      // Word positions pictures with margins on absolute spans. Scale all
      // pictures in a paragraph together so their relative positions survive.
      if(holder?.localName==='span' && holder.childElementCount===1 &&
         holder.style.position==='absolute' && !holder.textContent.trim()){
        const rect=holder.getBoundingClientRect(),css=getComputedStyle(holder);
        const offset=parseFloat(css.marginLeft),origin=rect.left+scrollX-offset;
        if(rect.width && offset>=0 && origin>=0 && css.direction==='ltr'){
          const p=holder.closest('p') || holder.parentElement;
          if(!floating.has(p))floating.set(p,{members:[],ratio:1});
          const group=floating.get(p);
          group.members.push(holder);
          group.ratio=Math.min(group.ratio,(root.clientWidth-origin-8)/(offset+rect.width));
        }
      }else if(box.right+scrollX>root.clientWidth && left>0 && left<root.clientWidth-32 &&
               (parseFloat(getComputedStyle(img).textIndent)>0 ||
                (fit && box.width<=root.clientWidth && box.width>root.clientWidth*.8))){
        // max-width:100% does not subtract a first-line indent or inline offset.
        corrections.push([img,'max-width',Math.floor(root.clientWidth-left-8)+'px']);
      }
    }
    if(!img.complete || img.naturalWidth)continue;
    const w=Number(img.getAttribute('width')),h=Number(img.getAttribute('height'));
    if(!(w>h && h>0 && Number.isFinite(w)))continue;
    const limit=Math.ceil(h*Math.min(1,img.clientWidth/w));
    if(limit && img.clientHeight>limit+1)corrections.push([img,'max-height',limit+'px']);
  }
  for(const {members,ratio} of floating.values()){
    if(ratio>0 && ratio<1)for(const el of members)corrections.push([el,'zoom',String(ratio)]);
  }
  const paragraphs=document.getElementsByTagName('p');
  for(let i=0;i<Math.min(4096,paragraphs.length);i++){
    const p=paragraphs[i],css=getComputedStyle(p),indent=parseFloat(css.textIndent);
    // A Word paragraph with a large positive margin can fit the viewport yet
    // only have room for one glyph per line. Return enough of its own margin
    // to the text, without changing the font size or ordinary reply indents.
    const margin=parseFloat(css.marginLeft),em=parseFloat(css.fontSize);
    // Some Word paragraphs simulate a first-line indent with a separate run
    // of nonbreaking spaces. Scale just that spacer, keeping the text intact.
    const spacer=p.firstElementChild;
    if(fit && spacer?.localName==='span' && !spacer.childElementCount &&
       spacer===p.firstChild && spacer.nextSibling && /^\u00a0{16,}$/.test(spacer.textContent) &&
       css.direction==='ltr' && css.whiteSpace==='normal' && css.writingMode==='horizontal-tb' &&
       css.display==='block' && p.clientWidth && !p.closest('table,pre') && p.textContent.trim()){
      const run=getComputedStyle(spacer),size=parseFloat(run.fontSize);
      const width=spacer.getBoundingClientRect().width;
      if(run.display==='inline' && width>p.clientWidth*.6 && size>0)
        corrections.push([spacer,'font-size',size*Math.min(em*2,p.clientWidth*.1)/width+'px']);
    }
    if(fit && margin>4*em && p.clientWidth<20*em && css.direction==='ltr' &&
       css.display==='block' && css.position==='static' && css.float==='none' &&
       css.writingMode==='horizontal-tb' && css.whiteSpace==='normal' && indent>=0 &&
       (!p.style.width || p.style.width==='auto') && !p.closest('table,pre') &&
       p.textContent.trim()){
      const left=p.getBoundingClientRect().left+scrollX;
      const space=Math.min(p.clientWidth+margin,root.clientWidth-left+margin-8);
      const keep=Math.max(0,space-Math.min(20*em,space*.9));
      if(space>0 && keep<margin)
        corrections.push([p,'margin-left',Math.floor(keep)+'px']);
    }
    // Empty paragraphs following an indented Word table can still reserve a
    // nonbreaking space beyond the right edge of a narrow reading pane.
    if(root.scrollWidth>root.clientWidth && css.direction==='ltr' && css.display==='block' &&
       css.position==='static' && parseFloat(css.marginLeft)>0 && !p.clientWidth &&
       p.getBoundingClientRect().left+scrollX>=root.clientWidth && !p.closest('table') &&
       !p.textContent.trim())corrections.push([p,'margin-left','0px']);
    if(!(indent<0 && indent>=-160) || css.direction!=='ltr' || css.display!=='block')continue;
    const left=p.getBoundingClientRect().left+scrollX;
    if(left<0 || left+indent>=0)continue;
    const range=new Range();
    range.selectNodeContents(p);
    const first=range.getClientRects()[0];
    if(first && first.left+scrollX<0)corrections.push([p,'text-indent','0px']);
  }
  // In quirks mode, zero line height can paint wrapped text on top of
  // itself. Only repair visible inline text with coincident line boxes.
  const spans=document.getElementsByTagName('span');
  for(let i=0;i<Math.min(4096,spans.length);i++){
    const el=spans[i];
    // A larger Word heading can inherit a fixed line height from a table
    // paragraph. Only relax it if the heading actually wraps and line boxes
    // collide. Leave single-line labels and intentionally clipped text alone.
    if(el.style.fontSize && el.closest('td,th') && !el.closest('pre')){
      const s=getComputedStyle(el),size=parseFloat(s.fontSize),line=parseFloat(s.lineHeight);
      if(size>=18 && line>0 && line<size*.9 && s.display==='inline' &&
         s.writingMode==='horizontal-tb' && s.visibility==='visible'){
        const box=new Range();
        box.selectNodeContents(el);
        const lines=box.getClientRects();
        for(let k=1;k<lines.length;k++){
          const a=lines[k-1],b=lines[k];
          if(b.top>a.top && b.top<a.bottom-.3*a.height &&
             Math.min(a.right,b.right)>Math.max(a.left,b.left)+2){
            corrections.push([el,'line-height','normal']);
            break;
          }
        }
      }
    }
    if(parseFloat(el.style.lineHeight)!==0)continue;
    const css=getComputedStyle(el);
    if(css.display!=='inline' || css.lineHeight!=='0px' || css.visibility!=='visible' ||
       !parseFloat(css.fontSize) || el.checkVisibility?.({opacityProperty:true})===false)continue;
    const range=new Range();
    for(const node of el.childNodes){
      if(node.nodeType!==Node.TEXT_NODE)continue;
      range.selectNodeContents(node);
      const lines=range.getClientRects();
      for(let j=1;j<lines.length;j++){
        const a=lines[j-1],b=lines[j];
        if(a.top===b.top && Math.min(a.right,b.right)>Math.max(a.left,b.left)+1){
          corrections.push([el,'line-height','normal']);
          break;
        }
      }
    }
  }
  // Some button links have a fixed icon-sized box but contain a full label
  // or nested table. Let the box contain its content instead of painting over
  // the following row. Do not expand clipped or hidden preheaders.
  const links=document.links;
  // The reader forces a single link blue. On colored buttons that can
  // erase the label. Keep the underline and choose a contrasting foreground
  // only when the enclosing solid background is known.
  if(!matchMedia('(forced-colors: active)').matches){
    const luminance=rgb=>{
      const c=rgb.map(v=>v/255).map(v=>v<=.04045?v/12.92:((v+.055)/1.055)**2.4);
      return .2126*c[0]+.7152*c[1]+.0722*c[2];
    };
    const blue=luminance([5,99,193]);
    const nodes=document.querySelectorAll('a[href],a[href] *');
    for(let i=0;i<Math.min(nodes.length,4096);i++){
      const el=nodes[i];
      if(!Array.prototype.some.call(el.childNodes,n=>n.nodeType===3 && n.data.trim()) ||
         getComputedStyle(el).color!=='rgb(5, 99, 193)')continue;
      for(let p=el;p;p=p.parentElement){
        const s=getComputedStyle(p);
        if(s.backgroundImage!=='none')break;
        const bg=s.backgroundColor;
        if(bg==='rgba(0, 0, 0, 0)')continue;
        const rgb=bg.match(/^rgb\((\d+), (\d+), (\d+)\)$/);
        if(rgb){
          const l=luminance(rgb.slice(1).map(Number));
          if((Math.max(l,blue)+.05)/(Math.min(l,blue)+.05)<4.5)
            corrections.push([el,'color',l>.179?'#000':'#fff']);
        }
        break;
      }
    }
  }
  const expanded=new Set();
  for(let i=0;i<Math.min(4096,links.length);i++){
    const a=links[i];
    // overflow-wrap:anywhere allows a table to reserve just one letter for
    // a long link. Give severely squeezed labels a modest minimum measure.
    if(fit && a.closest('td,th') && a.textContent.trim().length>=16 && !a.querySelector('img,table,br')){
      const rect=a.getBoundingClientRect(),css=getComputedStyle(a),em=parseFloat(css.fontSize);
      if(rect.width>0 && rect.width<2*em && rect.height>5*em && css.display==='inline' &&
         css.writingMode==='horizontal-tb' && css.overflowWrap==='anywhere'){
        corrections.push([a,'display','inline-block'],[a,'min-width','min(4em, 18vw)']);
      }
    }
    if(!a.clientHeight || a.scrollHeight<=a.clientHeight+2)continue;
    const css=getComputedStyle(a);
    if(css.overflowY!=='visible' || css.display!=='inline-block' || css.position!=='static')continue;
    corrections.push([a,'height','auto'],[a,'width','auto']);
    expanded.add(a);
  }
  // A layout table inside a button can itself contain links in icon-width
  // cells. Give wrapped labels some space without forcing an unbroken line.
  if(expanded.size)for(let i=0;i<Math.min(4096,links.length);i++){
    const a=links[i];
    if(!expanded.has(a.parentElement?.closest('a[href]')))continue;
    const box=a.getBoundingClientRect(),em=parseFloat(getComputedStyle(a).fontSize);
    if(box.width>0 && box.width<2*em && box.height>4*em)
      corrections.push([a,'display','inline-block'],[a,'min-width','min(4em, 7vw)']);
  }
  const tables=document.getElementsByTagName('table');
  for(let i=0;i<Math.min(4096,tables.length);i++){
    const table=tables[i];
    if(table.getBoundingClientRect().left+scrollX<0 && parseFloat(getComputedStyle(table).marginLeft)<0)
      corrections.push([table,'margin-left','0px']);
  }
  for(const [el,name,value] of corrections){
    remember(el);
    el.style.setProperty(name,value,'important');
  }
  if(!tables.length || tables.length>4096) return false;
  const width=root.clientWidth;
  if(!width || root.scrollWidth<=width) return false;
  const candidates=[];
  // Fixed-layout tables may be smaller than the tables inside their cells.
  // Convert layout pixels to viewport pixels, including any existing zoom.
  const visualWidth=(el,rect)=>el.offsetWidth && el.scrollWidth>el.offsetWidth+1
    ? rect.width*el.scrollWidth/el.offsetWidth : rect.width;
  const edge=Math.min(width,document.body.getBoundingClientRect().right+scrollX);
  for(const table of tables) {
    // An outer table already scales its children, including nested signature tables.
    if(table.parentElement?.closest('table'))continue;
    const rect=table.getBoundingClientRect(),left=rect.left+scrollX;
    const content=visualWidth(table,rect);
    if(!content || (left+content<=width && left>=0))continue;
    // Zoom also scales the table's own margin. Include it in the measured
    // span, even if the unscaled table starts entirely off screen.
    const css=getComputedStyle(table),zoom=parseFloat(css.zoom)||1;
    const margin=Math.max(0,parseFloat(css.marginLeft)||0);
    const indent=Math.min(Math.max(0,left),margin*(table.offsetWidth?rect.width/table.offsetWidth:zoom));
    const available=edge-Math.max(0,left-indent)-2;
    if(available<=0 || available>=content+indent)continue;
    if(!fit)return true;
    // Avoid shrinking the table to preserve a gutter wider than half the pane.
    const gutter=indent>available/2 ? available*.1 : indent;
    candidates.push({table,zoom:zoom*Math.min(1,available/(content+gutter)),width:css.width,
      margin:indent ? margin*gutter/indent : margin});
  }
  for(const {table,zoom,width,margin} of candidates) {
    remember(table);
    // A percentage width would expand again inside the zoomed coordinate system.
    // Pin its resolved size for this pass, including any author-specified indent.
    if(width.endsWith('px'))table.style.setProperty('width',width,'important');
    if(margin)table.style.setProperty('margin-left',margin+'px','important');
    table.style.setProperty('zoom',String(zoom),'important');
    // The reader's viewport cap is in CSS pixels. A zoomed table already
    // fits the viewport, so cap its images at the cell width instead. Applying
    // both limits shrinks a full-width picture twice.
    for(const img of table.getElementsByTagName('img')){
      if(!img.naturalWidth || img.style.getPropertyPriority('max-width'))continue;
      remember(img);
      img.style.setProperty('max-width','100%','important');
    }
  }
  // Intrinsic cell widths can round up at the new font size. Batch all reads
  // before writes to avoid a forced layout for each individual table.
  for(let pass=0;pass<3 && candidates.length && root.scrollWidth>root.clientWidth;pass++) {
    const changes=[];
    for(const {table} of candidates) {
      const rect=table.getBoundingClientRect(),content=visualWidth(table,rect);
      const right=rect.left+scrollX+content;
      if(right<=root.clientWidth || !content)continue;
      const ratio=(content-(right-root.clientWidth)-4)/content;
      if(ratio>0)changes.push([table,Number(table.style.zoom)*ratio]);
    }
    for(const [table,zoom] of changes)table.style.setProperty('zoom',String(zoom),'important');
  }
  return candidates.length>0;
})JS";
} // namespace openmailstudio::gui
