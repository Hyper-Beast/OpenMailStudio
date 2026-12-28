// Only the local test app's offline WebView and native picker are controlled.
import {spawn,execFileSync} from 'node:child_process';
import {createServer} from 'node:net';
import {resolve,join} from 'node:path';
import {mkdir,readFile,readdir,writeFile} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
const [build,profile]=process.argv.slice(2,4).map(x=>resolve(x));
const restore=process.argv.includes('--restore-columns');
const out=restore?join(profile,'restart'):profile;
await mkdir(out);
const files=[];
for(const k of ['A','B','C']){
  const dir=join(out,k);await mkdir(dir);
  const path=join(dir,k==='C'?'same.ost':'same.pst');
  execFileSync(join(build,'tests/Release/cli_fixture_builder.exe'),[path,...(k==='C'?['--archive','3']:['--center',k])]);
  files.push(path);
}
const server=createServer();
await new Promise(cb=>server.listen(0,'127.0.0.1',cb));
const port=server.address().port,url='http://127.0.0.1:'+port;
await new Promise(cb=>server.close(cb));
const app=spawn(join(build,'Release/openmailstudio-workspace.exe'),[],{stdio:'ignore',env:{...process.env,
 LOCALAPPDATA:profile,TEMP:out,TMP:out,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-port='+port+' --remote-debugging-address=127.0.0.1'}});
const native=(...args)=>execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),...args],{timeout:18000,windowsHide:true});
if(process.env.WORKSPACE_METRICS)spawn('python',[process.env.WORKSPACE_METRICS,String(app.pid)],{stdio:'inherit',windowsHide:true});
let p;
try{
  await expect.poll(async()=>{try{return (await fetch(url+'/json/version')).ok;}catch{return false;}},{timeout:18000}).toBe(true);
  const browser=await chromium.connectOverCDP(url),ctx=browser.contexts()[0];
  p=ctx.pages()[0]||await ctx.waitForEvent('page');
  p.setDefaultTimeout(11000);
  p.on('pageerror',e=>console.log(e.message));
  await expect(p.locator('.launch-actions')).toBeVisible();
  await ctx.setOffline(true);
  const rail=p.locator('[data-workspace=enter]'),sources=p.locator('.multi [data-source]');
  await expect(p.locator('.launch-actions button')).toHaveCount(6);
  await p.locator('.launch-actions').screenshot({path:join(out,'home.png')});
  await p.locator('[data-launch=workspace]').click();
  await expect(rail).toHaveAttribute('aria-pressed','true');
  for(const [i,path] of files.slice(0,2).entries()){
    await p.locator('[data-ws=add]').click();native(path);
    await expect(sources).toHaveCount(i+1);
    await expect(sources.last()).toHaveAttribute('data-state','suspended');
  }
  const search=p.locator('[data-ws=search]'),rows=p.locator('.multi tbody tr');
  await p.screenshot({path:join(out,'ready.png')});
  if(restore||process.argv.includes('--columns')){
    const snapshot=join(profile,'expected-widths.json');
    const widths=restore?JSON.parse(await readFile(snapshot,'utf8')):{};
    async function resize(view,head,delta){
      const handles=p.locator(head+' .splitter');
      await expect(handles).toHaveCount(view==='center'?7:4);
      const values=()=>handles.evaluateAll(nodes=>nodes.map(n=>Number(n.getAttribute('aria-valuenow'))));
      if(restore){
        await expect.poll(values).toEqual(widths[view]);
      }else{
        const expected=await values();
        if(view!=='center'){
          await p.screenshot({path:join(out,view+'-default.png')});
          const fits=await p.locator('.multi-table').evaluate(el=>
            [...el.querySelectorAll('th span,.folder span,.result-date span,.source-label')].every(n=>n.scrollWidth<=n.clientWidth));
          expect(fits).toBe(true);
          console.log(view,'default',expected);
        }
        const box=await handles.first().boundingBox();
        await p.mouse.move(box.x+4,box.y+10);
        await p.mouse.down();
        await p.mouse.move(box.x+4+delta,box.y+10,{steps:6});
        await p.mouse.up();
        expected[0]+=delta;
        for(let i=1;i<expected.length;i++){
          await handles.nth(i).press('ArrowLeft');
          expected[i]=Math.max(Number(await handles.nth(i).getAttribute('aria-valuemin')),expected[i]-16);
        }
        await expect.poll(values).toEqual(expected);
        widths[view]=expected;
      }
      if(view!=='center'){
        const measured=await p.locator(head+' th[data-column]').evaluateAll(cells=>cells.map(c=>c.offsetWidth));
        expect(measured).toEqual(widths[view]);
      }
      console.log(view,restore?'restored':'adjusted',await values());
      await p.screenshot({path:join(out,view+'.png')});
    }
    await p.locator('.multi-query').fill('Recovery');
    await search.click();
    await expect(rows).toHaveCount(100);
    await expect(p.locator('[data-kind=attachments]')).toBeEnabled();
    await resize('mail','.multi thead',36);
    await p.locator('[data-kind=attachments]').click();
    await search.click();
    await expect(rows).toHaveCount(100);
    await expect(p.locator('[data-kind=mail]')).toBeEnabled();
    await resize('attachments','.multi thead',-47);
    await sources.first().locator('.source-name').click();
    await p.locator('[data-module=center]').click();
    await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount','150');
    await resize('center','.ac-head',-25);
    if(!restore)await writeFile(snapshot,JSON.stringify(widths));
    native('--exit');
    await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
    process.exit(0);
  }
  const scopeCount=p.locator('.multi-scope span'),firstMailbox=p.locator('.multi aside input').first();
  await expect(scopeCount).toHaveText('2 / 2');
  await firstMailbox.uncheck();
  await expect(scopeCount).toHaveText('1 / 2');
  await p.locator('.multi aside').screenshot({path:join(out,'scope.png'),animations:'disabled'});
  await firstMailbox.check();
  await expect(scopeCount).toHaveText('2 / 2');
  for(const [key,value] of [['from','Synthetic'],['subject','Recovery']]){
    await p.locator('.multi-add-field').click();
    await p.locator('[data-field='+key+']').click();
    await p.locator('[data-condition='+key+'] input').fill(value);
    await p.locator('.multi h2').first().click();
  }
  await expect(p.locator('.condition-value')).toHaveCount(2);
  await p.screenshot({path:join(out,'conditions.png')});
  await p.locator('.preset-save-trigger').click();
  await expect(p.locator('.preset-preview')).toContainText('Recovery');
  await expect(p.locator('.preset-panel input')).toHaveValue(/Synthetic/);
  await p.screenshot({path:join(out,'save-search.png'),animations:'disabled'});
  await p.keyboard.press('Escape');
  await expect(p.locator('.preset-panel')).toHaveCount(0);
  await p.locator('.multi-reset').click();
  const box=p.locator('.multi-query'),body=p.locator('.multi-body-option input');
  const headerHint=await box.getAttribute('placeholder');
  await body.check();
  await expect(box).not.toHaveAttribute('placeholder',headerHint);
  await p.locator('.multi-field').click();
  await expect(p.getByRole('menuitemradio',{checked:true})).toHaveCount(1);
  await p.screenshot({path:join(out,'fields.png'),animations:'disabled'});
  await p.keyboard.press('Escape');
  await body.uncheck();
  await expect(box).toHaveAttribute('placeholder',headerHint);
  await box.fill('Recovery');
  await p.locator('.multi-field').click();
  await p.locator('[data-field=subject]').click();
  await expect(p.locator('.multi-query')).toHaveValue('Recovery');
  await p.locator('.multi-add-field').click();
  await p.locator('[data-field=from]').click();
  await p.locator('[data-condition=from] input').fill('Synthetic');
  await box.focus();
  await expect(p.locator('[data-condition=from] .condition-value')).toContainText('Synthetic');
  await p.locator('[data-condition=from] .condition-value').click();
  await expect(p.locator('[data-condition=from] input')).toBeFocused();
  await search.click();
  await expect(p.locator('.multi-summary')).toContainText('300',{timeout:15000});
  await p.screenshot({path:join(out,'combined.png')});
  await p.locator('[data-condition=from] .condition-remove').click();
  await p.locator('.multi-field').click();
  await p.locator('[data-field=any]').click();
  await search.click();
  await expect(p.locator('.multi-summary')).toContainText('300',{timeout:15000});
  await p.locator('[data-ws=add]').click();native(files[2]);
  await expect(p.locator('.multi-summary')).toContainText('303',{timeout:15000});
  await expect(scopeCount).toHaveText('3 / 3');
  await expect(rows).toHaveCount(100);
  const list=p.locator('.multi-table'),total=p.locator('.multi-summary strong span');
  await expect(p.locator('.multi .pager')).toHaveCount(0);
  await firstMailbox.uncheck();
  await expect(total).toHaveText('153');
  await sources.nth(1).locator('input').uncheck();
  await expect(rows).toHaveCount(3);
  await sources.last().locator('input').uncheck();
  await expect(total).toHaveText('0');
  await expect(rows).toHaveCount(0);
  for(const source of await sources.all())await source.locator('input').check();
  await expect(total).toHaveText('303');
  await expect(rows).toHaveCount(100);
  await p.screenshot({path:join(out,'mail.png')});
  const metrics=await ctx.newCDPSession(p);
  async function sample(label){
    await metrics.send('HeapProfiler.collectGarbage');
    const heap=await metrics.send('Runtime.getHeapUsage');
    console.log(label,heap.usedSize,'JS bytes',await rows.count(),'rows');
  }
  await sample('initial');
  for(let i=0;i<5;i++){
    await list.evaluate(el=>el.scrollTop=el.scrollHeight);
    await expect(rows.last()).toHaveAttribute('aria-rowindex','304');
    await expect(rows.last()).toBeInViewport();
    await list.evaluate(el=>el.scrollTop=0);
    await expect(rows.first()).toHaveAttribute('aria-rowindex','2');
  }
  await sample('after 5 round trips');
  await list.evaluate(el=>el.scrollTop=64*150);
  const target=p.locator('.multi tr[aria-rowindex="152"]');
  await expect(target).toBeInViewport();
  const top=await list.evaluate(el=>el.scrollTop);
  const preview=ctx.waitForEvent('page',{timeout:15000});
  await target.locator('button.hit').click();
  const message=await preview;
  await expect(message.locator('body')).toContainText('Recovery sample');
  await expect(p.locator('.mail-view')).toHaveCount(0);
  expect(await list.evaluate(el=>el.scrollTop)).toBe(top);
  // The native reader can be destroyed before keyup reaches this WebView.
  await message.keyboard.down('Escape');
  await expect.poll(()=>message.isClosed()).toBeTruthy();
  await p.locator('.multi .arrange-trigger').click();
  await expect(p.getByRole('menuitemradio')).toHaveCount(6);
  await p.screenshot({path:join(out,'sort.png'),animations:'disabled'});
  await p.getByRole('menuitemradio').nth(1).click();
  await expect(rows.first()).toHaveAttribute('aria-rowindex','2');
  expect(await list.evaluate(el=>el.scrollTop)).toBe(0);
  await p.locator('[data-kind=attachments]').click();
  await p.locator('.multi-query').fill('合同*');
  await p.locator('.multi form button').filter({hasText:'PDF'}).click();
  await p.locator('.multi-add-field').click();
  await p.locator('[data-field=subject]').click();
  await p.locator('[data-condition=subject] input').fill('sample 0001');
  await search.click();
  await expect(p.locator('[data-condition=subject] .condition-value')).toContainText('sample 0001');
  await expect(rows).toHaveCount(2);
  expect((await p.locator('.multi thead input').boundingBox()).width).toBeGreaterThanOrEqual(14);
  await p.locator('.multi thead input').click();
  await expect(p.locator('.multi thead input')).toBeChecked();
  await search.click();
  await expect(p.locator('.multi thead input')).toBeChecked();
  await p.locator('.multi .arrange-trigger').click();
  await expect(p.getByRole('menuitemradio')).toHaveCount(7);
  await p.getByRole('menuitemradio').nth(3).click();
  await expect(p.locator('.multi thead input')).toBeChecked();
  const save=p.locator('.multi-summary>button');
  await expect(save).toContainText('2');
  await firstMailbox.uncheck();
  await expect(save).toContainText('1');
  await expect(save).toBeEnabled();
  await firstMailbox.check();
  await expect(save).toContainText('2');
  const dest=join(out,'saved');await mkdir(dest);
  await save.click();native(dest);
  await expect(save).toBeEnabled({timeout:15000});
  const outputs=(await readdir(dest)).filter(n=>n.toLowerCase().endsWith('.pdf'));
  expect((await Promise.all(outputs.map(n=>readFile(join(dest,n),'utf8')))).sort()).toEqual(['A0','B0']);
  await p.screenshot({path:join(out,'attachments.png')});
  await sources.last().locator('.remove').click();
  await expect(sources).toHaveCount(2);
  const reader=ctx.waitForEvent('page',{timeout:15000});
  await rows.last().locator('button.original').click();
  const pop=await reader;
  await expect(pop.locator('body')).toContainText('Recovery sample 0001');
  await expect(p.locator('.mail-view')).toHaveCount(0);
  await expect(rows).toHaveCount(2);
  await pop.keyboard.down('Escape');
  await expect.poll(()=>pop.isClosed()).toBeTruthy();
  await expect(rows).toHaveCount(2);
  await sources.first().locator('.source-name').click();
  await p.locator('.mailbox-menu').click();
  await p.getByRole('menuitem').last().click();
  await expect(rows).toHaveCount(1);
  await expect(sources).toHaveCount(1);
  await expect(save).toContainText('1');
  await p.locator('.multi tbody button.folder').click();
  await expect(save).toBeDisabled();
  await search.click();
  await expect(rows).toHaveCount(1);
  await expect(sources.first()).toHaveAttribute('data-state','complete');
  await expect(save).toContainText('0');
  await p.locator('.multi-reset').click();
  await expect(rows).toHaveCount(0);
  await expect(p.locator('.multi-summary')).toHaveCount(0);
  await expect(scopeCount).toHaveText('1 / 1');
  await firstMailbox.uncheck();
  await firstMailbox.check();
  await expect(rows).toHaveCount(0);
  await p.locator('.multi button.leave').click();
  await expect(p.locator('.launch-actions')).toBeVisible();
  console.log('Native 3 sources, 303 mail, PDF selection, A0/B0 extraction, reader, return, list and foreground close, folder rescan OK');
  native('--exit');
  await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
}catch(e){
  if(p)await p.screenshot({path:join(out,'failed.png'),timeout:3000}).catch(()=>{});
  throw e;
}finally{if(app.exitCode===null)app.kill();}
