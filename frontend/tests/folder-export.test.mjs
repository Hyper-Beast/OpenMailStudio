import test from 'node:test';
import assert from 'node:assert/strict';
import {exportScope,exportFolders} from '../src/folderExport.mjs';
const folders=[{nid:2,parent:1,name:'same',normal:1},{nid:1,parent:0,name:'root',normal:2},
  {nid:3,parent:1,name:'same',normal:1}];
test('recursive opt-in, overlap, hierarchy and complete counts',()=>{
  assert.equal(exportScope([{nid:1,parent:0,normal:25}],[1],false)[0].count,25);
  assert.deepEqual(exportScope(folders,[1],false).map(f=>f.count),[2]);
  assert.deepEqual(exportScope(folders,[2,1],true).map(f=>[f.nid,f.depth,f.count]),[[1,0,2],[2,1,1],[3,1,1]]);
});
test('MSG skips a rejected item, keeps exporting and identifies the failure report; I/O still stops the batch',async()=>{
  for(const kind of ['unsupported','io']){
    const attempted=[];
    const request=async(op,p)=>{
      if(op==='folder_batch_begin')return {id:1,status:'ok'};
      if(op==='page')return {data:{total:3,offset:0,items:[11,12,13].map(nid=>({nid}))}};
      if(op==='batch_entry'){attempted.push(p.nid);if(p.nid===12)throw Object.assign(Error(kind==='io'?'candidate.storage':'candidate.class'),{kind});}
      if(op==='batch_end')return {data:{failureReport:'target/failed.txt'}};
      return {status:'ok'};
    };
    const result=await exportFolders(request,7,[{nid:10,depth:0,count:3,name:'Clients'}],'msg',()=>false,()=>{});
    assert.deepEqual(attempted,kind==='io'?[11,12]:[11,12,13]);assert.equal(result.skipped,kind==='io'?0:1);
    assert.equal(result.failureReport,'target/failed.txt');
  }
});
for(const scenario of ['normal','bad','cancel','disk'])test('folder batch: '+scenario,async()=>{
  const entries=[],dirs=[];let ended=false;
  const request=async(op,f)=>{
    if(op==='folder_batch_begin')return {id:5,status:'ok'};
    if(op==='batch_end')ended=true;
    if(op==='batch_directory')dirs.push([f.nid,f.depth,f.name]);
    if(op==='page')return {data:{total:f.count,offset:0,items:Array.from({length:f.count},(_,i)=>({nid:f.nid*10+i}))}};
    if(op==='batch_entry'){
      entries.push(f.nid);
      if(f.nid===11 && scenario==='bad')throw Error('eml_export.charset');
      if(f.nid===11 && scenario==='disk')throw Object.assign(Error('export.write'),{kind:'io'});
    }
    return {status:'ok'};
  };
  const updates=[];
  const result=await exportFolders(request,1,exportScope(folders,[1,2],true),'eml',()=>scenario==='cancel'&&entries.length>=1,p=>updates.push(p));
  assert.equal(ended,true);
  assert.deepEqual(result.args,[{normal:4,bad:3,cancel:1,disk:1}[scenario],4]);
  if(scenario==='normal')assert.deepEqual(dirs,[[1,0,'root'],[2,1,'same'],[3,1,'same']]);
  if(scenario==='disk'){
    assert.deepEqual(entries,[10,11]);
    assert.equal(result.batchLog.stop.item.nid,11);
    assert.equal(result.skipped,0);
  }
  if(scenario==='bad'){
    assert.deepEqual(result.batchLog.failures.get('eml_export.charset'),[{nid:11,subject:'',folder:'root'}]);
    assert.deepEqual(updates.at(-1),{saved:3,skipped:1,total:4,format:'eml',item:null});
  }
});

test('a failure writing the report does not erase the original skip or warnings',async()=>{
  const request=async(op,p)=>{
    if(op==='folder_batch_begin')return {id:5,status:'ok'};
    if(op==='batch_end')throw Error('export.report_write');
    if(op==='page')return {data:{offset:0,total:2,items:[{nid:1,subject:'A'},{nid:2,subject:'B'}]}};
    if(op==='batch_entry'&&p.nid===1)throw Error('eml_export.header_control');
    return {status:'ok',data:{notices:['eml_export.rtf_body','eml_export.address_missing']}};
  };
  const result=await exportFolders(request,1,exportScope(folders,[1],false),'eml',()=>false,()=>{});
  assert.equal(result.batchLog.reportError,'export.report_write');
  assert.equal(result.batchLog.failures.get('eml_export.header_control')[0].subject,'A');
  assert.equal(result.batchLog.withNotes,1);
  assert.equal(result.batchLog.warnings.get('mailRtfBody')[0].subject,'B');
});
