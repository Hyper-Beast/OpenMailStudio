// Check the embedded desktop assets and the files written through the native Save As dialog.
// Arguments: [--host-save | --interactive] workspace.exe fixture-builder.exe evidence-directory [frozen.ost local-reference.json]
// --host-save tests the native save request/dialog/writer independently of the Win32 popup.
// --interactive lets a desktop operator click each card, choose Save As and enter
// the path in ready-N.json. The same menu, identity and disk assertions still run.
// Optional local reference: {nid,index,folderName,files:[name,...],digests:[sha256,...],
// cards?:[{attachment,sha256},...]}. Only supply cards when their source identity/order is known.
// The reference, saved payloads and their file hashes stay in the local evidence directory.
import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdir,readFile,writeFile,access} from 'node:fs/promises';
import {createServer} from 'node:net';
import {basename,dirname,join,resolve} from 'node:path';
import {setTimeout as sleep} from 'node:timers/promises';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';
import {verifySavedAttachments} from './attachment-receipts.mjs';

const args=process.argv.slice(2),hostSave=args[0]==='--host-save',interactive=args[0]==='--interactive';
if(hostSave||interactive)args.shift();
const [exe,builder,out,input,reference]=args.map(x=>resolve(x));
assert.equal(basename(exe).toLowerCase(),'ost2pst-workspace.exe');
assert.equal(Boolean(input),Boolean(reference));
await mkdir(out); // Never overwrite captures or attachments from an earlier attempt.
const hash=b=>createHash('sha256').update(b).digest('hex');
const source=input || join(out,'fixture.ost');
if(!input) execFileSync(builder,[source,'--render'],{windowsHide:true});
const sample=reference?JSON.parse(await readFile(reference,'utf8')):{
  nid:((65537+45)*32)+4,files:['synthetic.bin','synthetic.bin'],
  digests:[hash(Buffer.from([1,2,3])),hash(Buffer.from([4,5,6]))],
  // browse_fixture.h appends the copy (04 05 06) first. The fixture writer
  // allocates attachment subnodes at local indices 1 and 2, type 5.
  cards:[{attachment:37,sha256:hash(Buffer.from([4,5,6]))},
         {attachment:69,sha256:hash(Buffer.from([1,2,3]))}],
};
const portLease=createServer();
await new Promise(done=>portLease.listen(0,'127.0.0.1',done));
const port=portLease.address().port;
await new Promise(done=>portLease.close(done));
const app=spawn(exe,[source],{stdio:'ignore',windowsHide:false,env:{...process.env,
  WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-port='+port+' --remote-debugging-address=127.0.0.1'}});
const closed=new Promise(done=>app.once('exit',done));
const helper=name=>fileURLToPath(new URL(name,import.meta.url));
let browser;
try {
  const endpoint='http://127.0.0.1:'+port;
  await expect.poll(async()=>{try{return (await fetch(endpoint+'/json/version')).ok;}catch{return false;}},{timeout:20000}).toBe(true);
  browser=await chromium.connectOverCDP(endpoint);
  const ctx=browser.contexts()[0],page=ctx.pages()[0]||await ctx.waitForEvent('page');
  await page.waitForURL('https://workspace.ost2pst.invalid/open.html');
  await expect(page.locator('.collection')).toContainText(basename(source),{timeout:90000});
  const t=translate(await page.locator('html').getAttribute('lang'));
  const folders=page.locator('.folder-line button');
  const folder=input?folders.filter({has:page.getByText(sample.folderName,{exact:true})}).first():
    folders.filter({hasText:'Synthetic folder'}).filter({hasText:'70'});
  if(input && !await folder.count()){
    await page.locator('.collection button').click();await page.getByRole('menuitem').nth(1).click();
  }
  await folder.click();
  const list=page.locator('.desktop-list'),row=page.locator('#m-'+sample.nid);
  const indexes=Number.isInteger(sample.index)?[sample.index]:Array.from({length:8},(_,i)=>i*10);
  await expect(list.locator('.row-space')).toBeVisible();
  if(input)await expect.poll(()=>list.locator('.row-space').evaluate(el=>parseFloat(el.style.height)),{timeout:30000}).toBeGreaterThan(sample.index*86);
  for (const index of indexes) {
    await list.evaluate((el,i)=>el.scrollTop=i*86,index);
    if (await row.isVisible() || await row.waitFor({timeout:1200}).then(()=>true,()=>false)) break;
  }
  await row.click();
  const reader=page.locator('.reading');
  await expect(reader.locator('.file-label > span')).toHaveText(sample.files);
  const opening=ctx.waitForEvent('page');
  await reader.getByRole('button',{name:t('popout')}).click();
  const child=await opening;
  await child.waitForURL('https://workspace.ost2pst.invalid/reader.html');
  await expect(child.locator('.desktop-list,.navigation')).toHaveCount(0);
  await expect(child.locator('.file-label > span')).toHaveText(sample.files);
  await child.evaluate(hostSave=>{
    window.saveTrace=[];
    const wire=window.chrome.webview,send=wire.postMessage.bind(wire);
    wire.postMessage=m=>{
      if(m.op==='attachment_menu')
        window.saveTrace.push({op:m.op,id:m.id,session:m.session,nid:m.nid,attachment:m.attachment});
      if(hostSave && m.op==='attachment_menu'){
        const {id,session,nid,attachment}=m;
        m={id,session,nid,attachment,op:'save_attachment'};
      }
      if(m.op==='save_attachment'){
        window.saveRequest=m.id;
        window.saveTrace.push({op:m.op,id:m.id,session:m.session,nid:m.nid,attachment:m.attachment});
      }
      return send(m);
    };
    window.chrome.webview.addEventListener('message',({data:m})=>{
      if(m?.id>0)window.saveTrace.push({id:m.id,status:m.status,
        action:['save_attachment','save_all'].includes(m.data?.action)?m.data.action:undefined});
    });
  },hostSave);
  const files=[];
  for (let i=0;i<sample.files.length;++i) {
    const target=join(out,'saved-'+i+'.bin');
    await child.evaluate(()=>{window.saveTrace.length=0;window.saveRequest=null;});
    try {
      if(interactive){
        const ready={pid:app.pid,card:i+1,label:sample.files[i],menu:t('attachmentSaveAs'),target};
        await writeFile(join(out,'ready-'+i+'.json'),JSON.stringify(ready),{flag:'wx'});
        await expect.poll(()=>child.evaluate(()=>window.saveRequest),{timeout:600000}).not.toBeNull();
        await expect.poll(()=>access(target).then(()=>true,()=>false),{timeout:600000}).toBe(true);
      } else {
        await child.locator('.file-more').nth(i).click();
        execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',
          helper('reader-save-dialog.ps1'),String(app.pid),t('attachmentSaveAs'),target,sample.files[i],...(hostSave?['-DialogOnly']:[])],
          {windowsHide:true,timeout:25000});
      }
      if(!hostSave)await expect.poll(()=>child.evaluate(()=>window.saveTrace.filter(m=>
        m.status==='ok' && m.action==='save_attachment').length)).toBe(1);
      await expect.poll(()=>child.evaluate(()=>window.saveTrace.filter(m=>
        m.status==='ok' && m.id===window.saveRequest).length)).toBe(1);
    } finally {
      await writeFile(target+'.trace.json',JSON.stringify(await child.evaluate(()=>window.saveTrace)));
    }
    await expect.poll(()=>access(target).then(()=>true,()=>false),{timeout:6000}).toBe(true);
    await expect(child.locator('.letter-files')).toHaveAttribute('aria-busy','false');
    const bytes=await readFile(target);
    const trace=await child.evaluate(()=>window.saveTrace);
    const menus=trace.filter(m=>m.op==='attachment_menu'),saves=trace.filter(m=>m.op==='save_attachment');
    assert.equal(menus.length,1);assert.equal(saves.length,1);
    const [menu]=menus,[save]=saves,{attachment}=save;
    assert.equal(menu.nid,sample.nid);
    assert.deepEqual([save.session,save.nid,attachment],[menu.session,menu.nid,menu.attachment]);
    if(!hostSave){
      assert.ok(save.id>menu.id);
      assert.ok(trace.some(m=>m.id===menu.id && m.action==='save_attachment' && m.status==='ok'));
    }
    files.push({attachment,target:basename(target),bytes:bytes.length,sha256:hash(bytes)});
  }
  verifySavedAttachments(sample,files);
  if(!input)assert.deepEqual((await Promise.all(files.map(f=>readFile(join(out,f.target))))).map(b=>b.toString('hex')).sort(),['010203','040506']);
  const retiring=child.waitForEvent('close');await child.locator('body').press('Escape');await retiring;
  execFileSync('python',[helper('native-dialog.py'),String(app.pid),'--exit'],{windowsHide:true});
  await expect.poll(()=>app.exitCode,{timeout:12000}).toBe(0);
  await writeFile(join(out,'result.json'),JSON.stringify({kind:input?'frozen':'generated',
    route:hostSave?'native-save-request':'native-popup',saved:files.length,distinctNames:new Set(sample.files).size,
    ...(interactive?{menuInput:'interactive'}:{}),
    hashesMatch:true,cardBindingsChecked:sample.cards!==undefined,files,
    workspace:hash(await readFile(exe)),worker:hash(await readFile(join(dirname(exe),'ost2pst.exe')))},null,2));
} finally {
  if(app.exitCode===null){app.kill();await Promise.race([closed,sleep(2000)]);}
  if(browser)await browser.close();
}
