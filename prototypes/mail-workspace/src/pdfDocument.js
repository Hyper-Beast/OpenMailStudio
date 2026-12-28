import {parse} from 'parse5';
import {displaySubject,mailTimestamp} from './mailDisplay.mjs';
import {addressLabel,recipientGroups} from './recipientDisplay.mjs';

const MiB=1024*1024;
export const printBudget=()=>({bytes:0,nodes:0,pixels:0});
function charge(b,key,n,max) {
  if(!Number.isSafeInteger(n)||n<0||b[key]+n>max)throw Error('pdf.limit');
  b[key]+=n;
}
function el(tag,text) {
  const node=document.createElement(tag);if(text!=null)node.textContent=text;return node;
}
async function resource(call,url,b) {
  let bytes,mime,offset=0;
  for(;;) {
    const d=await call('chunk',{url,offset});
    if(d.url!==url || d.offset!==offset || !Number.isSafeInteger(d.total) || d.total<0 || d.total>16*MiB ||
       typeof d.hex!=='string' || d.hex.length%2 || !/^[a-f0-9]*$/.test(d.hex))throw Error('pdf.resource');
    if(!bytes){charge(b,'bytes',d.total,64*MiB);bytes=new Uint8Array(d.total);mime=d.mime;}
    if(bytes.length!==d.total || mime!==d.mime || offset+d.hex.length/2>bytes.length)throw Error('pdf.resource');
    for(let i=0;i<d.hex.length;i+=2)bytes[offset++]=parseInt(d.hex.slice(i,i+2),16);
    if(!d.more){if(offset!==bytes.length)throw Error('pdf.resource');return {bytes,mime,pixels:d.pixels};}
    if(!d.hex.length)throw Error('pdf.resource');
  }
}
function imageData(bytes,mime) {
  let raw='';for(let i=0;i<bytes.length;i+=8192)raw+=String.fromCharCode(...bytes.subarray(i,i+8192));
  return 'data:'+mime+';base64,'+btoa(raw);
}
const safeTags=new Set('p div span br b strong i em u s sub sup blockquote pre code ul ol li dl dt dd hr table thead tbody tfoot tr td th caption h1 h2 h3 h4 h5 h6'.split(' '));
const omit=new Set('head script style template link meta iframe frame object embed svg math canvas noscript input button select textarea'.split(' '));
// Mail editors often leave <p>&nbsp;</p> or <div><br></div> after the signature.
// Follow only the trailing edge; keep spacing inside the mail and visual content such as tables and images.
const tailWrappers=new Set('P DIV SPAN B STRONG I EM U S SUB SUP BLOCKQUOTE PRE CODE'.split(' '));
function trimPrintTail(parent) {
  while(parent.lastChild) {
    const last=parent.lastChild;
    if(last.nodeType===Node.TEXT_NODE) {
      const text=last.data.trimEnd();
      if(text){if(text.length!==last.length)last.data=text;return;}
    } else if(tailWrappers.has(last.nodeName)) {
      trimPrintTail(last);
      if(last.hasChildNodes())return;
    } else if(last.nodeName!=='BR')return;
    last.remove();
  }
}
const styles={
  'text-align':/^(left|center|right|justify|start|end)$/i,
  'font-weight':/^(bold|normal|[1-9]00)$/i,'font-style':/^(italic|normal)$/i,
  'text-decoration':/^(underline|line-through)$/i,'white-space':/^(pre-wrap|pre-line)$/i,
  color:/^(#[\da-f]{3,8}|[a-z]{1,20}|rgb\([\d ,.%]+\))$/i,
};
// Mail backgrounds are omitted from the print document. Keep opaque colors
// with enough contrast on white paper, otherwise inherit the print ink.
function paperColor(ctx,value) {
  if(!ctx)return '';
  ctx.fillStyle='transparent';
  ctx.fillStyle=value;
  const hex=ctx.fillStyle;
  if(!/^#[0-9a-f]{6}$/i.test(hex))return '';
  const [r,g,b]=hex.slice(1).match(/../g).map(v=>parseInt(v,16)/255)
    .map(v=>v<=.04045?v/12.92:((v+.055)/1.055)**2.4);
  return .2126*r+.7152*g+.0722*b<=.183?hex:'';
}
// Parse into plain data. No raw mail HTML, CSS, remote URL or event handler enters the live DOM.
async function formatted(doc,call,b,notes) {
  const packet=await resource(call,doc.url,b);
  if(packet.mime!=='text/html'||packet.bytes.length!==doc.bytes)throw Error('pdf.body');
  const html=new TextDecoder('utf-8',{fatal:true}).decode(packet.bytes);
  let tags=0;for(let i=0;i<html.length;i++)if(html[i]==='<'&&++tags>80000)throw Error('pdf.limit');
  const tree=parse(html),body=el('div'),images=new Map();
  let colors;
  function place(node,parent,depth) {
    if(depth>128)throw Error('pdf.limit');
    charge(b,'nodes',1,160000);
    if(node.nodeName==='#text'){parent.append(document.createTextNode(node.value));return;}
    const tag=node.tagName;
    if(omit.has(tag)||node.namespaceURI&&node.namespaceURI!=='http://www.w3.org/1999/xhtml')return;
    const attrs=Object.fromEntries((node.attrs||[]).map(a=>[a.name,a.value]));
    if(Object.hasOwn(attrs,'hidden') ||
       /(?:^|;)\s*(?:display\s*:\s*none|visibility\s*:\s*hidden|mso-hide\s*:\s*all)\s*(?:!important\s*)?(?:;|$)/i.test(attrs.style||''))return;
    if(tag==='img') {
      const img=el('img');img.alt=attrs.alt||'';parent.append(img);
      const prefix='https://mail.invalid/'+doc.token+'/image/';
      if((attrs.src||'').startsWith(prefix)&&/^[0-9]+$/.test(attrs.src.slice(prefix.length))) {
        if(!images.has(attrs.src))images.set(attrs.src,[]);
        images.get(attrs.src).push(img);
      } else if(attrs.src)notes.add('pdfImagesOmitted');
      return;
    }
    if(safeTags.has(tag)){
      const child=el(tag);parent.append(child);parent=child;
      if(tag==='td'||tag==='th')for(const key of ['colspan','rowspan']){
        if(/^[1-9]\d?$/.test(attrs[key]||''))child.setAttribute(key,attrs[key]);
      }
      if(attrs.dir==='rtl'||attrs.dir==='ltr')child.dir=attrs.dir;
      for(const part of (attrs.style||'').split(';')){
        const [key,value]=part.split(':').map(x=>x.trim());
        if(!Object.hasOwn(styles,key)||!value||!styles[key].test(value))continue;
        if(key==='color'){
          colors??=el('canvas').getContext('2d');
          child.style.color=paperColor(colors,value);
        }else child.style.setProperty(key,value);
      }
    }
    for(const entry of node.childNodes||[])place(entry,parent,depth+1);
  }
  place(tree,body,0);
  for(const [url,nodes] of images){
    try {
      const img=await resource(call,url,b);
      if(!/^image\/(png|jpeg|gif|bmp)$/i.test(img.mime)||!img.pixels)throw Error('pdf.image');
      charge(b,'pixels',img.pixels,64000000);
      const src=imageData(img.bytes,img.mime);
      for(const node of nodes)node.src=src;
      await nodes[0].decode();
    } catch(e) {
      if(/stale|source_changed|canceled|worker_failed|pdf\.limit/.test(e.message))throw e;
      nodes.forEach(n=>n.removeAttribute('src'));notes.add('pdfImagesOmitted');
    }
  }
  trimPrintTail(body);
  return body;
}

export async function printMessage(call,nid,lang,t,b) {
  const item=await call('item',{nid});
  if(item.nid!==nid || item.item_kind || ['corrupt','missing','unsupported'].includes(item.state) ||
     ['encrypted','protected'].includes(item.security))throw Error('pdf.body');
  const sheet=el('article');sheet.className='pdf-message';
  const sender=addressLabel(item.sender,item.sender_address);
  charge(b,'nodes',16+item.attachments.length,160000);
  charge(b,'bytes',2*(item.subject.length+sender.length+item.recipients.length+item.cc.length+
    item.attachments.reduce((n,f)=>n+(f.pdf_name||f.name).length,0)),64*MiB);
  const subject=displaySubject(item.subject)||t('viewer_no_subject');
  sheet.append(el('h1',subject));
  const meta=el('dl'),notes=new Set();
  function field(key,value){if(value)meta.append(el('dt',t(key)),el('dd',value));}
  field('viewer_sender',sender);
  if(item.date){const ms=Math.trunc(item.date/10000)-11644473600000;if(Math.abs(ms)<=8.64e15)field('viewer_date',mailTimestamp(ms,lang));}
  const rows=[];
  let total;
  do {
    const r=await call('recipients',{offset:rows.length});
    if(r.nid!==nid || r.offset!==rows.length || !Array.isArray(r.rows) ||
        !Number.isSafeInteger(r.total) || r.total>100000 || rows.length+r.rows.length>r.total ||
        (total!==undefined && total!==r.total) ||
        (!r.rows.length && r.total>rows.length))throw Error('pdf.recipients');
    if(r.partial)notes.add('recipientPartial');
    charge(b,'bytes',r.rows.reduce((n,p)=>n+2*(p.name.length+p.address.length),0),64*MiB);
    total=r.total;
    rows.push(...r.rows);
  }while(rows.length<total);
  const groups=recipientGroups(rows,true);
  field('viewer_to',groups.to.join('; ')||item.recipients);
  field('viewer_cc',groups.cc.join('; ')||item.cc);
  field('bcc',groups.bcc.join('; '));field('otherRecipients',groups.other.join('; '));
  sheet.append(meta);
  const files=item.attachments.filter(f=>!f.hidden);
  if(files.length){
    const attachments=el('section'),list=el('ul');
    attachments.className='pdf-attachments';
    for(const f of files){
      const name=f.pdf_name||f.name||t('viewer_attachment');
      if(!f.pdf_name)notes.add('pdfNamesOnly');
      const row=el('li');
      if(f.pdf_name){
        // WebView2 supplies the final page rectangle. The host replaces this marker
        // with a FileAttachment annotation before publishing the PDF.
        const link=el('a',name);
        link.href='https://mail.invalid/pdf-attachment/'+f.pdf_index;
        row.append(link);
      }else row.textContent=t('pdfNameOnly',name);
      list.append(row);
    }
    attachments.append(el('h2',t('viewer_attachment')),list);
    sheet.append(attachments);
  }
  if(item.truncated)notes.add('headingPartial');
  if(item.security==='unverified')notes.add('fileUnverified');
  if(item.locale_encoding)notes.add('fileLocaleEncoding');
  if(!item.html_available && !item.rtf_available && ['plain','empty'].includes(item.body_state)){
    charge(b,'bytes',2*item.body.length,64*MiB);sheet.append(el('pre',item.body.trimEnd()));
  }else{
    const doc=await call('render');
    try{
      if(doc.nid!==nid||doc.kind!=='html')throw Error('pdf.body');
      sheet.append(await formatted(doc,call,b,notes));
      if(doc.external_images)notes.add('pdfImagesOmitted');
      if(doc.simplified)notes.add('viewer_simplified');
      if(doc.html_encoding_fallback)notes.add('htmlEncodingFallback');
    }catch(error){await call('render_close').catch(()=>{});throw error;}
    await call('render_close');
  }
  if(item.attachments_state!=='ok')notes.add('viewer_metadata_unavailable');
  for(const key of notes){const n=el('p',t(key));n.className='pdf-note';sheet.append(n);}
  return {sheet,notes};
}
