// Desktop UI verification; a separate invocation from the timed sampler.
import {spawn,execFileSync} from 'node:child_process';
import {createServer} from 'node:net';
import {mkdir} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';
import {join,resolve} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {chromium} from '@playwright/test';
import {translate} from '../src/locale.mjs';
import {checkBrand} from './desktop-brand-check.mjs';
import {checkInteractions} from './desktop-interaction-check.mjs';
import {checkCrossPage} from './desktop-cross-page.mjs';

const [exe,inputs,out]=process.argv.slice(2,5).map(x=>resolve(x));
const before=process.argv[5]==='before',scale=process.argv[6]||'1';
await mkdir(out);
const lease=createServer();await new Promise(f=>lease.listen(0,'127.0.0.1',f));const port=lease.address().port;await new Promise(f=>lease.close(f));
const url='http://127.0.0.1:'+port;
const app=spawn(exe,[],{stdio:'ignore',env:{...process.env,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:
  '--remote-debugging-address=127.0.0.1 --remote-debugging-port='+port+' --force-device-scale-factor='+scale}});
const exited=new Promise(f=>app.once('exit',f));
const native=arg=>execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),arg],{windowsHide:true,timeout:17000});
async function until(fn){const end=Date.now()+18000;do{const v=await fn();if(v)return v;await delay(40);}while(Date.now()<end);throw Error('timeout: '+String(fn));}
let browser;
try{
  await until(async()=>{try{return(await fetch(url+'/json/version')).ok;}catch{return false;}});
  browser=await chromium.connectOverCDP(url);const ctx=browser.contexts()[0],page=await until(()=>ctx.pages().find(p=>p.url().endsWith('/index.html')));
  const paint=async(p=page)=>{await p.evaluate(()=>new Promise(f=>requestAnimationFrame(()=>requestAnimationFrame(f))));};
  await page.locator('.session-state button').first().waitFor();
  const pick=async(path,single)=>{
    const t=translate(await page.locator('html').getAttribute('lang')),name=t(single?'openMailFile':'openOst');
    if(await page.locator('.session-state').count())await page.getByRole('button',{name,exact:true}).click();
    else{await page.locator('.collection button').click();await page.getByRole('menuitem',{name,exact:true}).click();}
    native(path);
  };
  const context={pid:app.pid,page,ctx,out,pick,input:n=>join(inputs,n),until,paint,before};
  if(process.argv[5]==='cross-page')await checkCrossPage({...context,exe,native});
  else if(process.argv[5]==='interactions')await checkInteractions({...context,exe,native});
  else await checkBrand(context);
}finally{try{native('--exit');}catch{}await Promise.race([exited,delay(2500)]);if(app.exitCode===null)app.kill();await browser?.close();}
