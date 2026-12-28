import {folderTree} from './folderView.mjs';
import {isItemExportFailure,mailSaveResult} from './mailSave.mjs';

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
  const total=rows.reduce((n,r)=>n+r.count,0),notes=new Set();
  let saved=0,batch,code,stopped=false,skipped=0,failureReport;
  const call=(op,fields)=>request(op,{session,...fields});
  const check=()=>{if(canceled())throw Error('canceled');};
  try {
    const grant=await call('folder_batch_begin',{count:total,format});
    if(grant.status==='dismissed')return null;
    batch=grant.id;
    for(const f of rows) {
      check();
      await call('batch_directory',{batch,depth:f.depth,nid:f.nid,name:f.name||'Folder'});
      if(f.state && f.state!=='ok')code??='browse.folder_incomplete';
      for(let offset=0;offset<f.count;) {
        check();
        const count=Math.min(64,f.count-offset);
        const {data}=await call('page',{nid:f.nid,offset,count,view:{filter:'all',by:'date',descending:true}});
        if(data.total!==f.count || data.offset!==offset || data.items?.length!==count)throw Error('browse.folder_changed');
        for(const item of data.items) {
          check();
          try {
            const reply=await call('batch_entry',{batch,nid:item.nid,subject:item.subject||''});
            ++saved;
            for(const key of mailSaveResult(reply)?.notices??[])notes.add(key);
          } catch(e) {
            if(!isItemExportFailure(e,format))throw e;
            ++skipped;
            code??=e.message;
          }
          progress(saved,total);
        }
        offset+=count;
      }
    }
  } catch(e){code=e.message;stopped=true;}
  finally{if(batch)try{failureReport=(await call('batch_end',{batch})).data?.failureReport;}catch(e){if(!stopped)code=e.message;stopped=true;}}
  return {key:'batchMailResult',args:[saved,total],code,skipped,failureReport,notices:[...notes],level:stopped||code?'alert':notes.size?'warning':'status'};
}
