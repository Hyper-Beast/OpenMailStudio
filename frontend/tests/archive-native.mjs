// Isolated offline QA of the preview binary and its own native dialogs.
import {spawn,execFileSync} from 'node:child_process';
import {createServer} from 'node:net';
import {resolve,join} from 'node:path';
import {mkdir,readFile,readdir} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
import {archiveStrings as words} from '../src/archiveStrings.mjs';
import {languages,translate} from '../src/locale.mjs';
const [exe,corpus,out,deep,uncached]=process.argv.slice(2).map(x=>resolve(x));
await mkdir(out);
const server=createServer();
await new Promise(cb=>server.listen(0,'127.0.0.1',cb));
const port=server.address().port,url='http://127.0.0.1:'+port;
await new Promise(cb=>server.close(cb));
const app=spawn(exe,[],{stdio:'ignore',env:{...process.env,LOCALAPPDATA:out,TEMP:out,TMP:out,
 WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-port='+port+' --remote-debugging-address=127.0.0.1'}});
const native=(...args)=>execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),...args],{timeout:18000,windowsHide:true});
try{
  await expect.poll(async()=>{try{return (await fetch(url+'/json/version')).ok;}catch{return false;}},{timeout:18000}).toBe(true);
  const browser=await chromium.connectOverCDP(url),ctx=browser.contexts()[0],p=ctx.pages()[0]||await ctx.waitForEvent('page');
  p.setDefaultTimeout(11000);
  p.on('pageerror',e=>console.log(e.message));
  await expect(p.locator('.launch-actions')).toBeVisible();
  await ctx.setOffline(true);
  const lang=languages.indexOf(await p.locator('html').getAttribute('lang'));
  const t=k=>words[k][lang];
  const button=k=>p.getByRole('button',{name:t(k),exact:true});
  const panel=p.locator('dialog.archive');
  const shot=async name=>p.screenshot({path:join(out,name+'.png')});
  await shot('home');
  const choose=async(k,path)=>{
    await panel.getByRole('button',{name:t(k)}).click();
    native(path);
    await expect(panel.locator('fieldset')).not.toHaveAttribute('disabled','',{timeout:20000});
    await expect(panel.locator('fieldset')).toContainText(path.split('\\').pop());
  };
  const year=new Date('2023-12-31T23:59:59Z').getFullYear();
  for(const [kind,inputs,count] of [['split',['a'],year===2024?2:1],['merge',['a','b'],5],['select',['o'],3]]){
    await button('title').click();
    await expect(panel).toBeVisible();
    if(kind!=='split')await button(kind).click();
    await shot(kind+'-settings');
    for(const src of inputs)await choose('source',join(corpus,src,src==='o'?'same.ost':'same.pst'));
    await shot(kind+'-sources');
    if(kind==='select'){
      const hide=panel.getByLabel(t('hideEmpty'));
      await expect(hide).toBeChecked();
      await expect(panel.locator('section input')).toHaveCount(1);
      await panel.locator('section input').check();
      await hide.uncheck();
      await expect(panel.locator('section input')).toHaveCount(6);
      await expect(panel.locator('section')).toContainText('Empty');
      await hide.check();
      await expect(panel.locator('section input')).toBeChecked();
      if(deep){
        await choose('output',join(out,'boundary.pst'));
        const boundary=new Date('2023-12-31T23:59:59Z');
        const localDay=[year,boundary.getMonth()+1,boundary.getDate()].map(n=>String(n).padStart(2,'0')).join('-');
        const fields=panel.locator('input[type=date]');
        await fields.first().fill(localDay);
        await fields.last().fill(localDay);
        await panel.getByLabel(t('keyword'),{exact:true}).fill('sample A');
        await button('preview').click();
        await expect(button('execute')).toBeEnabled({timeout:18000});
        await expect(panel.locator('.archive-stats b').first()).toHaveText('1');
        await panel.screenshot({path:join(out,'boundary-plan.png'),scale:'css'});
        await button('edit').click();
        await fields.first().fill('');
        await fields.last().fill('');
        await panel.getByLabel(t('keyword'),{exact:true}).fill('');
        await choose('source',deep);
        if(process.env.ARCHIVE_TIMINGS){
          await hide.uncheck();
          const timing=await panel.evaluate(async panel=>{
            const list=panel.querySelector('section'),box=list.querySelector('input');
            const query=panel.querySelector('.archive-filters input:not([type=checkbox])');
            const change=Object.getOwnPropertyDescriptor(HTMLInputElement.prototype,'value').set;
            const frame=()=>new Promise(resolve=>requestAnimationFrame(resolve));
            const measure=async fn=>{
              const work=[],frames=[];
              for(let i=0;i<36;i++){
                await frame();
                const start=performance.now();
                fn(i);
                await Promise.resolve();
                void list.offsetHeight;
                const end=performance.now();
                await frame();
                if(i>=4){work.push(end-start);frames.push(performance.now()-start);}
              }
              const stats=values=>values.sort((a,b)=>a-b).filter((_,i)=>i===15||i===30).map(n=>+n.toFixed(2));
              return {handlerLayoutMs:stats(work),nextFrameMs:stats(frames)};
            };
            const run=async()=>({
              check:await measure(()=>box.click()),
              type:await measure(i=>{change.call(query,i%2?'':'abc');query.dispatchEvent(new Event('input',{bubbles:true}));}),
              scroll:await measure(i=>{list.scrollTop=i%2?0:100;})
            });
            const result={rows:list.querySelectorAll('input').length,width:innerWidth,dpr:devicePixelRatio,
              scrollRange:list.scrollHeight-list.clientHeight,baseline:await run()};
            if(getComputedStyle(panel,'::backdrop').backdropFilter!=='none'){
              const style=document.createElement('style');
              style.textContent='dialog.archive::backdrop {backdrop-filter:none}';
              document.head.append(style);
              result.noBlur=await run();
              style.remove();
            }
            return result;
          });
          console.log('TIMINGS median,p95',JSON.stringify(timing));
          await hide.check();
        }
        const rows=panel.locator('section label');
        await expect(rows).toHaveCount(3);
        await expect(rows.last().locator('strong')).toHaveText('已处理工单');
        await expect(rows.last()).toContainText('华东区域 / 年度归档');
        await rows.first().locator('input').check();
        await shot('select-deep');
        await panel.screenshot({path:join(out,'select-panel.png'),scale:'css'});
        const keyword=panel.getByLabel(t('keyword'),{exact:true});
        await expect(panel).toContainText(t('keywordScope'));
        await panel.getByLabel(t('sender'),{exact:true}).fill('anonymous@');
        await keyword.fill('AAAAAA');
        await panel.getByLabel(t('body'),{exact:true}).check();
        await expect(panel).toContainText(t('keywordBodyScope'));
        const dates=panel.locator('input[type=date]');
        await dates.first().fill('2024-01-01');
        await dates.last().fill('2024-02-29');
        await dates.last().blur();
        await expect(panel.locator('.archive-date span')).toHaveCount(2);
        await panel.screenshot({path:join(out,'select-body.png'),scale:'css'});
        await dates.first().fill('');
        await dates.last().fill('');
      }
    }
    await choose('output',join(out,kind+'.pst'));
    await button('preview').click();
    await expect(button('execute')).toBeEnabled({timeout:18000});
    if(kind==='split')await expect(panel.locator('.archive-volume bdi')).toHaveText(
      [...new Set([year,2024,'undated'])].map(label=>'split-'+label+'.pst'));
    if(kind!=='merge'){
      const clock=panel.locator('.archive-caption small').filter({hasText:t('localTime')});
      await expect(clock).toHaveAttribute('data-hint',/\S/);
      console.log('timeZone',await clock.getAttribute('data-hint'));
    }
    await shot(kind+'-plan');
    await button('execute').click();
    await expect(panel.locator('article')).toContainText(t('done'),{timeout:18000});
    await shot(kind+'-done');
    const report=JSON.parse(await readFile(join(out,kind+(kind==='split'?'-'+year:'')+'.pst.report.json'),'utf8'));
    expect(report.converted_normal).toBe(count);
    console.log(kind,report.status,report.converted_normal);
    await panel.locator('header button').click();
  }
  if(uncached){
    await button('title').click();
    await button('select').click();
    await choose('source',uncached);
    await choose('output',join(out,'confirmed.pst'));
    await panel.locator('section input').first().check();
    await panel.getByLabel(t('keyword'),{exact:true}).fill('AAAAAA');
    await panel.getByLabel(t('body'),{exact:true}).check();
    await button('preview').click();
    await expect(panel.getByRole('alert')).toContainText(t('searchWarning').replace('{n}','1'));
    await expect(button('execute')).toBeDisabled();
    await panel.screenshot({path:join(out,'confirm-search.png'),scale:'css'});
    await panel.getByLabel(t('confirmedOnly'),{exact:true}).check();
    await button('execute').click();
    await expect(panel.locator('article')).toContainText(t('done'),{timeout:18000});
    const report=JSON.parse(await readFile(join(out,'confirmed.pst.report.json'),'utf8'));
    expect(report.converted_normal).toBe(2);
    console.log('confirmed matches',report.converted_normal);
    await panel.locator('header button').click();
  }
  const open=p.locator('[data-launch=openOst]').click();
  await new Promise(r=>setTimeout(r,300));
  native(join(corpus,'a','same.pst'));
  await open;
  const times=p.locator('.desktop-list .row-top time');
  await expect(times).toHaveCount(3);
  const dates=await times.allTextContents();
  for(const iso of ['2023-12-31T23:59:59Z','2024-02-29T00:00:00Z']){
    const d=new Date(iso),opts={month:'short',day:'numeric'};
    if(d.getFullYear()!==new Date().getFullYear())opts.year='numeric';
    expect(dates).toContain(d.toLocaleDateString(languages[lang],opts));
  }
  console.log('viewer',dates);
  await shot('viewer-dates');
  await p.locator('[data-folder]').filter({hasText:'M7 synthetic corpus'}).click({button:'right'});
  const ui=translate(languages[lang]);
  await p.getByRole('menuitem',{name:ui('exportFolder')}).click();
  const modal=p.locator('dialog.folder-export');
  await expect(modal).toBeVisible();
  await expect(modal.getByRole('radio')).toHaveCount(2);
  await modal.getByRole('radio',{name:'MSG',exact:true}).check();
  await modal.screenshot({path:join(out,'folder-export.png')});
  await p.keyboard.press('Escape');
  await expect(modal).toHaveCount(0);
  await p.locator('.mailbox-menu').click();
  await p.getByRole('menuitem',{name:ui('showAllOstFolders')}).click();
  await p.locator('[data-folder]').filter({hasText:'Top of Personal Folders'}).click({button:'right'});
  await p.getByRole('menuitem',{name:ui('exportFolder')}).click();
  const save=modal.getByRole('button',{name:ui('pickExportFolder')});
  await expect(save).toBeDisabled();
  await expect(modal).toContainText(ui('childMailCount',3));
  await modal.screenshot({path:join(out,'folder-parent.png')});
  await modal.getByRole('checkbox').check();
  await expect(save).toBeEnabled();
  await expect(modal).toContainText(ui('exportCount',3));
  await modal.screenshot({path:join(out,'folder-children.png')});
  const dest=join(out,'exported');
  await mkdir(dest);
  await save.click();
  native(dest);
  // C has no submission time. A standalone EML requires a real Date header.
  await expect(p.locator('.file-toast-title')).toContainText(ui('batchMailResult',2,3));
  const files=await readdir(join(dest,'Top of Personal Folders','M7 synthetic corpus'));
  expect(files).toHaveLength(2);
  for(const letter of ['A','B'])expect(files.some(f=>f.includes('sample '+letter)&&f.endsWith('.eml'))).toBe(true);
  const logs=(await readdir(dest)).filter(name=>name.endsWith('.txt'));
  expect(logs).toHaveLength(1);
  const lines=(await readFile(join(dest,logs[0]),'utf8')).trim().split(/\r?\n/);
  expect(lines).toHaveLength(2);
  expect(lines[1]).toMatch(/\tRecovery sample C\t\d+\teml_export\.date$/);
  console.log('EML export',files.length,'and undated C reported');
  native('--exit');
  await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
}finally{if(app.exitCode===null)app.kill();}
