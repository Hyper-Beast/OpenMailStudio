import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdir,readdir,readFile,writeFile} from 'node:fs/promises';
import {join,dirname} from 'node:path';
import {fileURLToPath} from 'node:url';
import {expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';

export async function checkInteractions({pid,exe,page,ctx,out,pick,input,until,native}) {
  const t=translate(await page.locator('html').getAttribute('lang')),info={};
  const row=i=>page.locator('[aria-posinset="'+i+'"]'), list=page.locator('.desktop-list'),dock=page.locator('.conversion-dock');
  const control=join(dirname(exe),'openmailstudio-cli.exe');
  const sha=async p=>createHash('sha256').update(await readFile(p)).digest('hex');
  try {
    await expect(page.locator('.launch-actions button')).toHaveCount(6);
    assert.doesNotMatch(await page.locator('[data-launch=openMailFile]').innerText(),/(?:…|\.\.\.)$/);
    await page.screenshot({path:join(out,'start.png')});
    await page.locator('[data-launch=conversion]').click();
    const cv=await until(()=>ctx.pages().find(p=>p.url().endsWith('/convert.html')));
    const wins=JSON.parse(execFileSync('python',[fileURLToPath(new URL('../../tests/tools/workspace_windows.py',import.meta.url)),String(pid)]));
    info.centerDelta=wins.find(w=>w.centerDelta)?.centerDelta;
    assert.ok(info.centerDelta?.every(n=>Math.abs(n)<=1));
    await expect(cv.locator('footer button')).toHaveCount(1);
    await cv.locator('[data-pick=source]').click();native(input('convert.ost'));
    const compatibility=cv.locator('.convert-compatibility input');
    for(const choice of ['enter','escape','close','enable']){
      await compatibility.click();native('--compat-'+choice);
      await expect(compatibility).toBeEnabled();
      await expect(compatibility).toBeChecked({checked:choice==='enable'});
    }
    await compatibility.click();await expect(compatibility).not.toBeChecked();
    const dest=join(out,'converted.pst');
    await cv.locator('[data-pick=output]').click();native(dest);
    await expect(cv.locator('[data-run]')).toBeEnabled();
    await cv.screenshot({path:join(out,'converter.png')});
    native('--minimize-converter');await expect(dock).toBeVisible();
    await pick(input('scale.pst'));await expect(row(1)).toBeVisible();
    await expect(dock).toBeVisible();await dock.click();await expect(dock).toHaveCount(0);
    const srcHash=await sha(input('convert.ost'));await cv.locator('[data-run]').click();
    await expect(cv.locator('[data-run]')).toHaveText(t('stop'));
    await until(async()=>{try{await readdir(dest+'.work');return true;}catch{return false;}});
    await cv.locator('[data-run]').click();await expect(cv.locator('[data-run]')).toHaveText(t('resume'));
    info.stop=await cv.locator('.convert-status').innerText();assert.ok(info.stop.includes(t('stopped')));
    assert.ok(!(await readdir(out)).includes('converted.pst'));
    await cv.locator('[data-run]').click();native('--minimize-converter');
    await expect(dock).toContainText(/\b[1-9]\d?%/,{timeout:30000});
    info.progress=await dock.innerText();await row(2).click();
    await expect(row(2)).toHaveAttribute('aria-selected','true');
    await page.screenshot({path:join(out,'docked.png')});
    await expect(dock).toContainText(t('complete'),{timeout:95000});
    await dock.click();await expect(cv.locator('.convert-status')).toContainText(t('complete'));
    const report=JSON.parse(await readFile(dest+'.report.json'));
    assert.equal(report.status,'complete');assert.equal(report.exit_code,0);assert.equal(report.performance.resumed,true);
    execFileSync(control,['--verify',dest]);assert.equal(await sha(input('convert.ost')),srcHash);
    info.conversion={resumed:true,status:report.status,verified:true};native('--close-converter');
    await page.locator('.mailbox-menu').focus();await page.keyboard.press('Enter');
    await expect(page.getByRole('menuitem').first()).toBeVisible();await page.keyboard.press('Escape');
    await row(1).click();await row(3).click({modifiers:['Control']});
    await expect(list.locator('[aria-selected=true]')).toHaveCount(2);
    await row(3).click({modifiers:['Control']});await expect(list.locator('[aria-selected=true]')).toHaveCount(1);
    await row(1).click();await list.evaluate(el=>el.scrollTop=300*86);
    await row(302).click({modifiers:['Shift']});await row(302).click({button:'right'});
    await expect(page.getByRole('menuitem',{name:t('batchMailAs',302,'EML')})).toBeVisible();
    info.crossPage=302;await page.keyboard.press('Escape');await list.evaluate(el=>el.scrollTop=0);
    await row(2).dblclick();
    const reader=await until(()=>ctx.pages().find(p=>p.url().endsWith('/reader.html')));
    await expect(reader.locator('h1')).toHaveText(await row(2).locator('.row-subject').innerText());
    await reader.locator('body').press('Escape');await expect(row(2)).toHaveAttribute('aria-selected','true');
    info.doubleClick=true;
    // The paging fixture deliberately lacks export properties. Use known mail and attachment controls.
    await pick(input('mail.pst'));await expect(page.locator('.mailbox-name')).toContainText('mail.pst');
    const frozen=await sha(input('mail.pst')),a=2097220,b=2097316;
    const reveal=async id=>{
      const r=page.locator('#m-'+id);
      for(let i=0;i<74;i+=4){
        await list.evaluate(async(el,i)=>{
          el.scrollTop=i*86;
          await new Promise(f=>requestAnimationFrame(()=>requestAnimationFrame(f)));
        },i);
        if(await list.evaluate((el,id)=>{
          const row=el.querySelector('#m-'+id);if(!row)return false;
          const b=row.getBoundingClientRect(),v=el.getBoundingClientRect();
          return b.top>=v.top && b.bottom<=v.bottom;
        },id))return r;
      }
      throw Error('missing fixture '+id);
    };
    await (await reveal(a)).click({button:'right'});await page.getByRole('menuitem',{name:t('singleMailAs','EML')}).click();
    const single=join(out,'single.eml');native(single);await expect.poll(()=>sha(single).catch(()=>'' )).toBeTruthy();
    const dir=join(out,'batch');await mkdir(dir);
    await (await reveal(b)).click({modifiers:['Control']});
    for(const ext of ['eml','msg']) {
      for(let repeat=0;repeat<2;repeat++) {
        await (await reveal(a)).click({button:'right'});
        await page.getByRole('menuitem',{name:t('batchMailAs',2,ext.toUpperCase())}).click();native(dir);
        await expect(page.locator('.file-toast-title').last()).toContainText(t('batchMailResult',repeat?0:2,2),{timeout:15000});
      }
      const files=(await readdir(dir)).filter(f=>f.endsWith('.'+ext));assert.equal(files.length,2);
      for(const id of [a,b]) {
        const path=join(out,id+'.'+ext);execFileSync(control,['--export-'+ext,String(id),'--snapshot',frozen,input('mail.pst'),path]);
        const file=files.find(x=>x.endsWith(' - '+id+'.'+ext));assert.ok(file);
        if(ext==='eml'){
          assert.equal(await sha(join(dir,file)),await sha(path));if(id===a)assert.equal(await sha(single),await sha(path));
        }else execFileSync(process.env.QA_PYTHON||'python',[fileURLToPath(new URL('../../tests/tools/workspace_msg_control.py',import.meta.url)),join(dir,file),path]);
      }
    }
    info.batch={ids:[a,b],equalToCli:true,existingPreserved:true};
  }catch(e){info.error=String(e);info.menus=await page.getByRole('menuitem').allTextContents();
    info.toast=await page.locator('.file-toast-title').allTextContents();
    await page.screenshot({path:join(out,'failure.png')});throw e;}
  finally{await writeFile(join(out,'interactions.json'),JSON.stringify(info,null,2));}
}
