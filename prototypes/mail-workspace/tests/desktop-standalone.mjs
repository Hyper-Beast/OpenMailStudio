// Cold open, replace through the native picker, return to a mailbox, and
// reopen a file over that mailbox. Use controlled local paths, never publish the receipt.
import assert from 'node:assert/strict';
import {spawn,execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {createServer} from 'node:net';
import {createHash} from 'node:crypto';
import {createReadStream} from 'node:fs';
import {mkdir,writeFile} from 'node:fs/promises';
import {resolve,join,dirname} from 'node:path';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';
const [exe,first,second,mailbox,out]=process.argv.slice(2,7).map(x=>resolve(x));
const [subject1,subject2]=process.argv.slice(7);
await mkdir(out);
const sha=async p=>{const h=createHash('sha256');for await(const b of createReadStream(p))h.update(b);return h.digest('hex');};
const files=[first,second,mailbox],receipt={before:await Promise.all(files.map(sha)),host:await sha(exe),worker:await sha(join(dirname(exe),'ost2pst.exe'))};
const lease=createServer();await new Promise(f=>lease.listen(0,'127.0.0.1',f));const port=lease.address().port;await new Promise(f=>lease.close(f));
const app=spawn(exe,[first],{stdio:'ignore',env:{...process.env,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-address=127.0.0.1 --remote-debugging-port='+port}});
const done=new Promise(f=>app.once('exit',f));
const helper=fileURLToPath(new URL('./native-dialog.py',import.meta.url));
const dialog=arg=>execFileSync('python',[helper,String(app.pid),arg],{windowsHide:true});
let browser;
try{
  const url='http://127.0.0.1:'+port;await expect.poll(async()=>{try{return(await fetch(url+'/json/version')).ok;}catch{return false;}},{timeout:30000}).toBeTruthy();
  browser=await chromium.connectOverCDP(url);const ctx=browser.contexts()[0];
  const page=async(path)=>{await expect.poll(()=>ctx.pages().some(p=>p.url().endsWith(path)),{timeout:30000}).toBeTruthy();return ctx.pages().find(p=>p.url().endsWith(path));};
  const main=await page('/open.html');const lang=await main.locator('html').getAttribute('lang'),t=translate(lang);
  const read=async (p,subject)=>{
    await expect(p.locator('h1')).toHaveText(subject,{timeout:30000});
    await expect(p.getByRole('button',{name:t('saveMail'),exact:true})).toHaveCount(0);
    await expect(p.getByRole('button',{name:t('saveMailUnavailable'),exact:true})).toHaveCount(0);
    return await p.locator('.file-more').count();
  };
  let child=await page('/reader.html');receipt.firstAttachments=await read(child,subject1);
  assert.ok(receipt.firstAttachments>=1);
  await child.evaluate(hostSave=>{
    const wire=window.chrome.webview,send=wire.postMessage.bind(wire);window.fileTrace=[];
    wire.postMessage=m=>{window.fileTrace.push([m.op,m.id]);if(hostSave&&m.op==='attachment_menu')
      m={id:m.id,session:m.session,nid:m.nid,attachment:m.attachment,op:'save_attachment'};return send(m);};
    wire.addEventListener('message',({data:m})=>window.fileTrace.push([m.id,m.status,m.data?.code]));
  },process.env.STAGE4_HOST_SAVE==='1');
  receipt.saved=[];
  for(let i=0;i<receipt.firstAttachments;i++){
  const target=join(out,'attachment-'+i+'.bin');
  const name=await child.locator('.file-label > span').nth(i).innerText();
  const menu=child.locator('.file-more').nth(i);
  await child.bringToFront();
  try{
    if(process.env.STAGE4_HOST_SAVE==='1'){await menu.click();dialog(target);}
    else {
      const operator=spawn('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',fileURLToPath(new URL('./reader-save-dialog.ps1',import.meta.url)),
        String(app.pid),t('attachmentSaveAs'),target,name],{windowsHide:true,stdio:'inherit'});
      const ended=new Promise(f=>operator.once('exit',f));await menu.click();assert.equal(await ended,0);
    }
  }finally{await writeFile(join(out,'trace.json'),JSON.stringify(await child.evaluate(()=>window.fileTrace)));}
  await expect.poll(async()=>{try{return(await sha(target)).length;}catch{return 0;}},{timeout:10000}).toBe(64);
  receipt.saved.push(await sha(target));
  await expect(child.locator('.letter-files')).toHaveAttribute('aria-busy','false');
  }
  receipt.saveRoute=process.env.STAGE4_HOST_SAVE==='1'?'host-save':'menu';
  await main.getByRole('button',{name:t('openMailFile')}).click();dialog(second);
  await expect.poll(()=>child.isClosed(),{timeout:15000}).toBeTruthy();
  child=await page('/reader.html');receipt.secondAttachments=await read(child,subject2);await child.locator('body').press('Escape');
  await main.getByRole('button',{name:t('openOst')}).click();dialog(mailbox);
  await main.locator('.collection button').waitFor({timeout:120000});
  await main.locator('.collection button').click();await main.getByRole('menuitem',{name:t('showAllOstFolders')}).click();
  await main.getByRole('button',{name:/Stage Two Mail/}).click();await main.locator('.desktop-list [role=option]').first().click();
  await main.locator('.reading h1').waitFor();const original=await main.locator('.reading h1').innerText();
  await main.locator('.collection button').click();await main.getByRole('menuitem',{name:t('openMailFile')}).click();dialog(first);
  child=await page('/reader.html');await read(child,subject1);await child.locator('body').press('Escape');
  await expect(main.locator('.reading h1')).toHaveText(original);receipt.mailboxSelectionPreserved=true;
  receipt.after=await Promise.all(files.map(sha));assert.deepEqual(receipt.before,receipt.after);
  await writeFile(join(out,'receipt.json'),JSON.stringify(receipt,null,2));console.log('desktop passed');
}finally{try{dialog('--exit');await Promise.race([done,new Promise(f=>setTimeout(f,2500))]);}catch{}if(app.exitCode===null)app.kill();await browser?.close();}
