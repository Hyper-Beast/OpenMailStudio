// Inspect the two real WebView2 environments. Read DOM/layout and resources; no screen capture.
// [--labels] workspace.exe frozen.ost private-reference.json new-local-output-directory
// Reference: {folderName,images:[{width,height,bytes,sha256}],controls:{cid,multi:
// {nid,subject,textSha256,characters}}}; controls must be present in the same folder viewport.
import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdir,readFile,readdir,writeFile} from 'node:fs/promises';
import {basename,dirname,join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';

const args=process.argv.slice(2),labelsOnly=args[0]==='--labels',one=args[0]==='--one';
if(labelsOnly||one)args.shift();
const [exe,source,authority,out]=args.map(s=>resolve(s));
assert.equal(basename(exe).toLowerCase(),'openmailstudio-workspace.exe');
const hash=b=>createHash('sha256').update(b).digest('hex');
const ref=JSON.parse(await readFile(authority,'utf8')),{cid,multi}=ref.controls;
if(!one){assert.notEqual(cid.nid,multi.nid);assert.notEqual(cid.textSha256,multi.textSha256);}
await mkdir(out);const scratch=join(out,'profiles');await mkdir(scratch);
const app=spawn(exe,[source],{stdio:'ignore',env:{...process.env,TMP:scratch,TEMP:scratch,
  WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-port=0 --remote-debugging-address=127.0.0.1'}});
const done=new Promise(r=>app.once('exit',r));let browser;
const result={workspace:hash(await readFile(exe)),worker:hash(await readFile(join(dirname(exe),'openmailstudio-cli.exe')))};
async function checkpoint(){await writeFile(join(out,'progress.json'),JSON.stringify(result,null,2));}
async function pages(){
  let found=[];
  for(const entry of await readdir(scratch,{withFileTypes:true})){
    if(!entry.isDirectory() || !/^\{[\da-f-]+\}$/i.test(entry.name))continue;
    try{
      const port=Number((await readFile(join(scratch,entry.name,'EBWebView','DevToolsActivePort'),'utf8')).split(/\s/)[0]);
      if(!Number.isInteger(port)||port<1||port>65535)continue;
      const host='http://127.0.0.1:'+port;
      found.push(...(await (await fetch(host+'/json/list',{signal:AbortSignal.timeout(900)})).json()).filter(p=>p.type==='page').map(p=>({...p,host})));
    }catch{/* May be starting or shutting down. */}
  }
  return found;
}
async function withTarget(p,fn){
  const ws=new WebSocket(p.webSocketDebuggerUrl);
  await new Promise((r,j)=>{ws.onopen=r;ws.onerror=j;});
  const pending=new Map();let seq=0;
  ws.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
  ws.onclose=()=>{for(const p of pending.values())p.reject(Error('body target closed'));pending.clear();};
  const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++seq;pending.set(id,{resolve,reject});ws.send(JSON.stringify({id,method,params}));});
  const timeout=setTimeout(()=>ws.close(),6000);
  try{return await fn(send);}finally{clearTimeout(timeout);ws.close();}
}
async function body(p,withFiles){
  return withTarget(p,async send=>{
    const {result:r,exceptionDetails}=await send('Runtime.evaluate',{returnByValue:true,expression:'('+function(){
      if(!document.body||document.readyState!=='complete')return null;
      const body=document.body.cloneNode(true);body.querySelectorAll('script,style,template').forEach(e=>e.remove());
      return {text:body.textContent.replace(/\s+/gu,''),visible:document.body.innerText.replace(/\s+/gu,''),images:Array.from(document.images,i=>{
        const r=i.getBoundingClientRect(),s=getComputedStyle(i);
        return {url:i.currentSrc,width:i.naturalWidth,height:i.naturalHeight,complete:i.complete,
          laidOut:r.width>0&&r.height>0&&s.visibility==='visible'&&s.display!=='none'};
      })};
    }.toString()+')()'});
    if(exceptionDetails || !r.value)throw Error('body DOM unavailable');
    const {text,visible,images}=r.value,measured={characters:Array.from(text).length,textSha256:hash(text),
      visibleCharacters:Array.from(visible).length,visibleSha256:hash(visible)};
    if(withFiles){
      await send('Page.enable');
      const tree=await send('Page.getResourceTree');
      measured.images=[];
      for(const img of images){
        const {url,...layout}=img;assert.equal(new URL(url).origin,'https://mail.invalid');
        const r=await send('Page.getResourceContent',{frameId:tree.frameTree.frame.id,url});
        assert.equal(r.base64Encoded,true);
        const b=Buffer.from(r.content,'base64');
        measured.images.push({...layout,bytes:b.length,sha256:hash(b)});
      }
    }
    return measured;
  });
}
const mail=p=>p.url.startsWith('https://mail.invalid/');
async function quoteLabels(count){
  let measurements;
  await expect.poll(async()=>{
    measurements=[];
    for(const p of (await pages()).filter(mail)){
      const x=await withTarget(p,send=>send('Runtime.evaluate',{returnByValue:true,
        expression:'('+function(expected){
          const it=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT),found=[];
          for(let node;node=it.nextNode();){
            const label=node.textContent.trim().replace(/[:：]$/u,'').trim();
            if(!expected.includes(label))continue;
            const el=node.parentElement,style=getComputedStyle(el),range=document.createRange();
            range.selectNodeContents(node);const r=range.getBoundingClientRect();
            found.push({label,ink:style.color,font:style.fontFamily,weight:Number(style.fontWeight),
              laidOut:r.width>0&&r.height>0&&style.visibility==='visible',link:!!el.closest('a')});
          }return found;
        }.toString()+')('+JSON.stringify(ref.quote.labels)+')'}));
      const rows=x.result?.value;
      if(rows?.length===ref.quote.labels.length)measurements.push({target:p.id,rows});
    }
    return measurements.length;
  },{timeout:16000}).toBe(count);
  for(const {rows} of measurements){
    assert.deepEqual(rows.map(x=>x.label),ref.quote.labels);
    assert.ok(rows.every(x=>x.ink==='rgb(0, 0, 0)' && x.weight>=600 && x.laidOut && !x.link));
  }
  return measurements;
}
async function matched(reference,n,withFiles){
  let latest=[];
  await expect.poll(async()=>{
    latest=[];
    for(const p of (await pages()).filter(mail)){
      try{const x=await body(p,false);
        if(x.textSha256===reference.textSha256 && x.characters===reference.characters)latest.push(p);
      }catch{/* Navigation can retire this target. */}
    }
    return latest.length;
  },{timeout:18000}).toBe(n);
  const results=[];
  for(const p of latest){
    const x=await body(p,withFiles);
    assert.equal(x.textSha256,reference.textSha256);assert.equal(x.characters,reference.characters);
    assert.equal(x.visibleSha256,reference.textSha256,'Visible text differs from the reference projection');
    if(withFiles){
      assert.equal(x.images.length,ref.images.length);
      x.images.forEach((img,i)=>{
        const expected=ref.images[i];
        assert.ok(img.complete&&img.laidOut&&img.width>0&&img.height>0);
        assert.equal(img.bytes,expected.bytes);assert.equal(img.sha256,expected.sha256);
        if(!one||expected.width!==undefined){assert.equal(img.width,expected.width);assert.equal(img.height,expected.height);}
      });
    }
    results.push({target:p.id,document:p.url,...x});
  }
  return results;
}
try{
  let shell;
  await expect.poll(async()=>Boolean(shell=(await pages()).find(p=>p.url==='https://workspace.openmailstudio.invalid/open.html')),{timeout:25000}).toBe(true);
  browser=await chromium.connectOverCDP(shell.host);
  const ctx=browser.contexts()[0],page=ctx.pages()[0]||await ctx.waitForEvent('page');
  await page.waitForURL(shell.url);
  await expect(page.locator('.collection')).toContainText(basename(source),{timeout:90000});
  const t=translate(await page.locator('html').getAttribute('lang'));
  if(labelsOnly||one){
    const q=labelsOnly?ref.quote:{...cid,index:ref.index,folderName:ref.folderName};
    if(labelsOnly)assert.equal(q.labels.length,15);
    let folders=page.locator('.folder-line button').filter({has:page.getByText(q.folderName,{exact:true})});
    if(one && Number.isInteger(ref.folderCount))folders=folders.filter({has:page.getByText(String(ref.folderCount),{exact:true})});
    const folder=folders.first();
    if(!await folder.count()){await page.locator('.collection button').click();await page.getByRole('menuitem').nth(1).click();}
    await folder.click();
    const list=page.locator('.desktop-list');
    await expect.poll(()=>list.locator('.row-space').evaluate(e=>parseFloat(e.style.height))).toBeGreaterThan(q.index*86);
    await list.evaluate((e,i)=>e.scrollTop=i*86,q.index);await page.locator('#m-'+q.nid).click();
    const main=page.locator('.reading');await expect(main.locator('h1')).toHaveText(q.subject);
    if(one)await expect(main.locator('.file-label > span')).toHaveText(ref.files);
    result.main=(labelsOnly?await quoteLabels(1):await matched(cid,1,true))[0];await checkpoint();
    if(one && typeof ref.encodingFallback==='boolean')
      await expect(main.getByText(t('htmlEncodingFallback'),{exact:true})).toHaveCount(Number(ref.encodingFallback));
    const opening=ctx.waitForEvent('page');await main.getByRole('button',{name:t('popout')}).click();
    const child=await opening;await child.waitForURL('**/reader.html');await expect(child.locator('h1')).toHaveText(q.subject);
    if(one)await expect(child.locator('.file-label > span')).toHaveText(ref.files);
    result.detached=(labelsOnly?await quoteLabels(2):await matched(cid,2,true)).find(x=>x.target!==result.main.target);assert.ok(result.detached);
    if(one && typeof ref.encodingFallback==='boolean'){
      await expect(child.getByText(t('htmlEncodingFallback'),{exact:true})).toHaveCount(Number(ref.encodingFallback));
      result.encodingFallback=ref.encodingFallback;
    }
    const closing=child.waitForEvent('close');await child.locator('body').press('Escape');await closing;
  }else{
  await page.locator('.folder-line button').filter({has:page.getByText(ref.folderName,{exact:true})}).first().click();
  const row=x=>page.locator('#m-'+x.nid),main=page.locator('.reading');
  await row(cid).click();await expect(main.locator('h1')).toHaveText(cid.subject);
  const [first]=await matched(cid,1,true);
  result.main=first;await checkpoint();
  const opening=ctx.waitForEvent('page');await main.getByRole('button',{name:t('popout')}).click();
  const child=await opening;await child.waitForURL('**/reader.html');await expect(child.locator('h1')).toHaveText(cid.subject);
  const twins=await matched(cid,2,true),detached=twins.find(x=>x.target!==first.target);
  assert.ok(detached);assert.notEqual(first.document,detached.document);
  result.detached=detached;await checkpoint();
  const start=performance.now();
  for(let i=0;i<9;++i){
    const wanted=i%2?cid:multi;
    await row(wanted).click();await expect(row(wanted)).toHaveAttribute('aria-selected','true');
  }
  const elapsedMs=Math.round(performance.now()-start);
  await expect(main.locator('h1')).toHaveText(multi.subject);await expect(child.locator('h1')).toHaveText(cid.subject);
  const [lastMain]=await matched(multi,1,false),[lastChild]=await matched(cid,1,true);
  assert.notEqual(lastMain.target,lastChild.target);assert.equal(lastChild.target,detached.target);
  assert.equal(lastChild.document,detached.document);
  result.switches={count:9,elapsedMs,main:lastMain,independentUnchanged:true};await checkpoint();
  const closing=child.waitForEvent('close');await child.locator('body').press('Escape');await closing;
  }
  execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),'--exit'],{windowsHide:true});
  await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
  await writeFile(join(out,'result.json'),JSON.stringify(result,null,2));
}finally{if(app.exitCode===null)app.kill();await done;if(browser)await browser.close();}
