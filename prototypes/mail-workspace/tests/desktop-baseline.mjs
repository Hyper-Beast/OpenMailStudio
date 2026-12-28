// Phase 5 synthetic desktop benchmark. Fresh output only; repeat with the same input directory.
import assert from 'node:assert/strict';
import {spawn,execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {createServer} from 'node:net';
import {dirname,join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {mkdir,readFile,writeFile} from 'node:fs/promises';
import {setTimeout as delay} from 'node:timers/promises';
import {chromium} from '@playwright/test';
import {translate} from '../src/locale.mjs';

const [exe,inputs,out]=process.argv.slice(2,5).map(resolvePath);
function resolvePath(x){return resolve(x);}
const group=process.argv[5]||'daily';
// One block reproduces the original 10 EML + 10 MSG opens in the same GUI process.
const blocksArg=process.argv.slice(6).find(a=>a.startsWith('--file-blocks='));
const fileBlocks=blocksArg?Number(blocksArg.split('=')[1]):1;
assert.ok(Number.isInteger(fileBlocks)&&fileBlocks>=1&&fileBlocks<=5&&(!blocksArg||group==='files'));
const here=name=>fileURLToPath(new URL(name,import.meta.url));
const sha=async file=>createHash('sha256').update(await readFile(file)).digest('hex');
const input=name=>join(inputs,name);
await mkdir(out);
const files=['scale.pst','convert.ost','mail.pst','single.eml','single.msg'];
const hashes=()=>Promise.all(files.map(x=>sha(input(x))));
const log={group,files,inputs:await hashes(),host:await sha(exe),worker:await sha(process.argv.includes('--self-engine')?exe:join(dirname(exe),'ost2pst.exe')),events:[]};
const persist=()=>writeFile(join(out,'actions.json'),JSON.stringify(log,null,2));
const server=createServer();await new Promise(f=>server.listen(0,'127.0.0.1',f));
const url='http://127.0.0.1:'+server.address().port;await new Promise(f=>server.close(f));
const start=Date.now();
const app=spawn(exe,[],{stdio:'ignore',env:{...process.env,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:
  '--remote-debugging-address=127.0.0.1 --remote-debugging-port='+new URL(url).port}});
const exited=new Promise(f=>app.once('exit',f));
const trace=w=>JSON.parse(execFileSync('python',[here('../../../tests/tools/qa_handle_trace.py'),String(app.pid),w],{windowsHide:true,maxBuffer:4*1024*1024}));
log.rootPid=app.pid;
if(group==='files')log.fileBlocks=fileBlocks;
const sampler=process.argv.includes('--no-sampler')?null:spawn('python',[here('../../../tests/tools/workspace_process_sample.py'),String(app.pid),join(out,'samples.jsonl'),String(600+180*(fileBlocks-1))],{windowsHide:true,stdio:'inherit'});
const sampled=sampler?new Promise(f=>sampler.once('exit',f)):Promise.resolve(null);
async function inspectHandles(label){
  if(!process.argv.includes('--handles'))return;
  const {kinds,processes}=JSON.parse(execFileSync('python',[here('../../../tests/tools/handle_snapshot.py'),String(app.pid),'--targets'],{windowsHide:true}));
  await writeFile(join(out,label+'-handles.json'),JSON.stringify(kinds));
  await writeFile(join(out,label+'-process-targets.json'),JSON.stringify(processes));
  if(process.argv.includes('--trace') && (label==='eml-3' || label==='settled'))
    await writeFile(join(out,label+'-stacks.json'),JSON.stringify(trace('query')));
}
const dialog=action=>execFileSync('python',[here('native-dialog.py'),String(app.pid),action],{windowsHide:true,timeout:16000});
let browser,ctx,page,t;
async function until(fn,limit=15000){
  const end=Date.now()+limit;
  do{const v=await fn();if(v)return v;await delay(20);}while(Date.now()<end);
  throw Error('timeout: '+String(fn).slice(0,180));
}
async function paint(p=page){await p.evaluate(()=>new Promise(f=>requestAnimationFrame(()=>requestAnimationFrame(f))));}
async function closeReader(child){
  const gone=child.waitForEvent('close',{timeout:8000});
  // Escape closes on keydown; the target can disappear before Playwright sends keyup.
  await Promise.all([gone,child.locator('body').press('Escape').catch(e=>{
    if(!child.isClosed() || !String(e).includes('has been closed'))throw e;
  })]);
  assert.ok(child.isClosed());
  await until(()=>!ctx.pages().some(p=>p.url().endsWith('/reader.html')));
}
async function measure(name,act){
  const s=Date.now();let e;
  try {const detail=await act();e={name,s,e:Date.now(),detail};}
  catch(err){e={name,s,e:Date.now(),failed:String(err)};throw err;}
  finally{log.events.push(e);await persist();}
}
async function pick(file,single=false) {
  const key=single?'openMailFile':'openOst';
  if(await page.locator('.session-state').count())await page.getByRole('button',{name:t(key),exact:true}).click();
  else {await page.locator('.collection button').click();await page.getByRole('menuitem',{name:t(key),exact:true}).click();}
  dialog(file);
}
const pos=i=>page.locator('.desktop-list [aria-posinset="'+i+'"]');
async function readBox(name){
  await pick(input(name));
  await page.locator('.mailbox-name').filter({hasText:name}).waitFor();
  await page.waitForFunction(()=>document.querySelector('.reading h1') && document.querySelector('.plain-body,.native-body-slot:not(:has(.native-body-fallback))'),null,{timeout:15000});
  assert.ok((await page.locator('.mailbox-name').innerText()).includes(name));await paint();
}
const status=()=>page.locator('.list-search-status').first();
async function search(word,expected) {
  const q=page.getByRole('combobox');await q.fill(word);await q.press('Enter');
  const result=t('search_counts',8192,expected);
  await until(async()=>{const txt=await status().textContent();return txt.includes(t('search_finished'))&&txt.includes(result);});
  assert.equal(await status().locator('small').count(),1); // no incomplete-count warning
  await pos(1).waitFor();await paint();return {scanned:8192,matches:expected,incomplete:0};
}
try{
  if(process.argv.includes('--trace'))trace('enable');
  await until(async()=>{try{return (await fetch(url+'/json/version')).ok;}catch{return false;}},25000);
  browser=await chromium.connectOverCDP(url);ctx=browser.contexts()[0];
  page=await until(()=>ctx.pages().find(p=>p.url().endsWith('/index.html')));
  page.setDefaultTimeout(8000);
  const btn=page.locator('.session-state button').first();await btn.waitFor();
  assert.ok(await btn.isEnabled());await paint();
  log.events.push({name:'startup',s:start,e:Date.now()});
  log.layout=await page.evaluate(()=>[innerWidth,innerHeight,devicePixelRatio,document.documentElement.lang,navigator.userAgent]);
  t=translate(log.layout[3]);await persist();
  if(group==='unlicensed'){
    await page.getByText(t('storeAcquire'),{exact:true}).waitFor();
    assert.equal(await page.locator('[data-launch]').count(),0);
    for(let i=0;i<20;++i)await measure('retry-unpackaged',async()=>{
      await page.getByRole('button',{name:t('storeRetry')}).click();
      await until(()=>page.getByRole('button',{name:t('storeRetry')}).isEnabled());
      await page.getByText(t('storeAcquire'),{exact:true}).waitFor();await delay(100);
    });
    await page.screenshot({path:join(out,'unpackaged.png')});
  }else if(group==='idle-handles'){
    for(let i=0;i<10;++i){await delay(1000);await inspectHandles('idle-'+i);}
  }else if(group==='dialogs'){
    for(let i=0;i<10;++i){
      await measure('dismiss-picker',async()=>{await pick('--cancel');await until(()=>page.locator('[data-launch]').first().isEnabled());});
      await inspectHandles('cancel-'+i);
    }
  }else if(group==='cycles'){
    for(let i=0;i<10;++i){
      await measure('openCycle',()=>readBox('scale.pst'));
      const q=page.getByRole('combobox');await q.focus();await page.locator('.scope-trigger').click();
      await page.getByRole('menuitemradio',{name:t('allFolders')}).click();
      await q.fill('nevermatch-123');await q.press('Enter');
      await status().getByRole('button',{name:t('search_cancel')}).click();
      await until(async()=>(await status().innerText()).includes(t('search_canceled')));
      await readBox('mail.pst');
      await page.getByRole('button',{name:t('saveMail'),exact:true}).click();
      await page.getByRole('menuitem',{name:'EML (*.eml)',exact:true}).click();dialog('--cancel');
      await page.locator('.collection button').click();await page.getByRole('menuitem',{name:t('viewer_close_mailbox')}).click();
      await measure('closedCycle',async()=>{await page.locator('.session-state').waitFor();await delay(1000);});
      await inspectHandles('cycle-'+i);
    }
  }else if(group==='idle-plain'||group==='reader-cycles'){
    await readBox('scale.pst');
    const folder=page.locator('.folder-line button').filter({has:page.getByText('Batch 0',{exact:true})});
    await folder.click();
    const control=page.locator('#m-2097188'),list=page.locator('.desktop-list');
    for(const fraction of [0,1,.5,0]) {
      await list.evaluate((el,f)=>el.scrollTop=el.scrollHeight*f,fraction);await delay(150);
      if(await control.count())break;
    }
    await control.click();const plain=page.locator('.reading .plain-body');
    await until(async()=>(await plain.innerText()).includes('BodyProbe 0'));
    const identity=async()=>({selected:await page.locator('.desktop-list [aria-selected=true]').getAttribute('id'),
      body:createHash('sha256').update(await plain.innerText()).digest('hex'),slots:await page.locator('.native-body-slot').count()});
    log.control=await identity();assert.equal(log.control.selected,'m-2097188');assert.equal(log.control.slots,0);
    if(group==='reader-cycles'){
      // Keep one plain message and one mailbox open. No picker or new worker per cycle.
      for(let i=0;i<20;++i){
        await measure('sameReader',async()=>{
          await control.dblclick();
          const child=await until(()=>ctx.pages().find(p=>p.url().endsWith('/reader.html')));
          await until(async()=>(await child.locator('.plain-body').innerText()).includes('BodyProbe 0'));
          await closeReader(child);
          await delay(1000);
        });
        await inspectHandles('reader-'+i);
      }
    }else{
      await delay(5000);
      // Optional Windows QA dependency, outside the app. Both endpoints observe only the GUI PID.
      const switches=()=>Number(execFileSync('python',['-c',
        'import psutil,sys;print(sum(psutil.Process(int(sys.argv[1])).num_ctx_switches()))',String(app.pid)]));
      await measure('fixedPlainIdle',async()=>{
        const count=process.argv.includes('--idle-switches');
        const before=count?switches():0;
        await delay(60000);
        if(count)return {hostContextSwitches:switches()-before};
      });
    }
    assert.deepEqual(await identity(),log.control);
  }else if(group==='idle'||group==='daily'){
    if(group==='idle'){
      await page.screenshot({path:join(out,'empty.png')});await delay(1500);
      await measure('emptyIdle',()=>delay(60000));
    }
    await measure('openPst',()=>readBox('scale.pst'));
    if(group==='idle'){await delay(1500);await measure('mailIdle',()=>delay(60000));}
    if(group==='daily'){
      const list=page.locator('.desktop-list');
      await measure('page',async()=>{await list.evaluate(el=>el.scrollTop=el.scrollHeight);await pos(512).waitFor();await paint();});
      await list.evaluate(el=>el.scrollTop=0);await pos(1).waitFor();
      await measure('switch3',async()=>{
        for(const n of [2,3,4])await pos(n).click();
        const subject=await pos(4).locator('.row-subject').innerText();
        await until(async()=>(await page.locator('.reading h1').innerText())===subject);
        await page.locator('.plain-body,.native-body-slot:not(:has(.native-body-fallback))').first().waitFor();await paint();
      });
      const q=page.getByRole('combobox');await q.focus();await page.locator('.scope-trigger').click();
      await page.getByRole('menuitemradio',{name:t('allFolders')}).click();
      await measure('searchFirst',()=>search('SubjectProbe',39));
      await measure('searchAgain',()=>search('SenderProbe',37));
      await q.fill('nevermatch-123');await q.press('Enter');const cancel=status().getByRole('button',{name:t('search_cancel')});
      await measure('cancelSearch',async()=>{await cancel.click();await until(async()=>(await status().innerText()).includes(t('search_canceled')));await paint();});
      await measure('afterCancel',()=>search('SubjectProbe',39));
      await measure('openOst',()=>readBox('convert.ost'));
    }
  }else if(group==='files'||group==='first-eml'){
    await measure('openExportBox',()=>readBox('mail.pst'));
    const id=2097220,row=page.locator('#m-'+id);
    // Default sort can put the fixture at either end; scroll in bounded steps.
    async function reveal(r){
      for(let i=0;i<=72;i+=5){await page.locator('.desktop-list').evaluate((el,i)=>el.scrollTop=i*86,i);await delay(80);if(await r.count())return;}
      throw Error('synthetic row not loaded');
    }
    const big=page.locator('#m-'+(((65537+4)*32)+4));await reveal(big);
    await measure('largeBody',async()=>{await big.click();assert.equal(await big.getAttribute('aria-selected'),'true');
      await page.locator('.reading .plain-body,.reading .native-body-slot:not(:has(.native-body-fallback))').first().waitFor();await paint();});
    await reveal(row);await row.click();await page.locator('.file-more').first().waitFor();
    for(const ext of ['eml','msg']){
      const target=join(out,'saved.'+ext);
      await measure('export-'+ext,async()=>{
        await page.getByRole('button',{name:t('saveMail'),exact:true}).click();
        await page.getByRole('menuitem',{name:ext.toUpperCase()+' (*.'+ext+')',exact:true}).click();
        dialog(target);
        await until(async()=>{try{return (await readFile(target)).length>0;}catch{return false;}});
        const messages=(ext==='msg'?['msgSaved']:['mailSaved','mailSavedWithNotes']).map(k=>t(k));
        await until(async()=>messages.includes((await page.locator('.file-toast-title').innerText()).trim()));await paint();
        return {output:await sha(target)};
      });
      if(ext==='eml')assert.equal(await sha(target),log.inputs[files.indexOf('single.eml')]);
      else execFileSync(process.env.QA_PYTHON||'python',[here('../../../tests/tools/workspace_msg_control.py'),input('single.msg'),target],{windowsHide:true});
    }
    if(blocksArg)await inspectHandles('before-files');
    for(let block=0;block<fileBlocks;++block)for(const ext of group==='first-eml'?['eml']:['eml','msg']){
      for(let i=0;i<(group==='first-eml'?1:10);++i){
        let child;
        await measure('open-'+ext,async()=>{
          await pick(input('single.'+ext),true);
          child=await until(()=>ctx.pages().find(p=>p.url().endsWith('/reader.html')));
          await child.locator('.file-more').first().waitFor();await child.locator('.native-body-slot:not(:has(.native-body-fallback)),.plain-body').first().waitFor();
          await paint(child);
        });
        await measure('close-'+ext,async()=>{
          await closeReader(child);
          await delay(1000);assert.equal(await row.getAttribute('aria-selected'),'true');
        });
        await inspectHandles(ext+'-'+(10*block+i));
      }
    }
  }else if(group!=='startup') throw Error('unknown group');
  if(process.argv.includes('--handles')){await delay(10000);await inspectHandles('settled');}
  if(process.argv.includes('--long-settle')){await delay(110000);await inspectHandles('settled-120s');}
  assert.deepEqual(await hashes(),log.inputs);log.unchanged=true;
}catch(e){log.failure=String(e);process.exitCode=1;}
finally{
  try{dialog('--exit');}catch{}
  await Promise.race([exited,delay(3500)]);log.forcedExit=app.exitCode===null;if(log.forcedExit)app.kill();
  await browser?.close().catch(()=>{});
  const exit=await Promise.race([sampled,delay(9000).then(()=>-1)]);log.samplerExit=exit;
  if(sampler && exit!==0){sampler.kill();process.exitCode=1;}
  await persist();console.log(group,log.failure||'completed',log.events.map(x=>x.name+':'+(x.e-x.s)).join(' '));
}
