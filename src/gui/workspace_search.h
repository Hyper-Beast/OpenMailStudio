#pragma once
#include <string_view>

namespace openmailstudio::gui {
// Host-owned presentation code only. Mail scripts and bridges stay disabled; CSP is unchanged.
// CSS ranges leave the original DOM, links, selection, layout and copy text intact.
inline constexpr std::string_view workspace_search_script = R"JS((terms,url)=>{
  if(url && location.href!==url) return;
  if(!globalThis.CSS?.highlights || !globalThis.Highlight) return;
  CSS.highlights.delete('openmailstudio-search');
  if(!terms.length || !document.body) return;
  const fold=s=>s.replace(/[A-Z]/g,c=>c.toLowerCase());
  terms=[...new Set(terms.map(fold))].filter(Boolean);
  const ranges=[],cache=new WeakMap();
  function info(el) {
    if(cache.has(el)) return cache.get(el);
    const s=getComputedStyle(el),skip=/^(SCRIPT|STYLE|HEAD|TEMPLATE|NOSCRIPT|IFRAME|OBJECT)$/.test(el.tagName);
    const data={skip:skip || s.display==='none' || Number(s.opacity)===0,
      hidden:s.visibility==='hidden' || s.visibility==='collapse',block:!['inline','contents'].includes(s.display)};
    cache.set(el,data);return data;
  }
  // DOM filter callbacks are blocked when document scripting is disabled, even
  // inside host evaluation. Walk pointers directly, skipping entire hidden trees.
  function next(n) {
    if(!(n.nodeType===1 && info(n).skip) && n.firstChild)return n.firstChild;
    while(n && n!==document.body) {if(n.nextSibling)return n.nextSibling;n=n.parentNode;}
    return null;
  }
  let nodes=[],text='',block=null,visited=0,total=0;
  function flush() {
    const folded=fold(text),spans=[];
    for(const term of terms) {
      let at=folded.indexOf(term);
      // Even if another term filled the highlight budget, its first hit may be later in the text.
      if(at!==-1 && spans.length>=8192){spans.push([at,at+term.length]);continue;}
      for(;at!==-1 && spans.length<8192;at=folded.indexOf(term,at+1))spans.push([at,at+term.length]);
    }
    spans.sort((a,b)=>a[0]-b[0]);const merged=[];
    for(const span of spans) {const prev=merged.at(-1);if(prev && span[0]<=prev[1])prev[1]=Math.max(prev[1],span[1]);else merged.push(span);}
    let a=0,b=0;
    for(const [start,end] of merged) {
      if(ranges.length>=4096) break;
      while(a+1<nodes.length && nodes[a+1].at<=start)++a;
      while(b+1<nodes.length && nodes[b].at+nodes[b].node.length<end)++b;
      const range=new Range();range.setStart(nodes[a].node,start-nodes[a].at);range.setEnd(nodes[b].node,end-nodes[b].at);ranges.push(range);
    }
    nodes=[];text='';
  }
  if(info(document.body).skip) return;
  for(let n=document.body.firstChild;n && visited++<65536 && total<4194304 && ranges.length<4096;n=next(n)) {
    if(n.nodeType===1) {if(!info(n).skip && (n.tagName==='BR' || info(n).block))flush();continue;}
    if(n.nodeType!==3)continue;
    if(!n.length || info(n.parentElement).hidden)continue;
    let parent=n.parentElement,nearest=parent,depth=0;
    while(nearest && !info(nearest).block && depth++<512)nearest=nearest.parentElement;
    if(depth>=512) {flush();continue;}
    if(nearest!==block) {flush();block=nearest;}
    if(total+n.length>4194304)break;
    nodes.push({node:n,at:text.length});text+=n.data;total+=n.length;
  }
  flush();CSS.highlights.set('openmailstudio-search',new Highlight(...ranges));
  // Use the first matching line, not the bounds of its paragraph, table or quoted thread.
  let first;
  for(const range of ranges){
    const line=range.cloneRange();line.setEnd(line.startContainer,line.startOffset+1);
    if(line.getBoundingClientRect().height){first=line;break;}
  }
  if(!first)return;
  const center=()=>{const rect=first.getBoundingClientRect();return rect.top+rect.height/2;};
  for(let el=first.startContainer.parentElement;el && el!==document.documentElement;el=el.parentElement){
    if(el!==document.scrollingElement && el.scrollHeight>el.clientHeight && /^(auto|scroll|overlay)$/.test(getComputedStyle(el).overflowY)){
      el.scrollBy({top:center()-el.getBoundingClientRect().top-el.clientTop-el.clientHeight/2,behavior:'instant'});
    }
  }
  window.scrollBy({top:center()-innerHeight/2,behavior:'instant'});
})JS";
} // namespace openmailstudio::gui
