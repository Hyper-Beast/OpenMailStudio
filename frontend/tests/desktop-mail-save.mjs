// Drive the installed WebView2 shell and its Win32 open/save dialogs. Inputs and
// receipts may contain private mail; always use a fresh local evidence directory.
import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {createReadStream} from 'node:fs';
import {mkdir,open as openFile,readFile,stat,writeFile} from 'node:fs/promises';
import {createServer} from 'node:net';
import {basename,dirname,join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';

const [exe,manifest,out]=process.argv.slice(2).map(x=>resolve(x));
assert.equal(basename(exe),'openmailstudio-workspace.exe');
const spec=JSON.parse(await readFile(manifest,'utf8'));await mkdir(out);
async function sha(path){const h=createHash('sha256');for await(const b of createReadStream(path))h.update(b);return h.digest('hex');}
const log={host:await sha(exe),worker:await sha(join(dirname(exe),'openmailstudio-cli.exe')),runs:[]};
const portLease=createServer();await new Promise(f=>portLease.listen(0,'127.0.0.1',f));const port=portLease.address().port;
await new Promise(f=>portLease.close(f));
const app=spawn(exe,[],{stdio:'ignore',env:{...process.env,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:
  '--remote-debugging-address=127.0.0.1 --remote-debugging-port='+port}});
const done=new Promise(f=>app.once('exit',f)), helper=fileURLToPath(new URL('native-dialog.py',import.meta.url));
const dialog=(...args)=>execFileSync('python',[helper,String(app.pid),...args],{windowsHide:true,timeout:20000});
let browser;
try {
 const endpoint='http://127.0.0.1:'+port;
 await expect.poll(async()=>{try{return(await fetch(endpoint+'/json/version')).ok;}catch{return false;}},{timeout:20000}).toBeTruthy();
 browser=await chromium.connectOverCDP(endpoint);const ctx=browser.contexts()[0],p=ctx.pages()[0]||await ctx.waitForEvent('page');
 await p.waitForURL('**/index.html');await p.locator('.session-state').waitFor();
 const t=translate(await p.locator('html').getAttribute('lang'));
 const trace=()=>{window.saves=[];const w=chrome.webview,send=w.postMessage.bind(w);
   w.postMessage=m=>{if(m.op==='save_mail')window.saves.push({request:m});send(m);};
   w.addEventListener('message',({data:m})=>{let x=window.saves.find(x=>x.request.id===m.id);if(x)x.reply=m;
     if(m.id===0 && m.status==='closed')window.closedReplies=(window.closedReplies||0)+1;});};
 await p.evaluate(trace);
 const open=p.getByRole('button',{name:t('openOst'),exact:true});
 await open.click();dialog('--cancel');await expect(open).toBeEnabled();
 log.pickerCancel=true;
 for(const input of spec){
   const run={kind:input.kind,before:await sha(input.path),outputs:[]};log.runs.push(run);
   if(await open.isVisible()) await open.click();else {await p.locator('.collection button').click();await p.getByRole('menuitem').first().click();}
   const held=input.testWriteLock?await openFile(input.path,'r+'):null;
   try {
     dialog(input.path);
     if(input.error){await expect(p.locator('#open-status')).toHaveText(t(input.error));run.refused=input.error;
       run.after=await sha(input.path);assert.equal(run.after,run.before);continue;}
   } finally {await held?.close();}
   await expect(p.locator('.mailbox-name')).toContainText(basename(input.path),{timeout:90000});
   await expect(p.locator('.mailbox-name small')).toContainText(input.kind.toUpperCase());
   const folders=p.locator('.folder-line button'), pickFolder=name=>folders.filter({has:p.getByText(name,{exact:true})});
   const toggleFolders=async key=>{await p.locator('.collection button').click();await p.getByRole('menuitem',{name:t(key),exact:true}).click();};
   if(input.allEmpty){
     await expect(p.getByRole('button',{name:t('showAllOstFolders'),exact:true})).toBeVisible();
     await expect(folders).toHaveCount(0);
     await p.getByRole('button',{name:t('showAllOstFolders'),exact:true}).click();
     await expect(folders.first()).toBeVisible();run.fullCount=await folders.count();
     await toggleFolders('closeAllOstFoldersView');await expect(folders).toHaveCount(0);
     run.after=await sha(input.path);assert.equal(run.after,run.before);continue;
   }
   await expect(folders.first()).toBeVisible({timeout:20000});
   if(input.empty && input.kind==='pst'){
     await expect(pickFolder(input.empty)).toHaveCount(0);run.compactCount=await folders.count();
     await toggleFolders('showAllOstFolders');await expect(pickFolder(input.empty).first()).toBeVisible();
     run.fullCount=await folders.count();assert.ok(run.fullCount>run.compactCount);
     await pickFolder(input.empty).first().click();await expect(p.locator('.desktop-list [role=option]')).toHaveCount(0);
     await toggleFolders('closeAllOstFoldersView');await expect(pickFolder(input.empty)).toHaveCount(0);
     await expect(folders.filter({has:p.getByText(input.folder,{exact:true})}).first()).toBeVisible();
   }
   if(!await pickFolder(input.folder).count()){await p.locator('.collection button').click();await p.getByRole('menuitem').nth(1).click();}
   if(input.empty && input.kind!=='pst'){await pickFolder(input.empty).first().click();await expect(p.locator('.desktop-list [role=option]')).toHaveCount(0);}
   const box=pickFolder(input.folder).filter({has:p.getByText(String(input.count),{exact:true})}).first();await box.click();
   const list=p.locator('.desktop-list'),reader=p.locator('.reading');
   await expect(p.locator('.desktop-list [role=option]').first()).toHaveAttribute('aria-setsize',String(input.count));
   if(input.count>64){await list.evaluate(el=>el.scrollTop=el.scrollHeight);await expect(list.locator('[aria-posinset="'+input.count+'"]')).toBeVisible({timeout:30000});}
   if(input.cancelReplacement){await p.locator('.collection button').click();await p.getByRole('menuitem').first().click();dialog('--cancel');
     await expect(p.locator('.mailbox-name')).toContainText(basename(input.path));run.replacementCancel=true;}
   for(const item of input.items){
     const row=p.locator('#m-'+item.nid);
     const positions=item.index==null?Array.from({length:Math.ceil(input.count/8)},(_,i)=>i*8):[item.index];
     for(const i of positions){await list.evaluate((el,i)=>el.scrollTop=i*86,i);if(await row.waitFor({timeout:500}).then(()=>true,()=>false))break;}
     await row.click();await expect(reader.locator('h1')).toHaveText(item.subject);
     if(item.body)await expect(reader.locator('.plain-body')).toContainText(item.body);
     if(item.search){const q=p.locator('input[role=combobox]');await q.fill(item.search);await q.press('Enter');await expect(p.locator('.list-search-status').first()).toBeVisible();
       await row.click();await expect(reader.locator('h1')).toHaveText(item.subject);await q.focus();await q.press('Escape');await expect(p.locator('.list-search-status')).toHaveCount(0);}
     let surface=p;
     if(item.detached){
       const opening=ctx.waitForEvent('page');
       await reader.getByRole('button',{name:t('popout')}).click();surface=await opening;
       await surface.waitForURL('**/reader.html');await expect(surface.locator('h1')).toHaveText(item.subject);
       await surface.evaluate(trace);
     }
     for(const fmt of ['eml','msg']){
       const target=join(out,item.key+'.'+fmt);
       const choose=async()=>{
         await surface.getByRole('button',{name:t('saveMail'),exact:true}).click();
         await surface.getByRole('menuitem',{name:fmt.toUpperCase()+' (*.'+fmt+')',exact:true}).click();
       };
       if(item.probeFailures){
         await choose();dialog('--cancel');
         await expect.poll(()=>surface.evaluate(()=>window.saves.at(-1)?.reply?.status)).toBe('dismissed');
       }
       await choose();
       dialog(target);
       await expect.poll(()=>surface.evaluate(()=>window.saves.at(-1)?.reply?.status),{timeout:45000}).toBeTruthy();
       const receipt=await surface.evaluate(()=>window.saves.at(-1));
       assert.equal(receipt.request.nid,item.nid);assert.equal(receipt.request.format,fmt);
       const row={key:item.key,format:fmt,detached:!!item.detached,receipt};run.outputs.push(row);
       await writeFile(join(out,'progress.json'),JSON.stringify(log,null,2));
       if(receipt.reply.status!=='ok'){
         if(item.expectedError?.[fmt]){
           assert.equal(receipt.reply.data.code,item.expectedError[fmt]);
           await assert.rejects(stat(target),{code:'ENOENT'});row.refusalChecked=true;
         }
         continue;
       }
       assert.ok(!item.expectedError?.[fmt]);
       assert.equal(receipt.reply.session,receipt.request.session);assert.equal(receipt.reply.data.format,fmt);
       row.bytes=(await stat(target)).size;assert.equal(row.bytes,receipt.reply.data.bytes);row.sha256=await sha(target);
       if(item.probeFailures){
         await choose();dialog(target);
         await expect.poll(()=>surface.evaluate(()=>window.saves.at(-1)?.reply?.data?.code)).toBe('output.exists');
         assert.equal(await sha(target),row.sha256);
         row.existingPreserved=true;row.cancelDismissed=true;
       }
       if(item.sha?.[fmt])assert.equal(row.sha256,item.sha[fmt]);
     }
     if(item.detached){const closed=surface.waitForEvent('close');await surface.locator('body').press('Escape');await closed;}
   }
   run.after=await sha(input.path);assert.equal(run.after,run.before);
 }
 const priorClose=await p.evaluate(()=>window.closedReplies||0);
 await p.locator('.collection button').click();await p.getByRole('menuitem').last().click();await expect(open).toBeVisible();
 await expect.poll(()=>p.evaluate(()=>window.closedReplies||0)).toBeGreaterThan(priorClose);
 if(spec.at(-1).checkRelease){
   const h=await openFile(spec.at(-1).path,'r+');await h.close();log.closedHandleReleased=true;
 }
 dialog('--exit');await done;
 assert.ok(log.runs.every(r=>r.outputs.every(o=>o.receipt.reply.status==='ok'||o.refusalChecked)),'at least one unexpected save failure');
 await writeFile(join(out,'result.json'),JSON.stringify(log,null,2));
} finally {
 await writeFile(join(out,'progress.json'),JSON.stringify(log,null,2));
 if(app.exitCode===null)app.kill();
 if(browser)await browser.close();
}
