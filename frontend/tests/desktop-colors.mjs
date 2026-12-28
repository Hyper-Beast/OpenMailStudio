// Run against the actual desktop executable. Pass a new evidence directory on each run.
import {execFileSync,spawn} from 'node:child_process';
import {mkdir,writeFile} from 'node:fs/promises';
import {createServer} from 'node:net';
import {basename,join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';

const [exe,builder,out]=process.argv.slice(2).map(x=>resolve(x));
expect(basename(exe).toLowerCase()).toBe('openmailstudio-workspace.exe');
await mkdir(out);
const source=join(out,'colors.ost');execFileSync(builder,[source,'--render'],{windowsHide:true});
const lease=createServer();await new Promise(ok=>lease.listen(0,'127.0.0.1',ok));
const port=lease.address().port;await new Promise(ok=>lease.close(ok));
const app=spawn(exe,[source],{stdio:'ignore',env:{...process.env,WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:
  '--remote-debugging-port='+port+' --remote-debugging-address=127.0.0.1'}});
const exit=new Promise(ok=>app.once('exit',ok));
const helper=s=>fileURLToPath(new URL(s,import.meta.url));
const result={};let browser;
async function capture(page,key){
  await expect(page.locator('.native-body-slot')).toBeVisible();
  await expect(page.locator('.native-body-fallback')).toHaveCount(0,{timeout:15000});
  result[key]=JSON.parse(execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',
    helper('reader-colors.ps1'),String(app.pid),key==='main'?'0':'1',join(out,key+'.png')],{windowsHide:true,timeout:16000}));
  await writeFile(join(out,'pixels.json'),JSON.stringify(result,null,2));
}
try {
  const endpoint='http://127.0.0.1:'+port;
  await expect.poll(async()=>{try{return(await fetch(endpoint+'/json/version')).ok;}catch{return false;}},{timeout:20000}).toBe(true);
  browser=await chromium.connectOverCDP(endpoint);
  const ctx=browser.contexts()[0],page=ctx.pages()[0]||await ctx.waitForEvent('page');
  await page.waitForURL('https://workspace.openmailstudio.invalid/open.html');
  await expect(page.locator('.collection')).toContainText(basename(source),{timeout:20000});
  await page.locator('.folder-line button').filter({hasText:'Synthetic folder'}).filter({hasText:'70'}).click();
  const row=page.locator('#m-'+((65537+46)*32+4)),list=page.locator('.desktop-list');
  for(let i=0;i<70;i+=7){
    await list.evaluate((el,j)=>el.scrollTop=j*86,i);
    if(await row.waitFor({timeout:900}).then(()=>true,()=>false))break;
  }
  await row.click();await capture(page,'main');
  const t=translate(await page.locator('html').getAttribute('lang')),opening=ctx.waitForEvent('page');
  await page.locator('.reading').getByRole('button',{name:t('popout')}).click();
  const child=await opening;await child.waitForURL('https://workspace.openmailstudio.invalid/reader.html');
  await capture(child,'detached');
  const retired=child.waitForEvent('close');await child.locator('body').press('Escape');await retired;
  execFileSync('python',[helper('native-dialog.py'),String(app.pid),'--exit'],{windowsHide:true});
  await expect.poll(()=>app.exitCode,{timeout:12000}).toBe(0);
  for(const pix of Object.values(result)){
    for(const glyphs of pix.black)expect(glyphs).toBeGreaterThan(4);
    expect(pix.fringe).toEqual(Array(15).fill(0));
    expect(pix.gray).toBeGreaterThan(40);
    expect(pix.intentionalGreen).toBeGreaterThan(10);
  }
} finally {
  if(app.exitCode===null)app.kill();
  await exit;if(browser)await browser.close();
}
