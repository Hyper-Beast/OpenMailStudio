// Capture rendered values and selected NIDs from the real packaged WebView2 shell.
// Supply only a frozen mailbox and a private manifest/output directory.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {createHash} from 'node:crypto';
import {createReadStream} from 'node:fs';
import {mkdir,readFile,writeFile} from 'node:fs/promises';
import {createServer} from 'node:net';
import {dirname,join,resolve} from 'node:path';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';
const [exe,source,manifest,out]=process.argv.slice(2).map(x=>resolve(x));
await mkdir(out);
const sha=async path=>{const h=createHash('sha256');for await(const b of createReadStream(path))h.update(b);return h.digest('hex');};
const spec=JSON.parse(await readFile(manifest,'utf8'));
const receipt={source:await sha(source),host:await sha(exe),worker:await sha(join(dirname(exe),'openmailstudio-cli.exe')),items:[]};
const lease=createServer();await new Promise(f=>lease.listen(0,'127.0.0.1',f));const port=lease.address().port;
await new Promise(f=>lease.close(f));
const app=spawn(exe,[source],{stdio:'ignore',env:{...process.env,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:
  '--remote-debugging-address=127.0.0.1 --remote-debugging-port='+port}});
let browser;
try {
  const ep='http://127.0.0.1:'+port;
  await expect.poll(async()=>{try{return(await fetch(ep+'/json/version')).ok;}catch{return false;}},{timeout:25000}).toBeTruthy();
  browser=await chromium.connectOverCDP(ep);
  const ctx=browser.contexts()[0],p=ctx.pages()[0]||await ctx.waitForEvent('page');
  p.on('pageerror',e=>(receipt.errors??=[]).push(e.message));
  await p.waitForURL('**/open.html');await p.locator('.collection').waitFor({timeout:120000});
  receipt.lang=await p.locator('html').getAttribute('lang');const t=translate(receipt.lang);
  await p.locator('.collection button').click();await p.getByRole('menuitem',{name:t('showAllOstFolders')}).click();
  for(const item of spec.rows) {
    const folder=item.folderId?p.locator('[data-folder="'+item.folderId+'"]'):p.locator('.folder-line button').filter({has:p.getByText(item.folder,{exact:true})});
    await folder.click();
    let row=p.locator('#m-'+item.nid);
    if(item.index!==undefined){
      await expect(folder).toHaveAttribute('aria-current','page');await p.locator('.desktop-list [role=option]').first().waitFor();
      await p.locator('.desktop-list').evaluate((el,i)=>el.scrollTop=i*86,item.index);
    } else if(!await row.count() && item.search){
      const input=p.locator('input[type="search"],.search-header input').first();
      await input.fill(item.search);await input.press('Enter');
    }
    await row.click();await expect(row).toHaveAttribute('aria-selected','true');
    const reader=p.locator('.reading');
    await reader.locator('h1').waitFor();
    const card=reader.locator('[data-record]');
    const result={nid:item.nid,heading:await reader.locator('h1').innerText(),typed:await card.count()};
    if(result.typed){
      await expect(card).toHaveAttribute('data-record',String(item.nid));
      if(item.window && await card.locator('input[type=date]').count()) {
        await card.locator('input[type=date]').fill(item.window);await expect(card.locator('input[type=date]')).toHaveValue(item.window);
      }
      result.kind=await card.getAttribute('data-kind');
      const checkMembers=async c=>{
        const rows=c.locator('[data-group-member]');
        await expect(rows).toHaveCount(item.memberReference.length);
        for(const [i,member] of item.memberReference.entries()){
          await expect(rows.nth(i).locator('[data-member-name]')).toHaveText(member.name);
          await expect(rows.nth(i).locator('[data-member-address]')).toHaveText(member.address);
        }
        await expect(c.locator('[data-group-roster]')).toBeVisible();
      };
      if(item.memberReference)await checkMembers(card);
      const roster=card.locator('.recipient-envelope');if(await roster.count())await expect(roster).toHaveAttribute('data-status','ready');
      if(await card.locator('.recipient-link[aria-expanded=false]').count())await card.locator('.recipient-link[aria-expanded=false]').click();
      if(await roster.count())await expect(card.locator('[data-guest]')).toHaveCount(Number(await roster.getAttribute('data-total')));
      await expect(card.locator('.recipient-envelope [role=status]').filter({hasText:t('viewer_loading')})).toHaveCount(0);
      result.fields=await card.locator('[data-field]').evaluateAll(els=>els.map(e=>[e.dataset.field,e.innerText]));
      result.local=await card.locator('[data-local]').evaluateAll(els=>els.map(e=>[e.dataset.local,e.innerText]));
      // Format Outlook's independently converted wall time; borrow only the
      // localized zone label, never the calendar or clock parts, from the host.
      if(item.localWall){
        const wall=new Intl.DateTimeFormat(receipt.lang,{dateStyle:'medium',timeStyle:'long',timeZone:'UTC'});
        const zone=new Intl.DateTimeFormat(receipt.lang,{dateStyle:'medium',timeStyle:'long'});
        result.localExpected=item.allDay?[]:Object.entries(item.localWall).map(([k,v])=>{
          const zoneName=zone.formatToParts(new Date(item[k]+'Z')).find(part=>part.type==='timeZoneName')?.value;
          return [k,t('localTime')+' · '+wall.formatToParts(new Date(v+'Z')).map(part=>part.type==='timeZoneName'?zoneName:part.value).join('')];
        });
      }
      result.occurrences=await card.locator('[data-occurrence]').evaluateAll(els=>els.map(e=>({...e.dataset,text:e.innerText})));
      result.envelope=await card.locator('.recipient-envelope').allInnerTexts();
      result.guests=await card.locator('[data-guest]').evaluateAll(els=>els.map(e=>[e.dataset.guest,e.innerText]));
      result.labels=await card.locator('dl>div:has(dd[data-field])').evaluateAll(els=>els.map(e=>[e.querySelector('dd').dataset.field,e.querySelector('dt').innerText]));
      result.partial=await card.locator('p[role=status]').allInnerTexts();
      const family=['contact','group'].includes(result.kind)?'people':'calendar';
      if(!receipt.detachedKinds?.includes(family)||item.memberReference){
        const arrow=card.getByRole('button',{name:t('popout')});
        await expect(arrow).toHaveText('');await expect(arrow).toHaveAttribute('data-hint',t('popout'));
        const glyph=await arrow.locator('svg path').first().getAttribute('d');assert.ok(glyph);
        receipt.popoutGlyph??=glyph;assert.equal(glyph,receipt.popoutGlyph);
        const opened=ctx.waitForEvent('page');await arrow.click();
        const child=await opened;const c=child.locator('[data-record]');
        await expect(c).toHaveAttribute('data-record',String(item.nid));
        assert.equal(await c.locator('h1').innerText(),result.heading);
        if(item.memberReference){await checkMembers(c);result.verifiedGroupMembers=item.memberReference.length;}
        await child.locator('body').press('Escape');receipt.detached=true;if(!receipt.detachedKinds?.includes(family))(receipt.detachedKinds??=[]).push(family);
      }
    }
    receipt.items.push(result);
  }
  if(spec.modules){
    const checkPrompt=async key=>{
      const box=p.locator('.searchbox input');
      await expect(box).toHaveAccessibleName(t(key));await expect(box).toHaveAttribute('placeholder',t(key));
      (receipt.searchPrompts??=[]).push(await box.getAttribute('placeholder'));
    };
    const people=p.locator('[data-module=people]'),calendar=p.locator('[data-module=calendar]');
    await people.click();const empty=p.locator('.folder-line button').filter({hasText:'S3-Empty'});await empty.click();
    await expect(empty).toHaveAttribute('aria-current','page');
    await checkPrompt('findContacts');
    const list=p.locator('.desktop-list');
    await expect(list.getByRole('status')).toHaveText(t('viewer_empty_folder'));
    await expect(list.getByRole('option')).toHaveCount(0);await expect(list).not.toHaveAttribute('aria-activedescendant',/.+/);
    await expect(p.locator('.reading')).toHaveText(t('chooseItem'));
    receipt.empty={rows:await list.getByRole('option').count(),outside:await p.getByRole('option').evaluateAll(es=>es.map(e=>e.tagName))};
    await calendar.click();
    await p.getByRole('button',{name:/S3-Events/}).click();
    await checkPrompt('findCalendar');
    const series=spec.rows.find(r=>r.rule);
    const ids=spec.rows.filter(r=>r.folder===series.folder).map(r=>r.nid);
    await expect(list.getByRole('option')).toHaveCount(ids.length);
    receipt.calendarList=await list.getByRole('option').evaluateAll(rows=>rows.map(r=>Number(r.id.slice(2))));
    await expect(p.locator('.listing .agenda-toggle,.listing .folder-agenda')).toHaveCount(0);
    await list.locator('#m-'+series.nid).click();
    const detail=p.locator('.structured-card');await expect(detail).toHaveAttribute('data-record',String(series.nid));
    await detail.getByLabel(t('occurrenceDates')).fill('2026-03-01');
    await expect(detail.locator('[data-occurrence]')).toHaveCount(4);
    await expect(detail.locator('[data-occurrence]').filter({hasText:'Moved Pacific'})).toContainText('Room C');
    await detail.getByLabel(t('occurrenceDates')).fill('2027-03-01');
    await expect(detail.locator('[data-occurrence]')).toHaveCount(0);
    await p.locator('[data-module=mail]').click();await p.locator('.folder-line button').filter({hasText:'Stage Two Mail'}).click();
    await checkPrompt('search_prompt');
    const title='Stage Two Control plain',input=p.locator('.searchbox input');
    await input.fill(title);await input.press('Enter');
    await list.getByRole('option').filter({hasText:title}).first().click();
    await expect(p.locator('.reading h1')).toHaveText(title);await expect(p.locator('.reading .body-text')).toContainText('Stage two plain body.');
    assert.equal(await p.locator('.reading').getByRole('button',{name:t('popout')}).locator('svg path').first().getAttribute('d'),receipt.popoutGlyph);
    assert.equal(await p.locator('.reading [data-record]').count(),0);receipt.modules=true;
  }
} finally {
  await browser?.close();app.kill();
  receipt.after=await sha(source);assert.equal(receipt.source,receipt.after);
  await writeFile(join(out,'result.json'),JSON.stringify(receipt,null,2));
}
