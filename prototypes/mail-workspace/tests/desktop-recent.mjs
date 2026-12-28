// Run on the QA desktop: node desktop-recent.mjs <portable exe> <browse fixture builder> <new scratch dir>
import assert from 'node:assert/strict';
import {execFileSync,spawn} from 'node:child_process';
import {mkdir,writeFile,copyFile,rename,readFile} from 'node:fs/promises';
import {createServer} from 'node:net';
import {basename,join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {setTimeout as delay} from 'node:timers/promises';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';

const [exe,builder,dir]=process.argv.slice(2).map(p=>resolve(p));
await mkdir(dir);const local=join(dir,'profile');await mkdir(local);
const paths=Array.from({length:11},(_,i)=>join(dir,'Archive '+i+'.ost'));
execFileSync(builder,[paths[0]],{windowsHide:true});for(const p of paths.slice(1))await copyFile(paths[0],p);
const letter=join(dir,'会议.eml'),raw='From: a@example.test\r\nTo: b@example.test\r\nSubject: Recent file test\r\n\r\nLocal test.\r\n';
await writeFile(letter,raw);
let app,browser,done,ctx,page,t;
const helper=fileURLToPath(new URL('native-dialog.py',import.meta.url));
const native=action=>execFileSync('python',[helper,String(app.pid),action],{windowsHide:true});
async function start(source) {
  const lease=createServer();await new Promise(f=>lease.listen(0,'127.0.0.1',f));
  const url='http://127.0.0.1:'+lease.address().port;await new Promise(f=>lease.close(f));
  app=spawn(exe,source?[source]:[],{windowsHide:true,stdio:'ignore',env:{...process.env,LOCALAPPDATA:local,
    WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-address=127.0.0.1 --remote-debugging-port='+new URL(url).port}});
  done=new Promise(f=>app.once('exit',f));
  await expect.poll(async()=>{try{return (await fetch(url+'/json/version')).ok;}catch{return false;}},{timeout:25000}).toBe(true);
  browser=await chromium.connectOverCDP(url);ctx=browser.contexts()[0];
  await expect.poll(()=>ctx.pages().some(p=>/\/(index|open)\.html$/.test(p.url()))).toBe(true);
  page=ctx.pages().find(p=>/\/(index|open)\.html$/.test(p.url()));
  await page.locator('.session-state,.collection').first().waitFor();
  t=translate(await page.locator('html').getAttribute('lang'));
}
async function stop() {
  if(!app || app.exitCode!==null)return;
  try{native('--exit');await Promise.race([done,delay(5000)]);}finally{
    if(app.exitCode===null){app.kill();await done;}await browser?.close();
  }
}
async function closeMailbox(path) {
  await expect(page.locator('.collection')).toContainText(basename(path),{timeout:20000});
  await page.locator('.collection button').click();await page.getByRole('menuitem').last().click();
  await page.locator('.recent-files').waitFor();
}
const names=()=>page.locator('.recent-files li strong'),rows=()=>page.locator('.recent-files li button'),
  clear=()=>page.locator('.recent-clear'),prompt=()=>page.getByRole('dialog');
try {
  await start(paths[0]);await closeMailbox(paths[0]);
  await expect(names()).toHaveText([basename(paths[0])]);
  for(const path of paths.slice(1)){
    await page.locator('[data-launch=openOst]').click();native(path);await closeMailbox(path);
  }
  const order=paths.slice(1).reverse().map(p=>basename(p));
  await expect(names()).toHaveText(order);
  await rows().last().click();await closeMailbox(paths[1]);order.unshift(order.pop());await expect(names()).toHaveText(order);
  console.log('PASS: native opens, ten-entry cap, reopen and deduplicate');
  const childCreated=ctx.waitForEvent('page');
  await page.locator('[data-launch=openMailFile]').click();native(letter);
  const child=await childCreated;await expect(child.locator('h1')).toHaveText('Recent file test',{timeout:20000});
  await child.locator('body').press('Escape');order.unshift(basename(letter));order.pop();
  await expect(names()).toHaveText(order);await stop();await start();await expect(names()).toHaveText(order);
  console.log('PASS: standalone EML recording and ordering after application restart');
  const moved=paths[10];await rename(moved,moved+'.moved');
  const missing=()=>rows().filter({hasText:basename(moved)});
  await missing().click();await expect(prompt()).toContainText(t('recentMissing'));
  await expect(prompt().getByRole('button',{name:t('dialogCancel')})).toBeFocused();
  await prompt().press('Escape');await expect(names()).toHaveText(order);
  await missing().click();await prompt().getByRole('button',{name:t('recentRemove')}).click();
  order.splice(order.indexOf(basename(moved)),1);await expect(names()).toHaveText(order);
  // A present but invalid archive must never be offered for removal as missing.
  await writeFile(paths[9],'damaged test fixture');await rows().filter({hasText:basename(paths[9])}).click();
  await expect(page.locator('#open-status')).not.toHaveText('OpenMailStudio',{timeout:15000});
  await expect(prompt()).toHaveCount(0);await expect(names()).toHaveText(order);
  console.log('PASS: missing-file cancel and remove, damaged source kept');
  await clear().click();await expect(prompt()).toContainText(t('recentClearQuestion'));
  await prompt().getByRole('button',{name:t('dialogCancel')}).click();await expect(names()).toHaveText(order);
  await clear().click();await prompt().getByRole('button',{name:t('recentClear')}).click();
  await expect(clear()).toBeDisabled();await expect(names()).toHaveCount(0);
  await stop();await start();await expect(page.locator('.recent-empty')).toHaveText(t('recentEmpty'));
  assert.equal(await readFile(letter,'utf8'),raw);assert.deepEqual(await readFile(moved+'.moved'),await readFile(paths[0]));
  console.log('PASS: clear confirmation, persistent empty state and original files intact');
} finally {await stop();}
