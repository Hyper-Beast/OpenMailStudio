// Capture real WebView2 surfaces in a developer build, with its own native worker.
// Must run under qa_desktop.py. No Store license, DOM, mail or command results are injected.
import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {mkdir,readFile,readdir,writeFile} from 'node:fs/promises';
import {join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {setTimeout as delay} from 'node:timers/promises';
import {chromium,expect} from '@playwright/test';
import {languages,names,translate} from '../src/locale.mjs';

const [exe,source,out]=process.argv.slice(2,5).map(x=>resolve(x));
const copy=JSON.parse(await readFile(new URL('../../tests/tools/store_media_copy.json',import.meta.url),'utf8'));
const routes=JSON.parse(await readFile(new URL('../../tests/tools/store_media_route.json',import.meta.url),'utf8'));
const pyfile=name=>fileURLToPath(new URL('../../tests/tools/'+name,import.meta.url));
const cmd=(exe,args)=>execFileSync(exe,args,{windowsHide:true,encoding:'utf8',timeout:30000});
assert.ok(cmd('python',[pyfile('qa_desktop.py'),'--name']).trim().startsWith('OpenMailStudio-QA-'));
assert.ok(process.env.MEDIA_PYTHON,'Provide Python with Pillow in MEDIA_PYTHON');
await mkdir(out,{recursive:true});
async function wait(fn,label,timeout=25000){
  const end=Date.now()+timeout;while(Date.now()<end){const result=await fn();if(result)return result;await delay(100);}
  throw Error('Timed out: '+label);
}
async function targets(temp){
  const found=[];
  for(const dir of await readdir(temp,{withFileTypes:true})){
    if(!dir.isDirectory())continue;
    try{
      const port=Number((await readFile(join(temp,dir.name,'EBWebView','DevToolsActivePort'),'utf8')).split(/\s/)[0]);
      const host='http://127.0.0.1:'+port;
      for(const p of await (await fetch(host+'/json/list',{signal:AbortSignal.timeout(800)})).json())
        if(p.type==='page')found.push({...p,host});
    }catch{/* Environment not ready or retired. */}
  }
  return found;
}
const repaint=page=>page.evaluate(()=>new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(r))));
async function searchShot(page,t,path){
  const query=page.getByRole('combobox').first();
  await query.fill('Noa Lin');
  await page.getByRole('button',{name:t('options'),exact:true}).click();
  const panel=page.locator('.advanced-search');
  await expect(panel.getByLabel(t('searchScope'))).toContainText(t('currentFolder'));
  await expect(panel.locator('.filter-range label')).toHaveCount(2);
  await expect(panel.getByLabel(t('attachmentName'),{exact:true})).toBeInViewport();
  await expect(page.locator('.saved-searches .preset-list-trigger')).toBeInViewport();
  await expect(query).toHaveValue('Noa Lin');
  await page.mouse.move(1570,880);await repaint(page);
  await page.screenshot({path:join(path,'07-search.png')});
}
async function finishMenu(page){
  await page.getByRole('menu').waitFor();
  await page.evaluate(async()=>{
    await Promise.all(document.getAnimations().filter(a=>a.effect?.getTiming().iterations!==Infinity)
      .map(a=>a.finished.catch(()=>{})));
  });
  await repaint(page);
}
async function workspaceShots(page,dialog,drive,lang,path,t){
  // Use the disposable settings host for a genuine save and re-run.
  assert.ok(exe.endsWith('store_media_host.exe'));
  await page.locator('[data-launch=openOst]').click();
  dialog(join(drive,lang,'Atlas.pst'));
  await page.locator('[data-module=center]').click();
  await expect(page.locator('.ac-list')).toHaveAttribute('aria-rowcount','19');
  await page.locator('.ac-search').fill('*.pdf');
  await expect(page.locator('.ac-list')).toHaveAttribute('aria-rowcount','6');
  await page.locator('.ac-saved').click();
  await page.locator('.ac-manager form input').fill('PDF');
  await page.locator('.ac-manager button[type=submit]').click();
  await expect(page.locator('.ac-entry b')).toHaveText('PDF');
  await page.keyboard.press('Escape');
  await page.locator('[data-module=mail]').click();
  await page.locator('.mailbox-menu').click();
  await page.getByRole('menuitem').last().click();
  await page.locator('[data-launch=workspace]').click();
  const loaded=page.locator('.multi [data-state=suspended]');
  const filesToOpen=['Atlas.ost','Survey.pst'];
  for(const [index,file] of filesToOpen.entries()){
    await page.locator('[data-ws=add]').click();
    dialog(join(drive,lang,file));
    await expect(loaded).toHaveCount(index+1);
  }
  const box=page.locator('.multi-query'),rows=page.locator('.multi tbody tr');
  const complete=page.locator('.multi [data-state=complete]');
  const capture=async name=>{
    await expect(complete).toHaveCount(2);
    await expect(page.locator('.multi-summary .issue')).toHaveCount(0);
    for(const file of filesToOpen)
      await expect(rows.filter({hasText:file})).toHaveCount(name==='02-mail.png'?2:6);
    await page.mouse.move(1570,880);await repaint(page);
    await page.screenshot({path:join(path,name)});
  };
  await box.fill('Noa Lin');
  await page.locator('.preset-save-trigger').click();
  await page.locator('.preset-submit').click();
  await expect(page.locator('.preset-success')).toBeVisible();
  await page.keyboard.press('Escape');
  await box.fill('unused');
  await page.locator('.preset-list-trigger').click();
  const use=page.locator('.preset-use');
  await expect(use).toContainText(t('search_button'));
  await use.click();
  await expect(box).toHaveValue('Noa Lin');
  await capture('02-mail.png');
  const mail=await rows.count();
  await page.locator('[data-kind=attachments]').click();
  await box.fill('unused');
  await page.locator('button.multi-saved').click();
  await page.locator('[data-field="#PDF"]').click();
  await expect(box).toHaveValue('*.pdf');
  await capture('03-files.png');
  const files=await rows.count();
  await writeFile(join(path,'work','workspace.json'),JSON.stringify({lang,mail,files}));
  console.log(lang,'saved search',mail,'PDF',files);
}
async function capture(lang,drive) {
  const searchOnly=process.env.MEDIA_SEARCH_ONLY==='1',repairOnly=process.env.MEDIA_REPAIR_ONLY==='1';
  const path=join(out,lang),temp=join(path,searchOnly?'work-search':'work'),profile=join(temp,'profiles');
  await mkdir(profile,{recursive:true});
  const app=spawn(exe,[],{env:{...process.env,TMP:profile,TEMP:profile,LOCALAPPDATA:profile,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:
    '--remote-debugging-address=127.0.0.1 --remote-debugging-port=0 --force-device-scale-factor=1'},stdio:'ignore'});
  const done=new Promise(r=>app.once('exit',r)), win=(action,kind,...a)=>JSON.parse(cmd('python',[pyfile('store_media_window.py'),String(app.pid),action,kind,...a.map(String)]));
  const dialog=(...args)=>cmd('python',[fileURLToPath(new URL('./native-dialog.py',import.meta.url)),String(app.pid),...args]);
  const labels=copy[lang],t=translate(lang),proof={lang};let browser,bodyBrowser,page;
  try{
    const shell=await wait(async()=>(await targets(profile)).find(p=>p.url==='https://workspace.openmailstudio.invalid/index.html'),'workspace');
    browser=await chromium.connectOverCDP(shell.host);
    const ctx=browser.contexts()[0];page=await wait(()=>ctx.pages().find(p=>p.url()===shell.url),'main page');
    console.log(lang,'workspace connected');
    win('size','main',1600,900);
    await page.locator('[data-launch=openOst]').waitFor();
    // The native title bar can occupy part of the client area at the current DPI.
    await expect.poll(()=>page.evaluate(()=>innerWidth)).toBe(1600);
    const caption=900-await page.evaluate(()=>innerHeight);
    if(caption) win('size','main',1600,900+caption);
    await expect.poll(()=>page.evaluate(()=>innerHeight)).toBe(900);
    proof.caption=caption;
    const previous=translate(await page.locator('html').getAttribute('lang'));
    await page.getByRole('button',{name:previous('language'),exact:true}).click();
    await page.getByRole('menuitemradio',{name:names[languages.indexOf(lang)],exact:true}).click();
    await expect(page.locator('html')).toHaveAttribute('lang',lang);
    if(searchOnly){
      await page.locator('[data-launch=openOst]').click();dialog(join(drive,lang,'Atlas.pst'));
      await page.getByRole('option').filter({hasText:labels[14]}).click();
      await expect(page.locator('.reading')).toContainText(routes[lang]);
      await searchShot(page,t,path);
      console.log(lang,'captured advanced search');return;
    }
    await page.mouse.move(1570,880);await repaint(page);
    const size=await page.evaluate(()=>[innerWidth,innerHeight,devicePixelRatio]);assert.deepEqual(size,[1600,900,1]);
    await expect(page.locator('[data-launch=openMailFile]')).toContainText(t('openMailFile'));
    await expect(page.locator('[data-launch=conversion]')).toContainText(t('launchConvertTitle'));
    await expect(page.locator('[data-launch=pst_recovery]')).toBeInViewport();
    await page.screenshot({path:join(path,'01-home.png')});
    if(process.env.MEDIA_WORKSPACE_ONLY==='1'){
      await workspaceShots(page,dialog,drive,lang,path,t);
      return;
    }
    if(!repairOnly){
    await page.locator('[data-launch=conversion]').click();
    const cv=await wait(()=>ctx.pages().find(p=>p.url().endsWith('/convert.html')),'converter');
    await expect(cv.locator('html')).toHaveAttribute('lang',lang);
    win('size','convert',1000,680);win('center','convert');
    const src=join(drive,lang,'Atlas.ost'),dst=join(drive,lang,'Archive.pst');
    await cv.locator('[data-pick=source]').click();dialog(src);
    await cv.locator('[data-pick=output]').click();dialog(dst);
    await expect(cv.locator('[data-run]')).toBeEnabled();await cv.locator('[data-run]').click();
    await expect(cv.locator('.convert-status')).toContainText(t('complete'),{timeout:45000});
    const report=JSON.parse(await readFile(dst+'.report.json','utf8'));assert.equal(report.status,'complete');assert.equal(report.exit_code,0);
    proof.conversion={status:report.status,exit:report.exit_code,displayed:await cv.locator('.convert-status').innerText()};
    await expect(cv.locator('header')).toContainText('OpenMailStudio');
    await cv.mouse.move(4,4);await repaint(cv);
    await page.screenshot({path:join(temp,'back.png')});await cv.screenshot({path:join(temp,'cv.png')});
    proof.converter=win('print','convert',join(temp,'frame.bmp'));
    dialog('--close-converter');await wait(()=>cv.isClosed(),'closed converter');
    }
    await page.locator('[data-launch=pst_recovery]').click();
    const repair=await wait(()=>ctx.pages().find(p=>p.url().endsWith('/recovery.html')),'repair window');
    await expect(repair.locator('html')).toHaveAttribute('lang',lang);
    win('size','repair',1000,700);win('center','repair');
    await repair.locator('[data-pick=pst]').click();dialog(join(drive,'Atlas-Archive.pst'));
    await repair.getByRole('button',{name:t('startRecovery'),exact:true}).click();
    await expect(repair.locator('.recovery-results dd')).toHaveText(['21','0','1'],{timeout:45000});
    await expect(repair.getByRole('button',{name:t('rebuildPst'),exact:true})).toBeInViewport();
    await expect(repair.getByText(t('incompleteHint'),{exact:true})).toBeInViewport();
    await expect(repair.getByText(t('rebuildTreeScope'),{exact:true})).toBeInViewport();
    proof.recoveryCounts=await repair.locator('.recovery-results dd').allTextContents();
    await repair.mouse.move(4,4);await repaint(repair);
    await page.screenshot({path:join(temp,'recovery-back.png')});
    await repair.screenshot({path:join(temp,'recovery-client.png')});
    proof.repair=win('print','repair',join(temp,'recovery-frame.bmp'));
    dialog('--close-titled','OpenMailStudio · '+t('pst_recovery'));await wait(()=>repair.isClosed(),'closed repair window');
    if(repairOnly){
      await writeFile(join(temp,'proof-repair.json'),JSON.stringify(proof,null,2));
      cmd(process.env.MEDIA_PYTHON,[pyfile('store_media_layers.py'),path,'--repair']);
      console.log(lang,'captured updated repair scan');return;
    }
    await page.locator('[data-launch=openOst]').click();dialog(join(drive,lang,'Atlas.pst'));
    const row=page.getByRole('option').filter({hasText:labels[2]});
    await row.waitFor({timeout:30000});await row.click();
    await expect(page.locator('.reading h1')).toHaveText(labels[2]);
    const slot=page.locator('.reading .native-body-slot:not(:has(.native-body-fallback))');await slot.waitFor({timeout:30000});
    const target=await wait(async()=>(await targets(profile)).find(p=>p.url.startsWith('https://mail.invalid/')),'formatted mail');
    bodyBrowser=await chromium.connectOverCDP(target.host);
    const body=await wait(()=>bodyBrowser.contexts()[0].pages().find(p=>p.url()===target.url),'mail page');
    await expect(body.locator('body')).toContainText(labels[3]);await expect(body.locator('table')).toHaveCount(1);
    await wait(()=>body.locator('img').first().evaluate(i=>i.complete&&i.naturalWidth===720),'decoded illustration');
    await page.mouse.move(1570,880);await repaint(page);
    proof.subject=await page.locator('.reading h1').innerText();
    proof.attachmentNames=await page.locator('.file-label > span').allTextContents();
    assert.ok(proof.attachmentNames.includes('Atlas.csv'));
    proof.body=win('body','main');proof.bodyViewport=await body.evaluate(()=>[innerWidth,innerHeight,devicePixelRatio]);
    await body.screenshot({path:join(temp,'body.png')});
    await page.screenshot({path:join(temp,'shell.png')});
    await page.getByRole('option').filter({hasText:labels[15]}).click({modifiers:['Control']});
    const second=page.getByRole('option').filter({hasText:labels[14]});
    await second.click({modifiers:['Control']});
    await expect(page.locator('.reading h1')).toHaveText(labels[14]);
    await expect(page.locator('.reading')).toContainText(routes[lang]);
    await row.click({button:'right',position:{x:22,y:48}});
    await expect(page.getByRole('menuitem',{name:t('pdfMerged',3)})).toBeVisible();
    await finishMenu(page);
    proof.batchMenu=await page.getByRole('menuitem').allTextContents();
    proof.batchRect=await page.getByRole('menu').boundingBox();
    // Ctrl selected the route note. Its plain-text body is painted in the shell.
    await expect(page.locator('.reading')).toContainText(routes[lang]);
    await expect(page.locator('.reading .native-body-slot')).toHaveCount(0);
    proof.batchHasRich=false;
    await page.screenshot({path:join(temp,'batch.png')});
    await page.keyboard.press('Escape');
    await page.locator('[data-folder]').filter({hasText:labels[0]}).last().click({button:'right'});
    await page.getByRole('menuitem',{name:t('exportFolder')}).click();
    const folder=page.getByRole('dialog');
    await expect(folder.getByLabel(t('includeSubfolders'))).not.toBeChecked();
    assert.deepEqual(await folder.getByRole('radio').evaluateAll(rows=>rows.map(r=>r.getAttribute('aria-label'))),['EML','MSG']);
    await expect(folder).toContainText(t('exportCount',labels.length-13));
    proof.folder=await folder.innerText();
    await page.mouse.move(1570,880);await repaint(page);
    await page.screenshot({path:join(temp,'folder.png')});
    await folder.getByRole('button',{name:t('dialogCancel')}).click();
    await page.locator('[data-module=center]').click();
    await expect(page.locator('.ac-list')).toHaveAttribute('aria-rowcount','19');
    await expect(page.locator('.ac-progress')).toContainText('19 / 19');
    await expect(page.locator('.ac-list')).not.toContainText('Panorama.png');
    await page.mouse.move(1570,880);await repaint(page);
    await page.screenshot({path:join(path,'08-attachments.png')});
    await page.locator('.ac-search').fill('*.pdf ; *.png');
    await page.locator('.ac-search').press('Enter');
    await page.locator('[data-type=pdf]').click();
    await page.locator('[data-type=images]').click();
    await page.locator('.ac-bar button[aria-pressed]').first().click();
    await expect(page.locator('.ac-list')).toHaveAttribute('aria-rowcount','8');
    await expect(page.locator('.ac-filters')).toBeVisible();
    await page.mouse.move(1570,880);await repaint(page);
    await page.screenshot({path:join(path,'09-attachment-search.png')});
    await page.locator('.ac-search').clear();await page.locator('.ac-search').press('Enter');
    await page.locator('[data-type=all]').click();
    await page.locator('.ac-bar button[aria-pressed]').first().click();
    await expect(page.locator('.ac-list')).toHaveAttribute('aria-rowcount','19');
    await page.locator('.ac-list').press('Control+a');
    await expect(page.locator('.ac-list input:checked')).toHaveCount(20);
    await page.locator('.ac-bottom .ac-extract').click();
    const options=page.locator('.ac-options');
    await options.getByRole('combobox').first().click();await options.locator('[data-choice="sender"]').click();
    await options.getByRole('combobox').last().click();await options.locator('[data-choice="{subject}_{name}"]').click();
    await options.locator('input[type=checkbox]').first().check();
    await expect(options.locator('.ac-preview')).toContainText('@atlas.example');
    await page.mouse.move(1570,880);await repaint(page);
    await page.screenshot({path:join(path,'10-attachment-save.png')});
    proof.attachmentCenter={total:19,filtered:8,selected:19,query:'*.pdf ; *.png'};
    await page.keyboard.press('Escape');
    await page.locator('[data-module=mail]').click();
    await page.getByRole('option').filter({hasText:labels[14]}).click();
    await expect(page.locator('.reading')).toContainText(routes[lang]);
    await expect(page.locator('.reading .native-body-slot')).toHaveCount(0);
    await page.getByRole('option').filter({hasText:labels[14]}).click({button:'right'});
    await finishMenu(page);
    for(const format of ['EML','MSG','PDF'])
      await expect(page.getByRole('menuitem',{name:t('singleMailAs',format)})).toBeEnabled();
    await page.mouse.move(1570,880);await repaint(page);
    await page.screenshot({path:join(path,'11-save-as.png')});
    await page.keyboard.press('Escape');
    await searchShot(page,t,path);
    await writeFile(join(temp,'proof.json'),JSON.stringify(proof,null,2));
    cmd(process.env.MEDIA_PYTHON,[pyfile('store_media_layers.py'),path]);
    console.log(lang,'captured',proof.subject);
  }catch(e){if(page){console.log('State:',(await page.locator('body').innerText().catch(()=>'' )).slice(0,1800));await page.screenshot({path:join(temp,'failed.png')}).catch(()=>{});}throw e;}
  finally{
    try{dialog('--exit');}catch{}
    await Promise.race([done,delay(1200)]);
    if(app.exitCode===null){app.kill();await done;}
    await bodyBrowser?.close();await browser?.close();
    if(exe.endsWith('store_media_host.exe'))cmd('python',[pyfile('store_media_settings.py'),String(app.pid)]);
  }
}
// A temporary drive gives the native picker short, non-personal paths in every language.
const drive='S:';
const mapping=cmd('subst',[]);
assert.ok(!mapping.toUpperCase().includes(drive+'\\:'),'media drive in use');
cmd('subst',[drive,source]);
try{for(const lang of process.argv.slice(5).length?process.argv.slice(5):languages)await capture(lang,drive+'\\');}
finally{cmd('subst',[drive,'/D']);}
