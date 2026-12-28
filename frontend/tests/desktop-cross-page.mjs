// Use a store_media_fixture mailbox with 164 distinct, dated mail subjects QA-mail-001 … 164.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdir,readdir,readFile,stat,writeFile} from 'node:fs/promises';
import {dirname,join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';

export async function checkCrossPage({page,out,pick,input,exe,native}) {
  const source=input('cross-page.pst'),dir=join(out,'batch'),collision=join(out,'collision');
  const t=translate(await page.locator('html').getAttribute('lang'));
  const sha=async p=>createHash('sha256').update(await readFile(p)).digest('hex');
  const stamp=async p=>[await sha(p),String((await stat(p,{bigint:true})).mtimeNs)];
  const receipt={source:await sha(source),host:await sha(exe),results:[]};
  try {
    await mkdir(dir);await mkdir(collision);await pick(source);
    await expect(page.locator('.mailbox-name')).toContainText('cross-page.pst');
    const list=page.locator('.desktop-list'),row=n=>list.locator('[aria-posinset="'+n+'"]');
    const selected=[];
    for(const n of [1,164]){
      await list.evaluate((el,last)=>el.scrollTop=last?el.scrollHeight:0,n===164);
      const r=row(n);await r.click(n===1?{}:{modifiers:['Control']});
      selected.push({row:n,id:Number((await r.getAttribute('id')).slice(2)),subject:await r.locator('.row-subject').innerText()});
    }
    assert.deepEqual(selected.map(x=>x.subject).sort(),['QA-mail-001','QA-mail-164']);
    receipt.selected=selected;
    const start=async(ext,action)=>{
      await row(164).click({button:'right'});
      await page.getByRole('menuitem',{name:t('batchMailAs',2,ext.toUpperCase()),exact:true}).click();
      native(action);
    };
    const result=n=>expect(page.locator('.file-toast-title').last()).toHaveText(t('batchMailResult',n,2),{timeout:20000});
    for(const ext of ['eml','msg']){
      const prior=await readdir(dir);
      await start(ext,'--cancel');await expect(page.locator('.file-toast-title')).toHaveCount(0);
      assert.deepEqual(await readdir(dir),prior);
      await start(ext,dir);await result(2);
      const names=(await readdir(dir)).filter(f=>f.endsWith('.'+ext));assert.equal(names.length,2);
      for(const {id,subject} of selected){
        const file=names.find(f=>f.endsWith(' - '+id+'.'+ext));assert.ok(file?.includes(subject));
        const control=join(out,id+'-control.'+ext);
        execFileSync(join(dirname(exe),'openmailstudio-cli.exe'),['--export-'+ext,String(id),'--snapshot',receipt.source,source,control]);
        if(ext==='eml')assert.equal(await sha(join(dir,file)),await sha(control));
        else execFileSync(process.env.QA_PYTHON||'python',[fileURLToPath(new URL('../../tests/tools/workspace_msg_control.py',import.meta.url)),join(dir,file),control,'--streams-only']);
      }
      const sentinel=join(collision,names[0]);await writeFile(sentinel,'QA existing '+ext,{flag:'wx'});
      const before=await stamp(sentinel);
      await start(ext,collision);await result(1);assert.deepEqual(await stamp(sentinel),before);
      const other=join(collision,names[1]);const second=await stamp(other);
      await start(ext,collision);await result(0);
      assert.deepEqual(await stamp(sentinel),before);assert.deepEqual(await stamp(other),second);
      assert.deepEqual((await readdir(collision)).sort(),(await readdir(dir)).sort());
      receipt.results.push({ext,canceled:true,saved:2,partialCollisionSaved:1,allCollisionsSaved:0,hashAndTimePreserved:true,names});
    }
    assert.equal((await readdir(dir)).length,4);assert.equal(await sha(source),receipt.source);receipt.sourceUnchanged=true;
  }catch(e){receipt.error=String(e);await page.screenshot({path:join(out,'failure.png')}).catch(()=>{});throw e;}
  finally{await writeFile(join(out,'cross-page.json'),JSON.stringify(receipt,null,2));}
}
