// Called with a live workspace test context backed by the real Release executable.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {join} from 'node:path';
import {writeFile} from 'node:fs/promises';
import {languages,names,translate} from '../src/locale.mjs';

export async function checkBrand({pid,page,ctx,out,pick,input,until,paint,before}){
  const native=(...size)=>JSON.parse(execFileSync('python',[fileURLToPath(new URL('../../../tests/tools/workspace_windows.py',import.meta.url)),String(pid),...size.map(String)],{windowsHide:true}));
  const brand='OpenMailStudio';
  const record={main:native(),languages:[],readers:[]};
  try{
    const lang=await page.locator('html').getAttribute('lang');let t=translate(lang);
    record.entry=await page.locator('.about-trigger').count();await page.screenshot({path:join(out,'start.png')});
    if(!before){
      assert.deepEqual(record.main.map(w=>[w.title,w.large,w.small]),[[brand,true,true]]);
      assert.equal(record.entry,1);
    }
    await pick(input('mail.pst'));
    await page.locator('.reading h1').waitFor();const selected=await page.locator('.desktop-list [aria-selected=true]').getAttribute('id');
    const read=async kind=>{
      const p=await until(()=>ctx.pages().find(p=>p.url().endsWith('/reader.html')));
      const heading=await p.locator('h1').innerText();
      await paint(p);
      const filename=kind==='mailbox'?'mail.pst':'single.'+kind;
      const info=before?native().find(w=>w.reader):await until(()=>native().find(w=>w.reader&&w.title===filename));
      assert.ok(info?.large&&info?.small);record.readers.push({kind,heading,...info});
      if(kind==='eml')await p.screenshot({path:join(out,'reader.png')});
      const closed=p.waitForEvent('close');await p.locator('body').press('Escape');await closed;
      assert.equal(await page.locator('.desktop-list [aria-selected=true]').getAttribute('id'),selected);
    };
    await page.getByRole('button',{name:t('popout')}).click();await read('mailbox');
    for(const ext of ['eml','msg']){await pick(input('single.'+ext),true);await read(ext);}
    if(before){assert.equal(record.entry,0);return;}
    // A native formatted-body WebView has its own HWND above the shell. Observe
    // the layout messages the real UI sends while the about dialog covers it.
    native(1180,800);
    await page.evaluate(()=>{
      const wire=window.chrome.webview,send=wire.postMessage.bind(wire);
      window.__brandRects=[];
      wire.postMessage=m=>{if(m.op==='body_rect')window.__brandRects.push([m.left,m.top,m.right,m.bottom]);return send(m);};
    });
    const rich=page.locator('#m-2097220'),list=page.locator('.desktop-list');
    for(let i=0;i<72&&!await rich.count();i+=5){await list.evaluate((el,i)=>el.scrollTop=i*86,i);await paint();}
    await rich.click();await page.locator('.reading .native-body-slot:not(:has(.native-body-fallback))').waitFor();
    const rect=()=>page.evaluate(()=>window.__brandRects.at(-1));
    await until(async()=>{const r=await rect();return r&&r[2]>r[0]&&r[3]>r[1];});
    await page.locator('.about-trigger').click();
    await until(async()=>(await rect())?.every(x=>x===0));
    await page.getByRole('dialog').getByRole('button').press('Escape');
    await until(async()=>{const r=await rect();return r&&r[2]>r[0]&&r[3]>r[1];});
    record.formattedBodyRestored=true;
    const richId=await rich.getAttribute('id');
    for(const [w,h] of [[1180,800],[760,600]]){
      native(w,h);await paint();let previous=await page.locator('html').getAttribute('lang');
      for(let i=0;i<languages.length;i++){
        const next=languages[i];t=translate(previous);
        const anchor=page.locator('.about-trigger');
        await page.getByRole('button',{name:t('language'),exact:true}).click();
        await page.getByRole('menuitemradio',{name:names[i],exact:true}).click();
        await until(async()=>(await page.locator('html').getAttribute('lang'))===next);previous=next;t=translate(next);
        assert.equal(await anchor.getAttribute('aria-label'),t('aboutProduct'));
        await anchor.focus();await anchor.press('Enter');
        const dialog=page.getByRole('dialog',{name:t('aboutProduct')});await dialog.waitFor();
        assert.equal(await dialog.locator('h2').innerText(),brand);
        assert.equal(await dialog.locator('.about-identity p').innerText(),t('aboutSubtitle'));
        assert.equal(await dialog.locator('.about-description').innerText(),t('aboutDescription'));
        assert.match(await dialog.locator('.about-version bdi').innerText(),/^\d+\.\d+\.\d+$/);
        assert.ok(await dialog.getByRole('button',{name:t('aboutLicenses'),exact:true}).isVisible());
        assert.ok(await dialog.locator('img').evaluate(im=>im.complete&&im.naturalWidth>0));
        const close=dialog.getByRole('button',{name:t('close'),exact:true});
        assert.ok(await close.evaluate(b=>b===document.activeElement));
        const inside=await dialog.evaluate(d=>{const r=d.getBoundingClientRect();return r.left>=0&&r.top>=0&&r.right<=innerWidth&&r.bottom<=innerHeight&&d.scrollWidth<=d.clientWidth;});
        assert.ok(inside);
        if(i===1)await page.screenshot({path:join(out,'about-'+w+'.png')});
        if(i%2)await close.click();else await close.press('Escape');
        await until(async()=>!(await dialog.count())||!(await dialog.isVisible()));
        assert.ok(await anchor.evaluate(b=>b===document.activeElement));
        assert.equal(await page.locator('.desktop-list [aria-selected=true]').getAttribute('id'),richId);
        record.languages.push([w,h,next,await page.evaluate(()=>devicePixelRatio)]);
      }
    }
  }finally{await writeFile(join(out,'brand.json'),JSON.stringify(record,null,2));}
}
