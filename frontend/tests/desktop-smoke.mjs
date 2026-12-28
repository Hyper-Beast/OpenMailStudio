// Real WebView2 + real picker + shipped browse worker; only generated, disposable source data.
import {chromium,expect} from '@playwright/test';
import {spawn,execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdtemp,readFile,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {resolve,join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {createServer} from 'node:net';
import {setTimeout as delay} from 'node:timers/promises';
import {translate} from '../src/locale.mjs';

const [exe,builder] = process.argv.slice(2).map(s=>resolve(s));
if (!exe || !builder) throw Error('Provide workspace executable and browse_fixture_builder.exe');
const dir=await mkdtemp(join(tmpdir(),'ui1-')), fixture=join(dir,'日本語 mailbox.ost'),bad=join(dir,'invalid.ost');
const digest=async()=>createHash('sha256').update(await readFile(fixture)).digest('hex');
let app,closed;
const dialog=action=>execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),action],
  {windowsHide:true,timeout:18000,stdio:'inherit'});
try {
  execFileSync(builder,[fixture],{windowsHide:true});await writeFile(bad,'invalid fixture');
  const before=await digest();
  const server=createServer();await new Promise(done=>server.listen(0,'127.0.0.1',done));
  const port=server.address().port;await new Promise(done=>server.close(done));
  // This check operates an actual visible native file picker and WebView2 window.
  app=spawn(exe,[],{windowsHide:false,stdio:'ignore',env:{...process.env,
    WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-port='+port+' --remote-debugging-address=127.0.0.1'}});
  closed=new Promise(done=>app.once('exit',done));
  const endpoint='http://127.0.0.1:'+port;
  await expect.poll(async()=>{try{return (await fetch(endpoint+'/json/version')).ok;}catch{return false;}},{timeout:20000}).toBe(true);
  const b=await chromium.connectOverCDP(endpoint);
  const ctx=b.contexts()[0], page=ctx.pages()[0] || await ctx.waitForEvent('page');
  await page.waitForURL('https://workspace.openmailstudio.invalid/index.html');
  await page.locator('.session-state').waitFor();
  const t=translate(await page.locator('html').getAttribute('lang'));
  const open=page.getByRole('button',{name:t('openOst'),exact:true}), reader=page.locator('.reading');
  await open.click();dialog('--cancel');await expect(open).toBeEnabled();
  await open.click();dialog(bad);await expect(page.locator('.file-toast-title')).toContainText(t('viewer_read_failed'),{timeout:15000});
  await open.click();dialog(fixture);
  await expect(page.locator('.collection')).toContainText('日本語 mailbox.ost',{timeout:15000});
  const folders=page.locator('.folder-line button');
  await folders.filter({hasText:'Synthetic folder'}).filter({hasText:'70'}).click();
  const rows=page.getByRole('option');
  await expect(rows.first()).toHaveAttribute('aria-setsize','70');
  await expect(reader.locator('h1')).toContainText('Synthetic mail');
  await expect(reader.locator('.body-text')).toContainText('Synthetic body');
  const first=await reader.locator('.body-text').innerText();
  const popup=ctx.waitForEvent('page');
  await reader.getByRole('button',{name:t('popout')}).click();
  const detached=await popup;
  await detached.waitForURL('https://workspace.openmailstudio.invalid/reader.html');
  await expect(detached.locator('.desktop-list,.navigation')).toHaveCount(0);
  await expect(detached.locator('.body-text')).toHaveText(first);
  await rows.nth(1).click();await expect(reader.locator('.body-text')).not.toHaveText(first);
  await expect(detached.locator('.body-text')).toHaveText(first);
  const retired=detached.waitForEvent('close');
  await detached.locator('body').press('Escape');await retired;
  await expect(reader.locator('.sender')).toContainText('Synthetic sender');
  await expect(reader.locator('.envelope')).toContainText('Synthetic recipient');
  const beforeScroll=await reader.locator('.body-text').innerText();
  const mailList=page.locator('.desktop-list');
  await mailList.evaluate(el=>el.scrollTop=el.scrollHeight);
  const last=mailList.locator('[aria-posinset="70"]');
  await expect(last).toBeVisible();await expect(reader.locator('.body-text')).toHaveText(beforeScroll);
  await last.click();await expect(reader.locator('h1')).toBeVisible();
  const selected=await page.getByRole('option',{selected:true}).getAttribute('id');
  await page.locator('.collection button').click();await page.getByRole('menuitem').first().click();dialog('--cancel');
  await expect(page.getByRole('option',{selected:true})).toHaveAttribute('id',selected);
  await folders.filter({hasText:'Empty folder'}).click();
  await expect(rows).toHaveCount(0);await expect(reader.locator('.body-text')).toHaveCount(0);
  await page.locator('.collection button').click();await page.getByRole('menuitem').last().click();
  await expect(open).toBeVisible();
  await expect(await digest()).toBe(before);
  dialog('--exit');
  await expect.poll(()=>app.exitCode,{timeout:12000}).toBe(0);
  console.log('PASS: picker cancel, invalid file and recovery, Unicode path, folder identity, virtual scrolling, distinct bodies, empty folder, close and unchanged file SHA-256.');
} finally {
  if (app && app.exitCode===null) {app.kill();await Promise.race([closed,delay(2000)]);}
  await rm(dir,{recursive:true,force:true,maxRetries:3});
}
