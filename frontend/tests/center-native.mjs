// Isolated synthetic WebView2 QA. Run with preview exe, generated center 150 PST and fresh output directory.
import {spawn,execFileSync} from 'node:child_process';
import {createServer} from 'node:net';
import {basename,resolve,join} from 'node:path';
import {mkdir,readFile,readdir} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';
import {chromium,expect} from '@playwright/test';
import {languages,names,translate} from '../src/locale.mjs';
import {centerStrings} from '../src/centerStrings.mjs';
const [exe,pst,out]=process.argv.slice(2).map(x=>resolve(x));
await mkdir(out);
const server=createServer();
await new Promise(cb=>server.listen(0,'127.0.0.1',cb));
const bullet=process.argv.includes('--bullet'),scratch=join(out,'profiles');
const port=bullet?0:server.address().port;
let url='http://127.0.0.1:'+port;
await new Promise(cb=>server.close(cb));
if(bullet)await mkdir(scratch);
const app=spawn(exe,[pst],{stdio:'ignore',env:{...process.env,LOCALAPPDATA:out,
 ...(bullet?{TEMP:scratch,TMP:scratch}:{}),
 WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS:'--remote-debugging-port='+port+' --remote-debugging-address=127.0.0.1'}});
async function findPage(prefix,seen=new Set()){
  let target;
  await expect.poll(async()=>{
    for(const dir of await readdir(scratch,{withFileTypes:true})){
      if(!dir.isDirectory()||!/^\{[\da-f-]+\}$/i.test(dir.name))continue;
      try{
        const port=Number((await readFile(join(scratch,dir.name,'EBWebView','DevToolsActivePort'),'utf8')).split(/\s/)[0]);
        if(!Number.isInteger(port)||port<1||port>65535)continue;
        const host='http://127.0.0.1:'+port;
        const pages=await (await fetch(host+'/json/list',{signal:AbortSignal.timeout(900)})).json();
        const page=pages.find(p=>p.type==='page'&&p.url.startsWith(prefix)&&!seen.has(p.id));
        if(page){target={...page,host};return true;}
      }catch{/* Environment not ready or retired. */}
    }
    return false;
  },{timeout:18000}).toBe(true);
  seen.add(target.id);
  return target;
}
const native=(...args)=>execFileSync('python',[fileURLToPath(new URL('native-dialog.py',import.meta.url)),String(app.pid),...args],{timeout:18000,windowsHide:true});
function sample(stage){
  const script=fileURLToPath(new URL('../../tests/tools/center_process_sample.py',import.meta.url));
  console.log(stage,execFileSync('python',[script,String(app.pid)],{encoding:'utf8',windowsHide:true}).trim());
}
try{
  if(bullet)url=(await findPage('https://workspace.openmailstudio.invalid/')).host;
  await expect.poll(async()=>{try{return (await fetch(url+'/json/version')).ok;}catch{return false;}},{timeout:18000}).toBe(true);
  const browser=await chromium.connectOverCDP(url),ctx=browser.contexts()[0],p=ctx.pages()[0]||await ctx.waitForEvent('page');
  p.setDefaultTimeout(10000);
  const external=[];
  p.on('request',request=>{
    if(/^https?:/.test(request.url())&&new URL(request.url()).origin!==new URL(p.url()).origin)
      external.push(request.resourceType());
  });
  await ctx.setOffline(true);
  p.on('pageerror',e=>console.log(e.message));
  const center=p.locator('[data-module=center]');
  if(process.argv.includes('--outgoing')){
    const rows=p.locator('.desktop-list .message-row[role=option]');
    await expect(rows).toHaveCount(6);
    const mail=label=>rows.filter({hasText:'Recovery sample '+label});
    await expect(mail('A').locator('.row-top strong')).toHaveText('Synthetic sender');
    for(const label of ['D','E','F']){
      const row=mail(label);
      await expect(row.locator('.row-top strong')).toHaveText('Alex Lee; Bob Chen');
      await expect(row.locator('.avatar')).toHaveText('AL');
      await expect(row.locator('small')).not.toContainText('Alex Lee');
    }
    await mail('D').click();
    await expect(p.locator('.reading .byline .sender')).toContainText('Synthetic sender');
    await p.locator('.desktop-list').screenshot({path:join(out,'correspondents.png')});
    const input=p.getByRole('combobox').first();
    await input.fill('Recovery');await input.press('Enter');
    await expect(p.locator('.list-search-status')).toBeVisible();
    await expect(mail('D').locator('.row-top strong')).toHaveText('Alex Lee; Bob Chen');
    expect(external).toEqual([]);
    console.log('PASS mixed mail list, meeting, first recipient initials, original sender, search');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);process.exit(0);
  }
  if(bullet){
    // The formatted document lives in its own WebView. Let the app serve its
    // virtual hosts while checking that the image actually decoded.
    await ctx.setOffline(false);
    const seen=new Set(),browsers=new Map();
    const checkBody=async(view,label)=>{
      await expect(view.locator('.native-body-slot')).toBeVisible();
      await expect(view.locator('.native-body-fallback')).toHaveCount(0);
      await expect(view.locator('.body-text .notice')).toHaveCount(0);
      const target=await findPage('https://mail.invalid/',seen);
      if(!browsers.get(target.host)?.isConnected())
        browsers.set(target.host,await chromium.connectOverCDP(target.host));
      const body=browsers.get(target.host).contexts()[0].pages().find(page=>page.url()===target.url);
      if(process.argv.includes('--rtf-live')){
        await expect(body.locator('body')).toContainText(/Before\s+After/,{useInnerText:true});
        await expect(body.locator('body')).not.toContainText('SECRET');
        await expect(view.getByText('ATT00001',{exact:true})).toHaveCount(0);
      }else await expect(body.locator('body')).toContainText('• Due date',{useInnerText:true});
      await expect(body.locator('img')).toHaveCount(1);
      await expect(body.locator('img')).toBeVisible();
      await expect.poll(()=>body.locator('img').evaluate(i=>i.complete&&i.naturalWidth===1&&i.naturalHeight===1
        &&new URL(i.currentSrc).origin==='https://mail.invalid')).toBe(true);
      await body.screenshot({path:join(out,label+'.png')});
      console.log('PASS',label);
    };
    const mail=p.locator('.desktop-list .message-row[role=option]').first();
    await mail.click();
    await checkBody(p,'mail pane');
    const popout=async trigger=>{
      const reader=ctx.waitForEvent('page',{predicate:page=>!page.url().startsWith('https://mail.invalid/'),timeout:12000});
      await trigger();
      return await reader;
    };
    const reader=await popout(()=>mail.dblclick());
    await checkBody(reader,'mail popout');
    native('--close-titled',basename(pst));
    await expect.poll(()=>reader.isClosed()).toBe(true);
    await center.click();
    await expect(p.locator('.ac-progress')).toContainText('1 / 1');
    await p.locator('.ac-row:not(.ac-head) b').first().click();
    const original=await popout(()=>p.locator('.ac-bottom button').nth(1).click());
    await checkBody(original,'attachment original');
    expect(external).toEqual([]);
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);process.exit(0);
  }
  await center.click();
  const systemOpen=process.argv.includes('--system-open');
  const exchange=process.argv.includes('--exchange');
  await expect(p.locator('.ac-progress')).toContainText(exchange?'6 / 6':systemOpen?'4 / 4':'150 / 150',{timeout:12000});
  sample('scanned');
  if(exchange){
    const row=p.locator('.ac-row:not(.ac-head)').first();
    await expect(row).toContainText('one@example.invalid');
    await row.locator('b').click();
    const reader=ctx.waitForEvent('page');
    await ctx.setOffline(false);
    await p.locator('.ac-bottom button').nth(1).click();
    const page=await reader;
    await expect(page.locator('.byline .sender')).toContainText('one@example.invalid');
    await expect(page.locator('.native-body-slot')).toBeVisible();
    await expect(page.locator('.native-body-fallback')).toHaveCount(0);
    await expect(page.locator('.body-text .notice')).toHaveCount(0);
    console.log('Reader parent, size and center offset',native('--reader-size').toString());
    expect(external).toEqual([]);
    console.log('PASS Exchange sender in list and reader, local inline image with no warning');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);process.exit(0);
  }
  await expect(p.locator('.ac-row:not(.ac-head)').first()).toContainText('anonymous@example.invalid');
  await expect(p.locator('.ac-row:not(.ac-head)').first().locator('[data-column=subject]')).toContainText('Recovery sample');
  if(process.argv[5]==='--verify-startup'){
    const counter=p.locator('[data-type="@'+process.argv[6]+'"] small');
    await expect(counter).toHaveText('75');
    await expect(p.locator('[data-type=pdf] small')).toHaveText('75');
    await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount','150');
    expect(external).toEqual([]);
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
    process.exit(0);
  }
  if(systemOpen){
    // Use only the four synthetic --center preview items. The registered Windows editor opens read.txt.
    await p.evaluate(()=>{
      window.openReplies=[];
      window.gridSizes=[];
      const list=document.querySelector('.ac-list');
      window.watchGrid=new ResizeObserver(()=>gridSizes.push([list.clientWidth,list.clientHeight]));
      watchGrid.observe(list);
      window.chrome.webview.addEventListener('message',({data:m})=>{
        if(m.id>0)window.openReplies.push([m.status,Boolean(m.data?.hex)]);
      });
    });
    await p.getByText('read.txt',{exact:true}).dblclick();
    await expect.poll(()=>p.evaluate(()=>window.openReplies.length),{timeout:18000}).toBeGreaterThan(0);
    expect(await p.evaluate(()=>window.openReplies)).toEqual([['ok',false]]);
    await expect(p.locator('.ac-list')).toHaveAttribute('aria-busy','false');
    await expect.poll(()=>p.evaluate(()=>gridSizes.length)).toBe(1);
    await p.evaluate(()=>watchGrid.disconnect());
    await expect(p.locator('.ac-dialog')).toHaveCount(0);
    await expect(p.locator('.ac-row[aria-selected=true]')).toHaveCount(0);
    const reader=ctx.waitForEvent('page');
    expect(external).toEqual([]);
    // WebView2 needs its local virtual host when creating a new reader.
    await ctx.setOffline(false);
    await p.locator('.ac-bottom button').nth(1).click();
    const page=await reader;
    await expect(page.locator('body')).toContainText('Recovery sample');
    console.log('Reader parent, size and center offset',native('--reader-size').toString());
    console.log('PASS native system open, unchanged checkboxes and locate');
    native('--exit');await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);process.exit(0);
  }
  const rows=p.locator('.ac-row:not(.ac-head)');
  await rows.nth(1).locator('b').click({button:'right'});
  await expect(p.locator('.ac-menu')).toBeVisible();
  await expect(p.locator('.ac-list input:checked')).toHaveCount(0);
  await p.keyboard.press('Escape');
  await rows.first().getByRole('checkbox').click();
  await expect(rows.first().getByRole('checkbox')).toBeChecked();
  await rows.nth(1).locator('b').click({button:'right'});
  await p.locator('.ac-menu .ac-extract').click();
  const rightClick=join(out,'right-click.xlsx');
  native(rightClick);
  await expect.poll(async()=> (await readdir(out)).includes('right-click.xlsx')).toBe(true);
  expect((await readFile(rightClick)).toString()).toBe('A1');
  await expect(rows.first().getByRole('checkbox')).toBeChecked();
  await expect(rows.nth(1).getByRole('checkbox')).not.toBeChecked();
  console.log('PASS right click preserves checkboxes and saves only the targeted file');
  await expect(p.locator('.ac-bottom .ac-extract')).toHaveText(translate(await p.locator('html').getAttribute('lang'))('attachmentSaveAs'));
  const single=join(out,'single.pdf');
  await p.locator('.ac-bottom .ac-extract').click();
  native(single);
  await expect.poll(async()=> (await readdir(out)).includes('single.pdf')).toBe(true);
  expect((await readFile(single)).toString()).toBe('A0');
  await p.locator('.ac-list').press('End');
  await expect(rows.last()).toContainText('合同-采购049.xlsx');
  await expect(rows.last()).toContainText('Archive 02');
  await expect(rows.last()).toBeInViewport();
  await rows.last().getByRole('checkbox').click({modifiers:['Shift']});
  await expect(p.locator('.ac-row[aria-selected=true]')).toHaveCount(64);
  await expect(rows.nth(62)).toHaveCSS('background-color','rgba(0, 0, 0, 0)');
  await expect(p.locator('.ac-list')).toHaveCSS('outline-style','none');
  await expect(rows.nth(62).getByRole('checkbox')).toBeChecked();
  await p.screenshot({path:join(out,'shift.png')});
  await expect(p.locator('.ac-head input')).toBeChecked();
  await p.locator('.ac-head input').click();
  await p.locator('.ac-list').press('Home');
  const split=p.locator('[data-column=subject] .splitter');
  const start=await split.boundingBox();
  await p.mouse.move(start.x+2,start.y+4);
  await p.mouse.down();await p.mouse.move(start.x+42,start.y+4);await p.mouse.up();
  await expect.poll(async()=>Math.round((await split.boundingBox()).x-start.x)).toBe(40);
  await p.locator('.ac-bar button[aria-pressed]').first().click();
  const subject=p.locator('.ac-filters>input').nth(1);
  await subject.fill('reCOVERY sample 0001');
  await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount','1');
  await expect(rows.first()).toContainText('Recovery sample 0001');
  await expect(p.locator('[data-type=pdf] small')).toHaveText('1');
  await p.screenshot({path:join(out,'subject.png')});
  await subject.clear();
  await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount','150');
  const picker=p.locator('.ac-folder input');
  await picker.fill('Archive 02');
  await expect(p.locator('.ac-folders').getByRole('option')).toHaveCount(1);
  await expect(p.locator('.ac-folders').getByRole('option')).toHaveText('Archive 02');
  await p.screenshot({path:join(out,'folder.png')});
  await picker.press('Enter');
  await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount','50');
  await picker.click();await picker.press('Enter');
  await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount','150');
  await p.locator('.ac-bar button[aria-pressed]').first().click();
  console.log('PASS Save As, Shift range, resize and folder filtering');
  // Two folders, numbered independently from 000 to 099 and from 000 to 049.
  for(const [name,count] of [['采购 合同 *.pdf',75],['合同-采购### -合同-采购0*',0],
      ['合同-采购### -合同-采购00*',130],['合同-采购#+',150],
      ['#+',0],['合同-采购＃＃＃.PDF；；*.xlsx',150],['*.pdf !合同-采购* | *.xlsx',75]]){
    await p.locator('.ac-search').fill(name);
    await p.locator('.ac-search').press('Enter');
    await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount',String(count));
  }
  await p.locator('.ac-search').fill('合同*');
  await p.locator('.ac-search').press('Enter');
  await expect(p.locator('.ac-list')).toHaveAttribute('aria-rowcount','150');
  await p.locator('.ac-search').focus();
  await expect(p.locator('.ac-search')).toHaveCSS('outline-style','none');
  await p.screenshot({path:join(out,'focus.png')});
  for(const selector of ['.ac-help','.ac-tags button:last-child','.ac-saved']){
    await p.locator(selector).click();
    await expect(p.locator('.ac-manager')).toBeVisible();
    await p.screenshot({path:join(out,selector.split(' ')[0].slice(1)+'.png')});
    await p.keyboard.press('Escape');
  }
  const modal=p.locator('.ac-manager');
  const group='qa-'+app.pid+'-'+Date.now();
  const saved=group+'-search';
  const entry=name=>modal.locator('.ac-entry').filter({has:p.getByText(name,{exact:true})});
  await p.locator('.ac-tags button:last-child').click();
  await modal.locator('input').first().fill(group);
  await modal.locator('input').last().fill('.pdf， XML、 PDF；xml');
  await expect(modal.locator('input').last()).toHaveValue('.pdf, XML, PDF;xml');
  await modal.locator('button[type=submit]').click();
  await expect(entry(group)).toContainText('pdf, xml');
  await entry(group).locator('button').first().click();
  await modal.locator('input').last().fill('PDF, OFD');
  await modal.locator('button[type=submit]').click();
  await expect(entry(group)).toContainText('pdf, ofd');
  await p.keyboard.press('Escape');
  const tag=p.locator('[data-type="@'+group+'"]');
  await expect(tag.locator('small')).toHaveText('75');
  try{
    execFileSync(process.execPath,[fileURLToPath(import.meta.url),exe,pst,join(out,'restart'),'--verify-startup',group],
      {timeout:55000,windowsHide:true});
  }catch(error){
    await p.locator('.ac-tags button:last-child').click();
    await entry(group).locator('button').last().click();
    await expect(tag).toHaveCount(0);
    throw error;
  }
  console.log('PASS fresh launch with saved type at 75 before any tag click');
  await tag.click();
  await expect(p.locator('.ac-progress')).toContainText('75 / 150');
  await p.locator('.ac-saved').click();
  await modal.locator('input').fill(saved);
  await modal.locator('button[type=submit]').click();
  await expect(entry(saved)).toBeVisible();
  await p.keyboard.press('Escape');
  await tag.click();
  await expect(p.locator('.ac-progress')).toContainText('150 / 150');
  await p.locator('.ac-saved').click();
  await entry(saved).locator('button').first().click();
  await expect(p.locator('.ac-progress')).toContainText('75 / 150');
  await p.locator('.ac-saved').click();
  await entry(saved).locator('button').last().click();
  await expect(entry(saved)).toHaveCount(0);
  await p.keyboard.press('Escape');
  await p.locator('.ac-tags button:last-child').click();
  await entry(group).locator('button').last().click();
  await expect(tag).toHaveCount(0);
  await p.keyboard.press('Escape');
  await expect(p.locator('.ac-progress')).toContainText('150 / 150');
  console.log('PASS native create, update, apply, remove');
  await p.locator('[data-type=pdf]').click();
  await expect(p.locator('.ac-progress')).toContainText('75 / 150');
  await p.locator('[data-type=excel]').press('Space');
  await expect(p.locator('.ac-progress')).toContainText('150 / 150');
  await p.locator('.ac-list').press('Control+a');
  await expect(p.locator('.ac-summary')).toContainText('150');
  const destination=join(out,'saved');await mkdir(destination);
  await p.locator('.ac-bottom .ac-extract').click();
  await p.screenshot({path:join(out,'batch.png')});
  await p.locator('.ac-options').getByRole('combobox').last().click();await p.locator('[data-choice="{subject}_{name}"]').click();
  await expect(p.locator('.ac-preview')).toContainText('Recovery sample 0001_合同-采购000.PDF');
  await p.screenshot({path:join(out,'title-save.png')});
  await p.locator('.ac-options').getByRole('combobox').last().click();await p.locator('[data-choice="{name}"]').click();
  await p.locator('dialog .ac-confirm').click();native(destination);
  await expect(p.locator('.ac-report')).toContainText('150',{timeout:30000});
  expect((await readdir(destination)).length).toBe(150);
  expect((await readFile(join(destination,'合同-采购000.PDF'))).toString()).toBe('A0');
  await p.locator('.ac-more button').first().click();
  await p.locator('.ac-bottom .ac-csv').click();
  await p.locator('dialog .ac-confirm').click();native(destination);
  await expect.poll(async()=> (await readdir(destination)).length).toBe(151);
  await expect(p.locator('.ac-report strong')).toContainText('CSV');
  sample('exported');
  await p.locator('.ac-report button').click();
  const organized=join(out,'organized');await mkdir(organized);
  await p.locator('.ac-bottom .ac-extract').click();
  const options=p.locator('.ac-options');
  await options.getByRole('combobox').first().click();await options.locator('[data-choice="sender"]').click();
  await options.getByRole('combobox').last().click();await options.locator('[data-choice="custom"]').click();
  await options.locator('input:not([type=checkbox])').fill('Invoice_');
  await options.locator('input[type=checkbox]').first().check();
  await expect(options.locator('.ac-preview')).toContainText('anonymous@example.invalid / Invoice_合同-采购000.PDF');
  await p.screenshot({path:join(out,'organized.png')});
  await options.locator('.ac-confirm').click();native(organized);
  await expect(p.locator('.ac-report')).toContainText('140',{timeout:30000});
  const savedFiles=await readdir(join(organized,'anonymous@example.invalid'));
  expect(savedFiles.length).toBe(10);
  expect(savedFiles.every(f=>f.startsWith('Invoice_'))).toBe(true);
  await p.locator('.ac-report button').click();
  console.log('PASS 10 unique files, 140 identical copies skipped, custom prefix and sender folder');
  const titled=join(out,'titled');await mkdir(titled);
  await p.locator('.ac-bottom .ac-extract').click();
  await options.getByRole('combobox').last().click();await options.locator('[data-choice="{subject}_{name}"]').click();
  const example=await options.locator('.ac-preview div').innerText();
  await options.locator('.ac-confirm').click();native(titled);
  await expect(p.locator('.ac-report')).toContainText('150',{timeout:30000});
  const titledFiles=await readdir(titled);
  expect(titledFiles.length).toBe(150);
  expect(titledFiles).toContain(example);
  expect(titledFiles.every(f=>f.startsWith('Recovery sample '))).toBe(true);
  await p.locator('.ac-report button').click();
  console.log('PASS title and file name preview, 150 saved with matching subjects');
  await p.locator('.ac-list').press('End');
  await expect(p.getByText('合同-采购099.xlsx',{exact:true})).toBeVisible();
  await p.locator('[data-module=mail]').click();
  await center.click();
  await expect(p.locator('.ac-summary')).toContainText('150');
  for(const [i,lang] of languages.entries()){
    const prev=await p.locator('html').getAttribute('lang');
    if(prev!==lang){
      await p.getByRole('button',{name:translate(prev)('language'),exact:true}).click();
      await p.getByRole('menuitemradio',{name:names[i],exact:true}).click();
    }
    await expect(p.locator('html')).toHaveAttribute('lang',lang);
    await expect(p.locator('[data-type=ppt]')).toContainText(lang==='zh-Hans'?'PPT':'PowerPoint');
    await p.emulateMedia({colorScheme:i%2?'dark':'light'});
    await expect(p.locator('.ac')).toHaveCSS('background-color','rgb(255, 255, 255)');
    await expect(p.locator('.ac-search')).toHaveCSS('background-color','rgba(0, 0, 0, 0)');
    await expect(p.locator('.ac-search')).toHaveCSS('color','rgb(25, 43, 62)');
    await p.evaluate(z=>{document.body.style.zoom=z;document.querySelector('.app').style.height=100/z+'dvh';},[1,1.25,1.5,2][i%4]);
    await expect(p.locator('.ac-bottom')).toBeInViewport();
    await expect(p.locator('.ac-summary')).toContainText('150');
    await p.screenshot({path:join(out,lang+'.png')});
    await p.locator('.ac-help').click();
    await expect(modal).toContainText('#+');
    await expect(modal).toHaveCSS('background-color','rgb(255, 255, 255)');
    await expect(modal.locator('.ac-examples code')).toHaveCount(12);
    await expect(modal.locator('.ac-examples code').first()).toHaveText(centerStrings.wordExample[i]);
    await expect(modal).toContainText(centerStrings.andExample[i]);
    if(lang==='zh-Hans'||lang==='en')await modal.screenshot({path:join(out,'help-'+lang+'.png')});
    expect(await modal.evaluate(el=>el.scrollWidth<=el.clientWidth)).toBe(true);
    await p.keyboard.press('Escape');
  }
  expect(external).toEqual([]);
  console.log('PASS live workspace center, 10 locales, offline WebView');
  native('--exit');
  await expect.poll(()=>app.exitCode,{timeout:15000}).toBe(0);
}finally{if(app.exitCode===null)app.kill();}
