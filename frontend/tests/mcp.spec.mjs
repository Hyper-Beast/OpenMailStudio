import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {languages} from '../src/locale.mjs';
import {guideText} from '../src/mcpLocales.mjs';
test('MCP notice explains AI access, costs, and only saves explicit confirmation',async({page})=>{
 const bundle=await build({stdin:{contents:`
 import {createRoot} from 'react-dom/client';
 import {McpNotice} from './src/McpNotice.jsx';
 import './src/workspace.css';
 import './src/desktop.css';
 import './src/mcp.css';
 const root=createRoot(document.getElementById('app'));
 window.render=lang=>root.render(<McpNotice key={lang} lang={lang} cancel="Cancel"
   onDismiss={()=>window.result='cancel'} onContinue={()=>window.result='enter'}/>);`,
   resolveDir:process.cwd(),loader:'jsx'},bundle:true,jsx:'automatic',outdir:'out',write:false});
 await page.setContent('<style>*{box-sizing:border-box}</style><div id="app"></div>');
 await page.evaluate(()=>{
   window.writes=[];
   window.chrome.webview={addEventListener:(type,fn)=>window.reply=fn,postMessage:m=>{
     window.writes.push(m.action);
     window.reply({data:{id:m.id,status:'ok',data:{acknowledged:false}}});
   }};
 });
 for(const out of bundle.outputFiles)if(out.path.endsWith('.css'))await page.addStyleTag({content:out.text});else await page.addScriptTag({content:out.text});
 await page.setViewportSize({width:365,height:480});
 const dialog=page.getByRole('dialog');
 const checkbox=dialog.getByRole('checkbox');
 const titles=new Set();
 for(const lang of languages){
   await page.evaluate(l=>window.render(l),lang);
   await expect(dialog).toHaveAttribute('lang',lang);
   await expect(dialog).toBeVisible();
   await expect(dialog.locator('dd')).toHaveCount(4);
   expect(await dialog.locator('dd').evaluateAll(items=>items.every(el=>el.clientWidth>=220))).toBe(true);
   await expect(checkbox).not.toBeChecked();
   titles.add(await dialog.locator('h2').textContent());
   for(const value of ['OpenMailStudio','OST','PST','ChatGPT','Claude Desktop','DeepSeek Harness',/token/i])await expect(dialog).toContainText(value);
   expect(await dialog.evaluate(d=>d.scrollWidth<=d.clientWidth+1)).toBe(true);
   if(lang==='zh-Hans')for(const text of ['不会将任何文件上传到服务器','隐私政策','误改或删除原文件','不提供 Token','我已知晓，下次不再显示'])await expect(dialog).toContainText(text);
 }
 expect(titles.size).toBe(languages.length);
 await checkbox.check();
 await dialog.locator('button').first().click();
 expect(await page.evaluate(()=>window.result)).toBe('cancel');
 expect(await page.evaluate(()=>window.writes)).toEqual([]);
 await dialog.locator('button').last().click();
 await expect(dialog.getByRole('alert')).toBeVisible();
 expect(await page.evaluate(()=>window.result)).toBe('cancel');
 await checkbox.uncheck();
 await dialog.locator('button').last().click();
 expect(await page.evaluate(()=>window.result)).toBe('enter');
 expect(await page.evaluate(()=>window.writes)).toEqual(['rememberNotice']);
});
test('MCP clients, privacy notice, keyboard, activity and responsive layout',async({page})=>{
 const bundle=await build({stdin:{contents:`
 import {createRoot} from 'react-dom/client';
 import {McpWindow,mcpText} from './src/McpWindow.jsx';
 const root=createRoot(document.getElementById('app'));
 window.render=lang=>{
   const strings=mcpText(lang);
   if(Object.values(strings).some(v=>!v))throw Error(lang);
   window.lang=lang;root.render(<McpWindow key={lang} lang={lang}/>);
   return strings.title;
 };`,resolveDir:process.cwd(),loader:'jsx'},bundle:true,jsx:'automatic',outdir:'out',write:false});
 await page.setContent('<style>*{box-sizing:border-box}body{margin:0}</style><div id="app"></div>');
 await page.evaluate(()=>{
   window.writes=0;
   Object.defineProperty(navigator,'clipboard',{value:{writeText:async text=>{window.copied=text;}}});
   window.chrome.webview={addEventListener:(type,fn)=>window.reply=fn,postMessage:m=>{
     const data={lang:window.lang};
     if(m.action==='inspect')data.clients=['codex','claude','deepseek'].map(client=>({
       client,state:client==='codex'&&window.codexState?window.codexState:client==='deepseek'&&window.guided?'guide':'ready'
     }));
     else if(m.action==='history')Object.assign(data,{rows:[{jobId:'job',session:'synthetic',op:'export_attachments',time:1,status:'running',client:'codex',processed:window.processed||8,total:123,live:true}],online:{}});
     else if(m.action==='details')data.directory='D:\\Synthetic';
     else if(m.action==='openDirectory')window.opened=m.jobId;
     else {
       if(m.client==='deepseek'&&m.action!=='copyArgs')window.guided=m.action==='add';
       if(m.client==='codex'&&m.action==='switch')window.codexState='restart';
       window.writes++;
     }
     window.reply({data:{id:m.id,status:'ok',data}});
   }};
 });
 for(const out of bundle.outputFiles)if(out.path.endsWith('.css'))await page.addStyleTag({content:out.text});else await page.addScriptTag({content:out.text});
 const titles=new Set(),intros=new Set();
 for(const [i,lang] of languages.entries()){
   const title=await page.evaluate(l=>window.render(l),lang);titles.add(title);
   await expect(page.locator('.mcp-clients header h1')).toHaveText(title);
   await expect(page.locator('.mcp-clients header h1 svg')).toHaveCount(1);
   await expect(page.locator('.mcp-clients header h1 + p')).toBeVisible();
   await expect(page.locator('.mcp > header,.mcp-back')).toHaveCount(0);
   await expect(page.locator('.mcp-client')).toHaveCount(3);
   await expect(page.locator('[data-client=codex] strong')).toContainText('ChatGPT');
   const guide=page.locator('.mcp-guide');
   await page.locator('.mcp-guide-link').click();
   await expect(guide).toBeVisible();
   await expect(guide.locator('.mcp-tools .mcp-log-link')).toHaveText(guideText(lang).back);
   await expect(guide.locator('#mcp-guide-title')).toBeFocused();
   if(lang==='zh-Hans')await expect(guide).toContainText('「用 OpenMailStudio」');
   await expect(page.locator('dialog[open]')).toHaveCount(0);
   await expect(page.locator('.mcp-log')).toBeHidden();
   await expect(guide.locator('ol > li')).toHaveCount(2);
   const intro=guide.locator('.mcp-examples h3 + p');
   await expect(intro).toHaveText(/\S/);
   if(lang==='zh-Hans'){
     await expect(intro).toContainText('部分示例');
     await expect(intro).toContainText('组合');
   }
   intros.add(await intro.textContent());
   const tip=guide.getByRole('note');
   await expect(tip).toBeVisible();
   await expect(tip.locator('strong')).toContainText('OpenMailStudio');
   for(const name of ['ChatGPT','Codex','Claude Desktop','DeepSeek Harness'])await expect(tip).toContainText(name);
   await expect(guide.locator('[role=note] + ol')).toHaveCount(1);
   await expect(guide.locator('li').first()).not.toContainText(guideText(lang).direct);
   await page.setViewportSize({width:365,height:640});
   const manual=guide.locator('details');
   await expect(manual.locator('p')).toBeHidden();
   await manual.locator('summary').click();
   await expect(manual.locator('p')).toBeVisible();
   await expect(manual).toContainText('openmailstudio');
   expect(await guide.locator('.mcp-guide-content').evaluate(el=>el.scrollWidth<=el.clientWidth+1)).toBe(true);
   await page.keyboard.press('Enter');
   await expect(manual.locator('p')).toBeHidden();
   expect(await tip.evaluate(el=>el.scrollWidth<=el.clientWidth+1&&
     el.getBoundingClientRect().bottom<=el.nextElementSibling.querySelector('li').getBoundingClientRect().top)).toBe(true);
   await page.setViewportSize({width:1120,height:780});
   if(lang==='zh-Hans'){
     await expect(tip).toContainText('无需打开 OpenMailStudio 主窗口');
     await expect(tip).toContainText('直接在对话里查邮件');
   }
   await expect(guide).toContainText('DeepSeek Harness');
   await expect(guide).toContainText('Claude Desktop');
   await expect(guide).toContainText('OpenMailStudio');
   const topics=guide.locator('.mcp-topics button'),examples=guide.locator('.mcp-example');
   await expect(topics).toHaveCount(5);
   const prompts=new Set();
   for(const [index,count] of [3,4,4,6,4].entries()){
     if(index)await topics.nth(index).click();
     await expect(topics.nth(index)).toHaveAttribute('aria-pressed','true');
     await expect(examples).toHaveCount(count);
     const lines=await guide.locator('.mcp-example>span').allTextContents();
     const standalone=index===0?1:index===4?0:count;
     expect(lines.slice(0,standalone).every(line=>line.includes('OpenMailStudio'))).toBe(true);
     expect(lines.slice(standalone).every(line=>!line.includes('OpenMailStudio'))).toBe(true);
     await expect(guide.locator('.mcp-followup')).toHaveCount(standalone<count?1:0);
     await expect(guide.locator('.mcp-thread .mcp-example')).toHaveCount(count-standalone);
     await expect(guide.locator('.mcp-first')).toHaveCount(index===0?1:0);
     await expect(intro).toBeVisible();
     for(const line of lines){
       expect(line).not.toMatch(/[{}\[\]]|undefined/);
       prompts.add(line);
     }
     if(index===0){
       expect(lines[0]).toContain('OpenMailStudio');
       const fields=await examples.first().locator('mark').allTextContents();
       expect(fields).toHaveLength(2);
       expect(fields).toContain('D:\\Mail\\sample.ost');
       if(lang==='zh-Hans')await expect(examples.nth(1).locator('mark')).toHaveText(['上个月','小林']);
       expect(lines[1]).not.toMatch(/PDF|附件|D:\\/);
       if(lang==='zh-Hans')expect(lines[1]).toBe('上个月小林发给我的光纤测试笔报价是多少？');
     }
     if(index===3){
       expect(lines[0]).toContain('sample.ost');
       expect(lines[3]).toContain('recovered.pst');
       expect(lines[5]).toContain('archive.pst');
     }
     for(const j of lang==='zh-Hans'?lines.keys():[0]){
       await examples.nth(j).locator('button').click();
       expect(await page.evaluate(()=>window.copied)).toBe(lines[j]);
       await expect(examples.nth(j).locator('button')).toHaveText(guideText(lang).copied);
     }
     expect(await guide.evaluate(el=>el.scrollWidth<=el.clientWidth+1)).toBe(true);
   }
   expect(prompts.size).toBe(21);
   await page.keyboard.press('Escape');
   await expect(guide).toBeHidden();
   await expect(page.locator('.mcp-log')).toBeVisible();
   await expect(page.locator('.mcp-guide-link')).toBeFocused();
   await expect(page.locator('.mcp-row')).toContainText('8 / 123');
   await page.locator('.mcp-client button').first().focus();
   await page.keyboard.press('Enter');
   await expect(page.getByRole('alertdialog')).toBeVisible();
   await expect(page.getByRole('alertdialog')).toContainText('OpenMailStudio');
   await expect(page.locator('.mcp-sharing')).toContainText('ChatGPT');
   await expect(page.locator('.mcp-sharing')).toContainText('Codex');
   await expect(page.getByRole('alertdialog')).not.toContainText('{app}');
   await page.keyboard.press('Escape');
   await expect(page.getByRole('alertdialog')).toHaveCount(0);
   for(const colorScheme of ['dark','light']){
     await page.emulateMedia({colorScheme});
     await expect(page.locator('main')).toHaveCSS('background-color','rgb(255, 255, 255)');
     await expect(page.locator('.mcp-clients')).toHaveCSS('background-color','rgb(245, 248, 252)');
     for(const [width,zoom] of [[850,1],[680,1.25],[560,1.5],[425,2]]){
       await page.setViewportSize({width,height:700});
       expect(await page.locator('main').evaluate((m,z)=>{
         m.style.zoom=z;
         const ok=m.scrollWidth<=m.clientWidth+1;
         m.style.zoom='';
         return ok;
       },zoom),lang+' '+width).toBeTruthy();
     }
   }
 }
 expect(intros.size).toBe(languages.length);
 expect(titles.size).toBeGreaterThanOrEqual(9);
 await page.locator('.mcp-summary').click();
 await expect(page.locator('.mcp-detail')).toContainText('D:\\Synthetic');
 await page.locator('.mcp-guide-link').click();
 await page.evaluate(()=>window.processed=12);
 await expect(page.locator('.mcp-row')).toContainText('12 / 123');
 await page.locator('.mcp-guide .mcp-tools .mcp-log-link').click();
 await expect(page.locator('.mcp-detail')).toBeVisible();
 await expect(page.locator('.mcp-row')).toContainText('12 / 123');
 expect(await page.evaluate(()=>window.opened)).toBeUndefined();
 await page.locator('.mcp-detail button').first().click();
 expect(await page.evaluate(()=>window.opened)).toBe('job');
 expect(await page.evaluate(()=>window.writes)).toBe(0);
 await page.evaluate(()=>{
   window.originalPost=window.chrome.webview.postMessage;
   window.chrome.webview.postMessage=m=>{
     const rows=[
       {jobId:'3',op:'search_messages',time:1,end:2,session:'CCCC4567',client:'codex',live:true,status:'partial',processed:5,
         detail:{query:'测试关键词',recipient:'Alex',from:'2026-11-01',until:'2026-11-30',includeBody:true,unknown:2}},
       {jobId:'2',op:'disconnect',time:1,end:2,session:'BBBB2345',client:'codex',status:'disconnected'},
       {jobId:'1',op:'disconnect',time:1,end:2,session:'EEEE1234',client:'codex',status:'interrupted'},
       {jobId:'0',op:'search_messages',time:1,end:2,session:'AAAA1234',client:'codex',status:'succeeded',processed:0}
     ];
     window.reply({data:{id:m.id,status:'ok',data:m.action==='history'?{rows,online:{codex:2}}:{}}});
   };
   window.render('zh');
 });
 const entries=page.locator('.mcp-summary');
 await expect(entries).toHaveCount(4);
 await expect(entries.nth(0)).toContainText('关键词 测试关键词');
 await expect(entries.nth(0)).toContainText('命中 5');
 await expect(entries.nth(1)).toContainText('会话正常结束');
 await expect(entries.nth(1)).toContainText('BBBB2345');
 await expect(entries.nth(2)).toContainText('会话意外中断');
 await expect(entries.nth(3)).toContainText('命中 0');
 await entries.nth(0).click();
 const detail=page.locator('.mcp-detail');
 for(const label of ['收件人','搜索正文','开始日期','结束日期','无法确认'])await expect(detail).toContainText(label);
 await expect(detail).not.toContainText('已保存');
 await detail.locator('button').click();
 expect(await page.evaluate(()=>window.copied)).not.toContain('测试关键词');
 await entries.nth(3).click();
 await expect(detail).toContainText('查询条件和路径未保留');
 await page.evaluate(()=>{window.chrome.webview.postMessage=window.originalPost;window.render('en');});
 await expect(page.locator('.mcp-client')).toHaveCount(3);
 await page.setViewportSize({width:1240,height:780});
 await page.evaluate(()=>document.getElementById('app').style.cssText='height:100vh;display:flex');
 for(const panel of ['.mcp-log','.mcp-guide']){
   if(panel==='.mcp-guide')await page.locator('.mcp-guide-link').click();
   const box=await page.locator(panel).boundingBox();
   expect(box.y).toBe(0);
   expect(box.height).toBe(780);
   expect(box.x+box.width).toBe(1240);
   const intro=page.locator('.mcp-intro');
   const title=await intro.locator('h1').boundingBox();
   expect((await intro.locator('p').boundingBox()).y).toBeGreaterThanOrEqual(title.y+title.height);
 }
 await page.setViewportSize({width:1920,height:840});
 const card=await page.locator('.mcp-examples').boundingBox();
 expect(card.width).toBe(960);
 const area=await page.locator('.mcp-guide-content').boundingBox();
 expect(Math.abs((card.x-area.x)*2+card.width-area.width)).toBeLessThan(20);
 await page.locator('.mcp-guide-link').click();
 for(const lang of languages){
   await page.evaluate(l=>window.render(l),lang);
   await expect(page.locator('main')).toHaveAttribute('lang',lang);
   for(const [client,name] of [['codex','ChatGPT'],['claude','Claude Desktop'],['deepseek','DeepSeek Harness']]){
     const row=page.locator('[data-client='+client+']');
     await row.locator('button').last().click();
     await expect(page.locator('.mcp-sharing')).toContainText(name);
     if(lang==='zh-Hans')await expect(page.getByRole('alertdialog')).toContainText('不会上传邮件或附件');
     await page.getByRole('alertdialog').locator('button').last().click();
     const status=client==='deepseek'?page.getByRole('status'):row.getByRole('status');
     await expect(status).toContainText(client==='deepseek'?'openmailstudio':name);
     await expect(status).toContainText(guideText(lang).direct);
     if(client==='deepseek'){
       await expect(row.locator('button')).toHaveCount(3);
       await row.locator('button').nth(1).click();
       await expect(status).toContainText(guideText(lang).direct);
       await row.locator('button').last().click();
       await page.getByRole('alertdialog').locator('button').last().click();
       await expect(row.locator('button')).toHaveCount(1);
       await expect(status).toContainText('DeepSeek Harness');
       await expect(status).toContainText('openmailstudio');
       await expect(status).not.toContainText('stdio');
       await expect(status).not.toContainText(guideText(lang).direct);
     }
   }
 }
 await page.evaluate(()=>{
   window.writes=0;
   window.codexState='other_build';
   window.render('zh-Hans');
 });
 const codex=page.locator('[data-client=codex]');
 await expect(codex).toContainText('已配置其他版本');
 const switchButton=codex.getByRole('button',{name:'切换到此版本'});
 await switchButton.click();
 const confirm=page.getByRole('alertdialog');
 await expect(confirm).toContainText('撤销另一版本的授权');
 await confirm.getByRole('button',{name:'取消'}).click();
 expect(await page.evaluate(()=>window.writes)).toBe(0);
 await switchButton.click();
 await confirm.getByRole('button',{name:'切换到此版本'}).click();
 await expect(codex.getByRole('button',{name:'移除配置'})).toBeVisible();
 await expect(codex.getByRole('status')).toContainText('Codex');
 expect(await page.evaluate(()=>window.writes)).toBe(1);
});
