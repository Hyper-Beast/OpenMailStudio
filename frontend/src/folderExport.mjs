import {folderTree} from './folderView.mjs';
import {runMailBatch} from './batchMail.mjs';
import {mailSaveFailure} from './mailSave.mjs';

// folderTree gives a stable preorder even for unordered input and broken parent cycles.
export function exportScope(folders,roots,recursive) {
  const rows=[],selected=new Set(roots);
  let rootDepth=null;
  for(const f of folderTree(folders,true)) {
    if(rootDepth!==null && f.depth<=rootDepth)rootDepth=null;
    if(rootDepth===null && selected.has(f.nid))rootDepth=f.depth;
    if(rootDepth===null)continue;
    rows.push({...f,depth:f.depth-rootDepth,count:f.normal});
    if(!recursive)rootDepth=null;
  }
  return rows;
}

export async function exportFolders(request,session,rows,format,canceled,progress) {
  const total=rows.reduce((n,r)=>n+r.count,0);
  async function* entries(call,batch,check) {
    const path=[];
    for(const f of rows) {
      check();
      const name=f.name||'Folder';
      path.length=f.depth;path.push(name);
      const folder=path.join(' / ');
      await call('batch_directory',{batch,depth:f.depth,nid:f.nid,name});
      for(let offset=0;offset<f.count;) {
        check();
        const count=Math.min(64,f.count-offset);
        const {data}=await call('page',{nid:f.nid,offset,count,view:{filter:'all',by:'date',descending:true}});
        if(data.total!==f.count || data.offset!==offset || data.items?.length!==count)throw Error('browse.folder_changed');
        for(const item of data.items)yield {nid:item.nid,subject:item.subject||'',folder};
        offset+=count;
      }
    }
  }
  try {
    return await runMailBatch({request,session,total,format,tree:true,entries,canceled,progress,
      incomplete:rows.some(f=>f.state && f.state!=='ok')});
  } catch(e) {return mailSaveFailure(e.message);}
}
