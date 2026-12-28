import {test,expect} from '@playwright/test';
import {readFile} from 'node:fs/promises';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';

const root=new URL('../',import.meta.url);
test('multiline search excerpts fit one row at narrow widths and enlarged text',async({page})=>{
  const bundle=await build({stdin:{contents:`import React from 'react';import {createRoot} from 'react-dom/client';
    import {SearchExcerpt} from './src/SearchExcerpt.jsx';
    const value={field:'body',before:'prefix\u005cnserial\u005cnlink ',term:'维修',after:'\u005cr\u005cn123\u005cnhttps://example.invalid/long\u005cnnext',possible:true};
    createRoot(document.getElementById('root')).render(<div className="message-row" style={{height:86}}><div className="row-lines"><div>Sender</div><div>Subject</div><small><SearchExcerpt value={value} t={k=>k} compact terms={{body:['维修']}}/></small></div></div>);`,
    resolveDir:fileURLToPath(root),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.setContent('<div id="root" style="position:relative;width:240px"></div>');
  for(const name of ['workspace.css','desktop.css'])await page.addStyleTag({content:await readFile(new URL('src/'+name,root),'utf8')});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await expect(page.locator('.compact-excerpt')).toBeVisible();
  await page.addStyleTag({content:'.row-lines{font-size:20px}.row-lines small{font-size:20px}'});
  const bounds=await page.locator('.compact-excerpt').evaluate(el=>({height:el.getBoundingClientRect().height,line:parseFloat(getComputedStyle(el).lineHeight),text:el.textContent}));
  expect(bounds.height).toBeLessThanOrEqual(bounds.line+1);
  expect(bounds.text).not.toContain('extraBodyHit');
  expect(bounds.text).not.toMatch(/[\r\n]/);
  await expect(page.locator('.search-hit')).toHaveText('维修');
});

test('formatted body highlights literal terms across inline tags without changing mail DOM',async({page})=>{
  const header=await readFile(new URL('../../src/gui/workspace_search.h',import.meta.url),'utf8').catch(()=> '');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)?.[1] || '()=>{}';
  await page.setContent(`<style>.off{display:none}</style><p id="body">维<b>修</b> and SoLiD &amp; &lt;tag&gt;</p><p class="off">维修</p><p style="opacity:0">维修</p><p style="visibility:hidden">维修 <span style="visibility:visible">VISIBLE</span></p><p>维</p><p>修</p><p>维<br>修</p>`);
  const result=await page.evaluate(({source})=>{
    const before=document.body.innerHTML;
    const apply=eval('('+source+')');apply(['维修','solid','<tag>','visible']);
    const texts=()=>Array.from(CSS.highlights.get('openmailstudio-search')||[],r=>r.toString());
    const first=texts();apply(['AND'],'https://mail.invalid/stale');const stale=texts();apply(['AND']);const changed=texts();apply([]);
    return {first,stale,changed,cleared:texts(),unchanged:before===document.body.innerHTML};
  },{source});
  expect(result.first).toEqual(['维修','SoLiD','<tag>','VISIBLE']);expect(result.stale).toEqual(result.first);
  expect(result.changed).toEqual(['and']);expect(result.cleared).toEqual([]);expect(result.unchanged).toBe(true);
});

test('host highlighting works with document scripts and bridges disabled',async({browser})=>{
  const header=await readFile(new URL('../../src/gui/workspace_search.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  const context=await browser.newContext({javaScriptEnabled:false});
  try {
    const page=await context.newPage();
    await page.route('https://mail.invalid/**',route=>route.fulfill({contentType:'text/html; charset=utf-8',headers:{
      'Content-Security-Policy':"default-src 'none'; script-src 'none'; connect-src 'none'; style-src 'unsafe-inline'; sandbox allow-same-origin"},
      body:'<!doctype html><div style="height:1300px"></div><p onclick="window.mailRan=true">维<b>修</b> &quot;literal&quot;</p><div style="height:1400px"></div><p>维修</p><script>window.mailRan=true</script>'}));
    await page.goto('https://mail.invalid/1/document');
    const result=await page.evaluate(({source})=>{
      const apply=eval('('+source+')');apply(['"literal"','维修',"');globalThis.mailRan=true;//"],location.href);
      const hits=[...CSS.highlights.get('openmailstudio-search')],rect=hits[0].getClientRects()[0];
      const delta=Math.abs(rect.top+rect.height/2-innerHeight/2);
      scrollTo(0,100);apply(['absent'],location.href);
      return {hits:hits.map(r=>r.toString()),delta,noHitScroll:scrollY,mailRan:globalThis.mailRan===true,bridge:!!globalThis.chrome?.webview};
    },{source});
    expect(result.delta).toBeLessThan(3);
    expect(result).toMatchObject({hits:['维修','"literal"','维修'],noHitScroll:100,mailRan:false,bridge:false});
  } finally {await context.close();}
});

test('plain search result centers only its first body hit and leaves manual scrolling alone',async({page})=>{
  const bundle=await build({stdin:{contents:`import {createRoot} from 'react-dom/client';
    import {PlainBody} from './src/PlainBody.jsx';
    const root=createRoot(document.querySelector('.reading'));
    const text='before\\n'.repeat(90)+'first hit\\n'+'between\\n'.repeat(80)+'later hit\\n'+'after\\n'.repeat(90);
    const body=['later','first'];window.draw=(search)=>root.render(<PlainBody text={text} terms={search?body:undefined}/>);draw(true);`,
    resolveDir:fileURLToPath(root),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.setContent('<input id="query"><div class="reading" style="height:260px;overflow:auto;display:none"></div>');
  await page.addStyleTag({content:'.plain-body{white-space:pre-wrap;line-height:20px}'});
  await page.locator('input').focus();await page.addScriptTag({content:bundle.outputFiles[0].text});
  const pane=page.locator('.reading'),hits=pane.locator('mark');
  await expect(hits).toHaveText(['first','later']);
  await pane.evaluate(el=>el.style.display='block');
  await expect.poll(()=>hits.first().evaluate(hit=>{
    const a=hit.getBoundingClientRect(),b=hit.closest('.reading').getBoundingClientRect();
    return Math.abs((a.top+a.bottom-b.top-b.bottom)/2);
  })).toBeLessThan(3);
  await expect(page.locator('input')).toBeFocused();
  await pane.evaluate(el=>{el.scrollTop=90;window.draw(true);});
  await expect.poll(()=>pane.evaluate(el=>el.scrollTop)).toBe(90);
  await page.evaluate(()=>window.draw(false));await expect(hits).toHaveCount(0);
  expect(await pane.evaluate(el=>el.scrollTop)).toBe(90);
});
