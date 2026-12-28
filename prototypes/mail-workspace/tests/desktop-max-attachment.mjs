// Development host only, on the isolated QA desktop. Drive the actual Save As sink.
import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {createReadStream} from 'node:fs';
import {mkdir,writeFile,stat} from 'node:fs/promises';
import {createServer} from 'node:net';
import {basename,resolve,join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';

const [exe,source,out]=process.argv.slice(2).map(v=>resolve(v));
assert.equal(basename(exe),'ost2pst-workspace.exe');
await mkdir(out);
const lease=createServer();await new Promise(f=>lease.listen(0,'127.0.0.1',f));
const port=lease.address().port;await new Promise(f=>lease.close(f));
const endpoint='http://127.0.0.1:'+port;
const app=spawn(exe,[source],{stdio:'ignore',env:{...process.env,
  WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-address=127.0.0.1 --remote-debugging-port='+port}});
const exited=new Promise(done=>app.once('exit',done));
const native=fileURLToPath(new URL('./native-dialog.py',import.meta.url));
const dialog=(...args)=>execFileSync('python',[native,String(app.pid),...args],{windowsHide:true,
  env:{...process.env,QA_DIALOG_WAIT_SECONDS:'180'},timeout:190000});
let browser;
try {
  await expect.poll(async()=>{try{return (await fetch(endpoint+'/json/version')).ok;}catch{return false;}},{timeout:30000}).toBe(true);
  browser=await chromium.connectOverCDP(endpoint);
  const pages=()=>browser.contexts()[0].pages();
  await expect.poll(()=>pages().some(p=>p.url().endsWith('/reader.html')),{timeout:30000}).toBe(true);
  const page=pages().find(p=>p.url().endsWith('/reader.html'));
  await expect(page.locator('h1')).toHaveText('Budget',{timeout:30000});
  const controls=page.locator('.file-more');
  await expect(controls).toHaveCount(250);
  // Same host-save route used by desktop-attachments: bypass only the native popup,
  // keep the selected card, session, worker, native file dialog and real file writer.
  await page.evaluate(()=>{
    const wire=window.chrome.webview,send=wire.postMessage.bind(wire);
    wire.postMessage=m=>{
      if(m.op==='attachment_menu'){
        const {id,session,nid,attachment}=m;
        window.maxSaveId=id;
        return send({id,session,nid,attachment,op:'save_attachment'});
      }
      return send(m);
    };
    wire.addEventListener('message',({data:m})=>{if(m?.id===window.maxSaveId) window.maxSaveStatus=m.status;});
  });
  const target=join(out,'saved.bin');
  await controls.last().click();
  dialog(target,'part249.bin');
  await expect.poll(()=>page.evaluate(()=>window.maxSaveStatus),{timeout:30000}).toBe('ok');
  const hash=createHash('sha256');for await(const b of createReadStream(target)) hash.update(b);
  const receipt={bytes:(await stat(target)).size,sha256:hash.digest('hex'),cards:await controls.count()};
  assert.equal(receipt.bytes,157286400);
  assert.equal(receipt.sha256,'97103d27597211fbe5bb0c98ae1c258590a17e8e94184039b44e917d7fe496da');
  await writeFile(join(out,'receipt.json'),JSON.stringify(receipt));
  console.log(JSON.stringify(receipt));
} finally {
  try {dialog('--exit');await Promise.race([exited,new Promise(r=>setTimeout(r,2500))]);} catch {}
  if(app.exitCode===null) app.kill();
  await browser?.close();
}
