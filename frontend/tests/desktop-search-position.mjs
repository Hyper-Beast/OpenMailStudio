// Real shell and isolated HTML reader, using a generated mailbox and a disposable local profile.
// Run on the QA desktop: node desktop-search-position.mjs <portable exe> <store_media_fixture> <new directory>
import {spawn,execFileSync} from 'node:child_process';
import {mkdir,readFile,readdir,writeFile} from 'node:fs/promises';
import {join,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {setTimeout as delay} from 'node:timers/promises';
import {chromium,expect} from '@playwright/test';
import {translate} from '../src/locale.mjs';
const [exe,builder,dir]=process.argv.slice(2).map(s=>resolve(s));
await mkdir(dir);const scratch=join(dir,'profiles'),local=join(dir,'local'),mailbox=join(dir,'search.pst');
await mkdir(scratch);await mkdir(local);
const lines=[...Array(110).fill('Before'), 'first needle', ...Array(85).fill('Between'), 'second needle', ...Array(95).fill('After')];
for(const filename of ['body.utf16','map.utf16'])await writeFile(join(dir,filename),lines.join('\r\n'),'utf16le');
await writeFile(join(dir,'body.html'),'<!doctype html><meta charset=utf-8>'+lines.map(s=>'<p>'+s.replace('needle','nee<b>dle</b>')+'</p>').join(''));
await writeFile(join(dir,'Panorama.png'),Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+/q+UAAAAASUVORK5CYII=','base64'));
await writeFile(join(dir,'Atlas.csv'),'x,y\n1,2');
execFileSync(builder,[dir,mailbox,'Search fixtures','QA','Formatted message','Plain message'],{windowsHide:true});
const app=spawn(exe,[mailbox],{windowsHide:true,stdio:'ignore',env:{...process.env,TEMP:scratch,TMP:scratch,LOCALAPPDATA:local,
  WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-port=0 --remote-debugging-address=127.0.0.1'}});
const done=new Promise(f=>app.once('exit',f)),connections=new Map();
async function pages(){
  const all=[];
  for(const d of await readdir(scratch,{withFileTypes:true})){
    if(!d.isDirectory() || !/^\{[\da-f-]+\}$/i.test(d.name))continue;
    try{
      const port=Number((await readFile(join(scratch,d.name,'EBWebView','DevToolsActivePort'),'utf8')).split(/\s/)[0]);
      if(!(port>0 && port<=65535))continue;
      if(!connections.has(port))connections.set(port,await chromium.connectOverCDP('http://127.0.0.1:'+port,{timeout:2000}));
      all.push(...connections.get(port).contexts().flatMap(c=>c.pages()));
    }catch{/* Profile creation and retirement are asynchronous. */}
  }
  return all;
}
async function find(path){
  let page;await expect.poll(async()=>Boolean(page=(await pages()).find(p=>p.url().endsWith(path))),{timeout:20000}).toBe(true);
  return page;
}
async function centeredPlain(page){
  const hits=page.locator('.plain-body mark');
  await expect(hits).toHaveText(['needle','needle']);
  await expect.poll(()=>hits.first().evaluate(m=>{
    const a=m.getBoundingClientRect(),b=m.closest('.reading').getBoundingClientRect();
    return Math.abs((a.top+a.bottom-b.top-b.bottom)/2);
  })).toBeLessThan(3);
}
try{
  const main=await find('/open.html');await main.locator('.collection button').waitFor({timeout:30000});
  const t=translate(await main.locator('html').getAttribute('lang'));
  await main.locator('.collection button').click();await main.getByRole('menuitem',{name:t('showAllOstFolders')}).click();
  await main.locator('.folder-line button').filter({hasText:'Search fixtures'}).click();
  const input=main.getByRole('combobox').first();await input.fill('needle');
  await main.getByRole('button',{name:t('options'),exact:true}).click();
  await main.locator('.body-toggle input').check();await main.locator('.advanced-search .primary').click();
  await main.locator('.list-search-status').first().waitFor();
  const row=title=>main.locator('.desktop-list [role=option]').filter({hasText:title});
  await row('Plain message').click();await centeredPlain(main);
  await row('Plain message').dblclick();const child=await find('/reader.html');await centeredPlain(child);
  await child.locator('body').press('Escape');
  await row('Formatted message').click();
  async function checkRich(count){
    let positions=[];
    try{await expect.poll(async()=>{
      positions=[];
      for(const p of (await pages()).filter(p=>p.url().startsWith('https://mail.invalid/'))){
        try{positions.push(await p.evaluate(()=>{
          const hits=[...(CSS.highlights.get('openmailstudio-search')||[])],rect=hits[0]?.getClientRects()[0];
          return {count:hits.length,first:hits[0]?.toString(),offset:scrollY,view:innerHeight,
            delta:rect?Math.abs(rect.top+rect.height/2-innerHeight/2):null};
        }));}catch(e){positions.push({error:e.message});}
      }
      return positions.filter(p=>p.count===2 && p.first==='needle' && p.offset>0 && p.delta<3).length;
    },{timeout:18000}).toBe(count);}catch(e){console.error({positions,shell:await main.locator('.reading').innerText()});throw e;}
  }
  await checkRich(1);await row('Formatted message').dblclick();await checkRich(2);
  await (await find('/reader.html')).locator('body').press('Escape');
  console.log('PASS: first of two body hits centered in preview and pop-out for both plain text and split inline HTML.');
}finally{
  try{execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),'--exit'],{windowsHide:true,timeout:14000});}catch{}
  await Promise.race([done,delay(3000)]);if(app.exitCode===null)app.kill();
  for(const b of connections.values())await b.close().catch(()=>{});
}
