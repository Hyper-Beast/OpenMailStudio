export function folderTree(folders,showAll=false,kind='ost') {
  let rows=showAll?folders:folders.filter(f=>f.mail_visible!==false);
  if(!showAll && kind==='pst') {
    const byId=new Map(rows.map(f=>[f.nid,f])),keep=new Set();
    for(const f of rows) {
      if(f.normal===0 && (!f.state || f.state==='ok')) continue;
      // Keep the visible path to each populated or unreadable folder. Shared
      // ancestors are visited only once, even if rows arrive out of order.
      for(let p=f;p && !keep.has(p.nid);p=byId.get(p.parent)) keep.add(p.nid);
    }
    rows=rows.filter(f=>keep.has(f.nid));
  }
  const byParent=new Map(),ids=new Set(rows.map(f=>f.nid)),seen=new Set(),output=[];
  for(const f of rows) {
    if(!byParent.has(f.parent)) byParent.set(f.parent,[]);
    byParent.get(f.parent).push(f);
  }
  function visit(root) {
    const stack=[[root,0]];
    while(stack.length) {
      const [f,depth]=stack.pop();if(seen.has(f.nid)) continue;
      seen.add(f.nid);output.push({...f,depth});
      const children=byParent.get(f.nid) || [];
      for(let i=children.length-1;i>=0;i--) stack.push([children[i],depth+1]);
    }
  }
  for(const f of rows) if(!ids.has(f.parent)) visit(f);
  for(const f of rows) if(!seen.has(f.nid)) visit(f);
  return output;
}
export function firstFolder(rows) {return (rows.find(f=>f.inbox) || rows.find(f=>f.normal>0) || rows[0])?.nid || 0;}
