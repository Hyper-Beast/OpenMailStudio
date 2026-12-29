// Real child HWND, native pickers and worker. Arguments: preview EXE, generated
// broken.pst, generated bad-item.pst, a new directory for evidence and output,
// and optionally a synthetic OST to exercise live language switching in both windows.
import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {access,copyFile,mkdir,readFile,readdir,writeFile} from 'node:fs/promises';
import {createServer} from 'node:net';
import {dirname,join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
import {languages,names,translate} from '../src/locale.mjs';

// --scan-progress EXE PST EXPECTED_COUNT NEW_EVIDENCE_DIR exercises the whole
// recovery window on a large synthetic PST without saving another mailbox.
const scanOnly=process.argv[2]==='--scan-progress';
const quickOnly=process.argv[2]==='--quick-preview';
const folderOnly=process.argv[2]==='--folder-gate';
// --header-gate EXE fixture.pst fixture.pst NEW_DIR, generated with --export-header 3.
const headerOnly=process.argv[2]==='--header-gate';
// --deep-gate EXE no-bbt.pst example-2013.ost NEW_DIR
const deepOnly=process.argv[2]==='--deep-gate';
// --review-gate EXE generated one-nbt-leaf.pst bad-attachment.pst NEW_DIR
const reviewOnly=process.argv[2]==='--review-gate';
const spaceOnly=process.argv[2]==='--space-gate'; // EXE large-PST new-dir-on-small-volume evidence-dir
const args=process.argv.slice(scanOnly||quickOnly||folderOnly||headerOnly||spaceOnly||deepOnly||reviewOnly?3:2);
const [exe,broken,bad,out,syntheticOst,large]=args.map(p=>resolve(p));
await mkdir(out);
const sha=async p=>createHash('sha256').update(await readFile(p)).digest('hex');
const hashes=scanOnly||quickOnly||spaceOnly?null:await Promise.all([broken,bad].map(sha));
const server=createServer();await new Promise(cb=>server.listen(0,'127.0.0.1',cb));
const endpoint='http://127.0.0.1:'+server.address().port;
await new Promise(cb=>server.close(cb));
const app=spawn(exe,[],{stdio:'ignore',env:{...process.env,LOCALAPPDATA:out,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:
  '--remote-debugging-port='+new URL(endpoint).port+' --remote-debugging-address=127.0.0.1'}});
const native=(...args)=>execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),...args],
  {timeout:18000,windowsHide:true,stdio:'inherit'});
async function main(){try {
  await expect.poll(async()=>{try{return (await fetch(endpoint+'/json/version')).ok;}catch{return false;}},{timeout:20000}).toBe(true);
  const browser=await chromium.connectOverCDP(endpoint),ctx=browser.contexts()[0],home=ctx.pages()[0]||await ctx.waitForEvent('page');
  const launch=home.locator('[data-launch=pst_recovery]'),open=home.locator('[data-launch=openOst]');
  await launch.waitFor();
  if(await home.locator('html').getAttribute('lang')!=='zh-Hans'){
    const initial=await home.locator('html').getAttribute('lang');
    await home.getByRole('button',{name:translate(initial)('language'),exact:true}).click();
    await home.getByRole('menuitemradio',{name:names[languages.indexOf('zh-Hans')],exact:true}).click();
    await expect(home.locator('html')).toHaveAttribute('lang','zh-Hans');
  }
  const lang=await home.locator('html').getAttribute('lang'),t=translate(lang);
  await expect(launch.locator('strong')).toHaveText(t('pst_recovery'));
  await home.locator('.launch-actions').screenshot({path:join(out,'home-tools.png')});
  const windowAfter=async (act,page='recovery')=>{
    const ready=ctx.waitForEvent('page');await act();const w=await ready;
    await w.waitForURL('**/'+page+'.html');return w;
  };
  const button=(p,key)=>p.getByRole('button',{name:t(key),exact:true});
  const banner=home.locator('.index-preview');
  if(headerOnly){
    await open.click();native(broken);
    await home.locator('[data-folder]').filter({hasText:'Contracts'}).filter({has:home.getByText('3',{exact:true})}).click();
    const middle=home.locator('.desktop-list [aria-posinset="2"]');
    await middle.click();await home.keyboard.press('Control+a');
    await middle.click({button:'right'});
    const dest=join(out,'selected');await mkdir(dest);
    await home.getByRole('menuitem',{name:t('batchMailAs',3,'EML'),exact:true}).click();native(dest);
    await expect(home.locator('.file-toast-title')).toContainText(t('batchMailResult',3,3));
    await expect(home.locator('.batch-result section')).toHaveCount(0);
    await home.locator('.batch-notes>summary').click();
    await home.getByText(t('mailDisplayNameCleaned'),{exact:false}).click();
    const cleaned=home.locator('.batch-notes li:visible');
    await expect(cleaned).toHaveCount(1);
    await expect(cleaned).toContainText('Recovery sample B');
    await expect(cleaned).toContainText('ID '+(await middle.getAttribute('id')).slice(2));
    await home.locator('.file-toast').screenshot({path:join(out,'selected-result.png'),animations:'disabled'});
    const files=await readdir(dest);
    assert.equal(files.length,3);
    for(const letter of ['A','B','C']){
      const file=files.find(s=>s.includes('sample '+letter)&&s.endsWith('.eml'));
      assert.ok(file);
      const body=await readFile(join(dest,file),'utf8');
      assert.equal(body.includes('X-OPENMAILSTUDIO-Export-Notice: eml_export.display_name_cleaned'),letter==='B');
      assert.ok(body.includes('From: =?UTF-8?B?U3ludGhldGljIHNlbmRlcg==?='));
    }
    assert.equal(await sha(broken),hashes[0]);
    console.log('PASS: all three EMLs saved, only B reported a normalized sender, original PST unchanged.');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);return;
  }
  if(folderOnly){
    await open.click();native(broken);
    await home.locator('[data-folder]').filter({hasText:'Contracts'}).filter({has:home.getByText('3',{exact:true})}).click({button:'right'});
    await home.getByRole('menuitem',{name:t('exportFolder')}).click();
    const modal=home.getByRole('dialog');
    await expect(modal).toContainText(t('exportCount',3));
    await modal.getByRole('radio',{name:'MSG',exact:true}).check();
    const dest=join(out,'exported');await mkdir(dest);
    await button(modal,'pickExportFolder').click();native(dest);
    await expect(home.locator('.file-toast-title')).toContainText(t('batchMailResult',2,3));
    const files=await readdir(join(dest,'Contracts'));
    assert.equal(files.length,2);assert.ok(files.some(s=>s.includes('sample A')&&s.endsWith('.msg')));assert.ok(files.some(s=>s.includes('sample C')&&s.endsWith('.msg')));
    const logs=(await readdir(dest)).filter(s=>s.endsWith('.txt'));assert.equal(logs.length,1);
    const lines=(await readFile(join(dest,logs[0]),'utf8')).trim().split(/\r?\n/);
    assert.equal(lines.length,2);assert.match(lines[1],/^Contracts\tRecovery sample B\t\d+\tcandidate\.class$/);
    await expect(home.locator('.file-toast-body')).toContainText(logs[0]);
    const failed=home.locator('.batch-result section li');
    await expect(failed).toHaveCount(1);
    await expect(failed).toContainText('Recovery sample B');
    await expect(failed).toContainText('ID '+lines[1].split('\t')[2]);
    await expect(home.locator('.batch-reason')).toContainText(t('batchUnsupported'));
    await expect(failed).toBeInViewport();
    await home.screenshot({path:join(out,'mixed-msg.png'),animations:'disabled'});
    await home.locator('.file-toast').screenshot({path:join(out,'export-result.png'),animations:'disabled'});
    assert.equal(await sha(broken),hashes[0]);
    console.log('PASS: native context menu saved both supported MSGs, and reported exactly the unsupported message B.');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);return;
  }
  if(quickOnly){
    await open.click();const start=Date.now();native(broken);
    const count=Number(args[2]).toLocaleString(lang);
    await expect(banner).toContainText(t('previewFound',count),{timeout:600000});
    const foundSeconds=(Date.now()-start)/1000;
    await expect(home.getByRole('alertdialog')).toHaveCount(0);
    await banner.locator('summary').click();await expect(banner).toContainText(t('indexFindings',1,0,0));
    await expect(home.locator('.desktop-list').getByRole('option').first()).toBeVisible();
    await home.locator('.desktop-list').getByRole('option').first().click();
    await expect(home.locator('.reading h1')).not.toBeEmpty();
    const readSeconds=(Date.now()-start)/1000;
    await home.screenshot({path:join(out,'index-preview.png')});
    console.log('Found',args[2],'in',foundSeconds,'seconds; first message visible at',readSeconds, 'seconds.');
    const w=await windowAfter(()=>button(banner,'repairPreview').click());
    await expect(w.locator('[data-pick=pst]')).toContainText(broken);
    await expect(w.getByRole('progressbar')).toBeVisible();
    await expect(w.locator('.recovery-results dd')).toHaveText([count,'0','0'],{timeout:600000});
    await expect(button(w,'previewRecovery')).toHaveCount(0);
    await expect(button(w,'rebuildPst')).toBeEnabled();
    await w.screenshot({path:join(out,'verified.png')});
    await writeFile(join(out,'timing.json'),JSON.stringify({foundSeconds,readSeconds,count:args[2]}));
    console.log('PASS: normal open, diagnostic, read-only mailbox, explicit repair and full check.');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);return;
  }
  const w=await windowAfter(()=>launch.click());
  const titles=JSON.parse(execFileSync('python',[fileURLToPath(new URL('../../tests/tools/workspace_windows.py',import.meta.url)),String(app.pid)]));
  assert.ok(titles.some(win=>win.reader && win.title==='OpenMailStudio · '+t('pst_recovery')),JSON.stringify(titles));
  const scan=button(w,'startRecovery'),pick=w.locator('[data-pick=pst]');
  if(reviewOnly){
    const review=w.locator('.recovery-review');
    await pick.click();native(broken);
    await w.getByRole('radio',{name:t('deepMode')}).check();await scan.click();
    await expect(w.locator('.recovery-results dd').first()).toHaveText('24');
    await review.locator('summary').click();
    await expect(review.locator('li')).toHaveCount(12);
    await expect(review).toContainText(t('reviewIndex'));
    await button(review,'next').click();
    await expect(review.locator('li')).toHaveCount(3);
    await expect(review).toContainText('Recovery sample');
    await expect(button(review,'next')).toBeDisabled();
    const aboveFooter=async()=>expect.poll(()=>review.evaluate(e=>
      e.querySelector('li').getBoundingClientRect().bottom <=
      document.querySelector('.recovery-page footer').getBoundingClientRect().top)).toBe(true);
    await aboveFooter();
    await w.screenshot({path:join(out,'second-page.png')});
    await pick.click();native(bad);await expect(pick).toContainText(bad);
    await expect(review).toHaveCount(0);
    await scan.click();await review.locator('summary').click();
    await expect(review.locator('li')).toHaveCount(1);
    await expect(review).toContainText(t('reviewBit'));
    await expect(review).toContainText('Recovery sample');
    await aboveFooter();
    await w.screenshot({path:join(out,'correction.png')});
    assert.deepEqual(await Promise.all([broken,bad].map(sha)),hashes);
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
    console.log('PASS native review paging, replacement, correction and source checks');return;
  }
  if(deepOnly){
    await pick.click();native(broken);
    const mode=key=>w.getByRole('radio',{name:t(key)});
    await expect(mode('strictMode')).toBeChecked();
    await mode('deepMode').check();await scan.click();
    const count=w.locator('.recovery-results dd').first();
    await expect(count).toHaveText('24');
    await pick.click();native(bad);await expect(pick).toContainText(bad);
    await expect(mode('strictMode')).toBeDisabled();
    await mode('deletedMode').check();await scan.click();
    await expect(count).toHaveText('4');
    await w.getByRole('checkbox',{name:t('keepBody')}).check();
    await scan.click();await expect(count).toHaveText('5');
    await w.screenshot({path:join(out,'deleted.png'),fullPage:true});
    await button(w,'previewRecovery').click();
    await expect(w.locator('[data-folder]').filter({hasText:'Possibly deleted'}).first()).toBeVisible();
    await button(w,'scanResults').click();
    await button(w,'rebuildPst').click();native(join(out,'deleted.pst'));
    await expect(w.getByRole('alertdialog',{name:t('rebuiltPst')})).toBeVisible();
    await button(w,'notNow').click();
    assert.deepEqual(await Promise.all([broken,bad].map(sha)),hashes);
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
    console.log('PASS: native scan, switch modes, preview, save and source checks.');return;
  }
  if(spaceOnly){
    await pick.click();native(broken);await scan.click();
    await expect(button(w,'rebuildPst')).toBeEnabled({timeout:600000});
    await mkdir(bad);
    const target=join(bad,'tested.pst');
    await button(w,'rebuildPst').click();native(target);
    const warning=w.getByRole('alertdialog',{name:t('spaceWarning')});
    await expect(warning).toContainText(target);
    await expect(warning).toContainText('GiB');
    await expect(button(warning,'dialogCancel')).toBeFocused();
    console.log(await warning.innerText());await warning.screenshot({path:join(out,'low-space.png')});
    await button(warning,'dialogCancel').click();
    await expect(button(w,'rebuildPst')).toBeEnabled();assert.deepEqual(await readdir(bad),[]);
    // Exercise the explicit retry without filling the real volume. A file
    // newly created by another program must still be protected on retry.
    await button(w,'rebuildPst').click();native(target);await expect(warning).toBeVisible();
    await writeFile(target,'existing file',{flag:'wx'});
    await button(warning,'trySave').click();await expect(warning).toHaveCount(0);
    await expect(w.getByRole('alert')).toBeVisible();
    assert.equal(await readFile(target,'utf8'),'existing file');
    assert.deepEqual(await readdir(bad),['tested.pst']);
    console.log('PASS: real target estimate, default cancel with no files; explicit retry respects a new destination collision.');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);return;
  }
  if(scanOnly){
    await pick.click();native(broken);await expect(pick).toContainText(broken);
    await w.evaluate(()=>{
      window.scanEvidence=[];
      new MutationObserver(()=>{
        const bar=document.querySelector('.convert-status [role=progressbar]');if(!bar)return;
        const record={value:bar.hasAttribute('aria-valuenow')?Number(bar.ariaValueNow):null,max:Number(bar.ariaValueMax),
          stage:bar.closest('section').querySelector('strong').textContent};
        const last=window.scanEvidence.at(-1);
        if(!last||last.value!==record.value||last.stage!==record.stage)window.scanEvidence.push(record);
      }).observe(document.body,{subtree:true,childList:true,characterData:true,attributes:true});
    });
    await scan.click();
    const bar=w.getByRole('progressbar');
    await expect(bar).toBeVisible();
    await expect.poll(()=>bar.getAttribute('aria-valuenow').then(v=>v===null?-1:Number(v)),{timeout:600000}).toBeGreaterThan(62);
    await w.screenshot({path:join(out,'scanning.png')});
    await expect(w.locator('.recovery-results dd')).toHaveText([Number(args[2]).toLocaleString(lang),'0','0'],{timeout:600000});
    const records=await w.evaluate(()=>window.scanEvidence);
    await writeFile(join(out,'progress.json'),JSON.stringify(records,null,2));
    assert.ok(records.every((r,i)=>r.max===100&&r.value!==null&&(!i||r.value>=records[i-1].value)));
    assert.deepEqual([...new Set(records.map(r=>Number(r.stage.split('/')[0])))],[1,2,3,4,5]);
    for(const stage of [1,2,4,5])assert.ok(new Set(records.filter(r=>r.stage.startsWith(stage+'/')).map(r=>r.value)).size>1);
    await expect(button(w,'rebuildPst')).toBeEnabled();
    await w.screenshot({path:join(out,'results.png')});
    console.log('PASS: five measured phases, no indeterminate or backward progress;',records.length,'updates;',args[2],'confirmed messages.');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
    return;
  }
  await expect(scan).toBeDisabled();
  await pick.click();native('--cancel');await expect(pick).toBeEnabled();await expect(scan).toBeDisabled();
  await pick.click();native(broken);await expect(pick).toContainText(broken);
  await expect(scan).toBeEnabled();await expect(w.locator('.recovery-results')).toHaveCount(0);
  await scan.click();await expect(w.locator('.recovery-results dd')).toHaveText(['3','0','0']);
  await expect(w.getByText(t('recoverySourceHint'))).toBeVisible();
  await button(w,'previewRecovery').click();
  await expect(w.locator('.recovery-preview > header strong')).toHaveText(t('recoverySourceName','broken.pst'));
  const rows=w.locator('.desktop-list').getByRole('option');
  await expect(rows).toHaveCount(3);
  await rows.first().click();await expect(w.locator('.reading h1')).toContainText('Recovery');
  await w.locator('.reading').getByRole('button',{name:t('saveMail'),exact:true}).click();
  await w.getByRole('menuitem',{name:t('saveEml')}).click();const eml=join(out,'message.eml');native(eml);
  await expect.poll(async()=>{try{return (await readFile(eml)).length;}catch{return 0;}}).toBeGreaterThan(0);
  await button(w,'scanResults').click();
  if(syntheticOst) {
    const cv=await windowAfter(()=>home.locator('[data-launch=conversion]').click(),'convert');
    const destination=join(out,'converted.pst');
    const source=join(out,'归档.2025.ost');await copyFile(syntheticOst,source);
    await cv.locator('[data-pick=source]').click();native(source);
    await cv.locator('[data-pick=output]').click();native(destination,'归档.2025_recovery.pst');
    await cv.locator('[data-pick=output]').click();native(destination,'converted.pst');
    const switchTo=async (from,to)=>{
      await home.getByRole('button',{name:translate(from)('language'),exact:true}).click();
      await home.getByRole('menuitemradio',{name:names[languages.indexOf(to)],exact:true}).click();
      await expect(home.locator('html')).toHaveAttribute('lang',to);
    };
    for(const [from,to] of [[lang,lang==='en'?'zh-Hans':'en'],[lang==='en'?'zh-Hans':'en',lang]]) {
      await switchTo(from,to);
      await expect(cv.locator('[data-run]')).toHaveText(translate(to)('start'));
      await expect(cv.locator('[data-run]')).toBeEnabled();
      await expect(cv.locator('[data-pick=source] strong')).toHaveText(source);
      await expect(cv.locator('[data-pick=output] strong')).toHaveText(destination);
      await expect(w.getByRole('heading',{name:translate(to)('scanResults')})).toBeVisible();
      await expect(w.locator('.recovery-results dd')).toHaveText(['3','0','0']);
      await expect(pick).toContainText(broken);
      const windows=JSON.parse(execFileSync('python',[fileURLToPath(new URL('../../tests/tools/workspace_windows.py',import.meta.url)),String(app.pid)]));
      assert.ok(windows.some(win=>win.reader && win.title==='OpenMailStudio · '+translate(to)('pst_recovery')));
    }
    const closed=cv.waitForEvent('close');native('--close-converter');await closed;
    console.log('PASS: both open tool windows relabel immediately; recovery counts, native title and chosen conversion paths verified.');
  }
  const prompt=home.getByRole('alertdialog');
  const conflicting=join(dirname(bad),'versions.pst');
  if(await access(conflicting).then(()=>true,()=>false)){
    await open.click();native(conflicting);await expect(prompt).toContainText('versions.pst');
    await button(prompt,'dialogCancel').click();await expect(prompt).toHaveCount(0);
    await expect(pick).toContainText(broken);
  }
  await open.click();native(bad);
  await expect(banner).toContainText(t('previewFound','3'));await expect(prompt).toHaveCount(0);
  await banner.locator('summary').click();await expect(banner).toContainText(t('indexFindings',1,0,0));
  await expect(banner.locator('code')).not.toBeEmpty();
  await expect(home.locator('.desktop-list').getByRole('option')).toHaveCount(3);
  await expect(pick).toContainText(broken);
  await home.screenshot({path:join(out,'preview-detail.png')});
  await button(banner,'repairPreview').click();await expect(pick).toContainText(bad);
  assert.equal(ctx.pages().filter(p=>p.url().endsWith('/recovery.html')).length,1);
  await expect(w.locator('.recovery-results dd')).toHaveText(['2','0','1']);
  await expect(button(w,'previewRecovery')).toHaveCount(0);
  await expect(w.getByText(t('recoverySourceHint'))).toHaveCount(0);
  await w.screenshot({path:join(out,'recovery-results.png')});
  const save=button(w,'rebuildPst'),target=join(out,'recovered.pst'),first=join(out,'first.pst');
  const done=w.getByRole('alertdialog',{name:t('rebuiltPst')});
  await save.click();native('--cancel');await expect(save).toBeEnabled();await expect(done).toHaveCount(0);
  await save.click();native(first,'bad-item_recovery.pst');await expect(done).toContainText(first);
  await expect(button(done,'notNow')).toBeFocused();await button(done,'notNow').click();
  await expect(done).toHaveCount(0);await expect(home.locator('.mailbox-name')).toContainText('bad-item.pst');
  // Collision: publication fails and must not offer the previously saved file.
  const firstHash=await sha(first);
  await save.click();native(first);await expect(w.getByRole('alert')).toBeVisible();await expect(done).toHaveCount(0);
  assert.equal(await sha(first),firstHash);
  await save.click();native(target);await expect(done).toContainText(target);
  await done.screenshot({path:join(out,'open-rebuilt.png')});
  await button(done,'viewRebuilt').click();await expect(home.locator('.mailbox-name')).toContainText('recovered.pst');
  await expect(banner).toHaveCount(0);
  await expect(home.locator('.desktop-list').getByRole('option')).toHaveCount(2);
  if (large) {
    const original=await sha(large),partial=join(out,'canceled.pst'),complete=join(out,'large-recovered.pst');
    await pick.click();native(large);await scan.click();await expect(save).toBeEnabled();
    const bar=w.getByRole('progressbar',{name:t('savingRecovery')});
    for(const dest of [partial,complete]){
      await save.click();native(dest);
      await expect(bar).toHaveAttribute('aria-valuemax','1199');
      await expect.poll(()=>bar.getAttribute('aria-valuenow').then(Number)).toBeGreaterThan(0);
      if(dest===partial){
        await button(w,'dialogCancel').click();await expect(bar).toHaveCount(0);await expect(done).toHaveCount(0);
      }else{
        await w.screenshot({path:join(out,'save-progress.png')});
        await expect(w.getByRole('status').getByText(t('recoveryFinalizing'),{exact:true})).toBeVisible({timeout:60000});
        await expect(done).toContainText(complete,{timeout:60000});
        await expect(bar).toHaveCount(0);await button(done,'notNow').click();
      }
    }
    await assert.rejects(access(partial),{code:'ENOENT'});
    assert.equal(await sha(large),original);
    console.log('PASS: live PST save counter, cancel without output, successful retry and finalization.');
  }
  const closed=w.waitForEvent('close');native('--close-titled','OpenMailStudio · '+t('pst_recovery'));await closed;
  await expect(home.locator('.reading h1')).toContainText('Recovery');
  assert.deepEqual(await Promise.all([broken,bad].map(sha)),hashes);
  await home.locator('.mailbox-menu').click();await home.getByRole('menuitem',{name:t('viewer_close_mailbox')}).click();
  await windowAfter(()=>launch.click());native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
  console.log('PASS: preview 3, explain damage, verify 2, save and reopen 2, unchanged source hashes.');
}finally{if(app.exitCode===null)app.kill();}}
await main();
