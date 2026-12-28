import {test,expect} from '@playwright/test';
import {join} from 'node:path';
import {languages,translate} from '../src/locale.mjs';
import {messages} from '../src/supportStrings.mjs';

const assets=process.env.OPENMAILSTUDIO_UI_ASSETS;
const base='https://workspace.openmailstudio.invalid/';
test.skip(!assets,'Build the desktop workspace and set OPENMAILSTUDIO_UI_ASSETS');

async function load(page,lang,name='index'){
  await page.route(base+'**',route=>{
    const file=new URL(route.request().url()).pathname.slice(1);
    return route.fulfill({path:join(assets,file.endsWith('.html')?'index.html':file)});
  });
  await page.addInitScript(language=>{
    Object.defineProperty(navigator,'languages',{value:[language]});
    const listeners=[];
    window.requests=[];
    window.signal=(status,data,id=0)=>listeners.forEach(cb=>cb({data:{id,status,data,session:1}}));
    const counts={pst:0,ost:0};
    window.chrome={webview:{addEventListener:(_,cb)=>listeners.push(cb),postMessage:m=>{
      window.requests.push(m);
      if(m.op==='support_count'){
        if(++counts[m.event]===2&&m.event==='ost')window.signal('support',{kind:'ost'});
        return;
      }
      if(m.op==='support_repair_result'){
        if(counts.pst===2)window.signal('support',{kind:'pst'});
        return;
      }
      const data={
        recent_list:{files:[],revision:1},
        recovery_info:{lang:language,source:'demo.pst',revision:1},
        recovery_scan:{source_kind:'pst',folders:1,recovery:{confirmed:15,ambiguous:0,unreadable:0}},
        rebuild_pst:{destination:'demo-fixed.pst'},
        convert_info:{lang:language,phase:'conversion'}
      }[m.op]||{};
      const status=m.op==='rebuild_pst'&&window.cancelSave?'dismissed':
        m.op==='support_open'&&window.blockOpen?'error':'ok';
      queueMicrotask(()=>window.signal(status,data,m.id));
    }}};
  },lang);
  await page.goto(base+name+'.html');
}
async function shot(page,selector,name){
  if(process.env.OPENMAILSTUDIO_UI_SHOTS)
    await page.locator(selector).screenshot({path:join(process.env.OPENMAILSTUDIO_UI_SHOTS,name+'.png')});
}
for(const lang of languages)test('About, notices and donation reminder '+lang,async({page})=>{
  const t=translate(lang),m=messages(lang);
  await page.setViewportSize({width:940,height:628});
  await load(page,lang);
  const about=page.locator('.about-product'),pill=about.locator('.licensePill');
  await page.locator('.about-trigger').click();
  await expect(pill).toHaveText(t('aboutLicenses'));
  await expect(about).not.toContainText('GPL-3.0-only');
  await expect(about.locator('.features li')).toHaveText(m.features);
  await expect(about.locator('.giving h3')).toHaveText(m.support);
  await expect(about.locator('.ways button')).toHaveCount(2);
  expect(await about.evaluate(el=>el.scrollWidth<=el.clientWidth)).toBeTruthy();
  await shot(page,'.about-product',lang+'-about');
  await pill.click();
  await expect(about.locator('.project-license h3')).toHaveText('OpenMailStudio · GPL-3.0-only');
  expect(await page.evaluate(()=>{
    const entries=JSON.parse(document.getElementById('component-notices').content.textContent);
    const texts=[...document.querySelectorAll('#licenses pre')].map(e=>e.textContent);
    return entries.length===texts.length && entries.length>1 && entries.every(x=>texts.includes(x.terms)) &&
      document.querySelector('.third-party small').textContent===String(entries.length-1);
  })).toBeTruthy();
  await shot(page,'.about-product',lang+'-licenses');
  await about.locator('.project-license summary').click();
  await expect(about.locator('.project-license pre')).toContainText('GNU GENERAL PUBLIC LICENSE');
  await page.keyboard.press('Escape');
  await expect(pill).toBeFocused();
  await about.locator('.ways button').first().click();
  await page.evaluate(()=>window.signal('support',{kind:'general'}));
  await expect(page.locator('dialog[open]')).toHaveCount(1);
  await about.locator('.about-actions button').click();
  const modal=page.locator('.thanks');
  await expect(modal).toContainText(m.general);
  await expect(modal.locator('h2')).toHaveText(m.thanks);
  await expect(modal.locator('.askActions button')).toHaveText(m.later);
  await shot(page,'.thanks',lang+'-reminder');
  await page.setViewportSize({width:460,height:510});
  expect(await modal.evaluate(el=>el.scrollWidth<=el.clientWidth)).toBeTruthy();
  await modal.getByRole('checkbox').check();
  await modal.locator('.ways button').last().click();
  await expect(modal).toHaveCount(0);
  const ops=await page.evaluate(()=>window.requests.filter(m=>m.op.startsWith('support_')));
  expect(ops.map(m=>m.op)).toEqual(['support_count','support_open','support_open','support_disable']);
  expect(ops[0].event).toBe('launch');
  expect(ops.slice(1,3).map(m=>m.channel)).toEqual(['paypal','kofi']);
});

test('Only completed conversion runs count, once per run',async({page})=>{
  await load(page,'zh-Hans','convert');
  await page.locator('.convert-page').waitFor();
  await page.evaluate(()=>{
    for(const [run,phase] of [[1,'failed'],[2,'incomplete'],[3,'stopped'],[4,'complete'],[4,'complete']])
      window.signal('conversion',{lang:'zh-Hans',run,phase,finished:true});
  });
  expect(await page.evaluate(()=>window.requests.filter(m=>m.op==='support_count').map(m=>m.event))).toEqual(['ost']);
  await page.evaluate(()=>window.signal('conversion',{lang:'zh-Hans',run:5,phase:'complete',finished:true}));
  await expect(page.locator('.thanks')).toContainText(messages('zh-Hans').ost);
  await page.evaluate(()=>{window.blockOpen=true;});
  await page.locator('.ways button').first().click();
  await expect(page.locator('.support-error')).toBeVisible();
  await page.keyboard.press('Escape');
  await expect(page.locator('.thanks')).toHaveCount(0);
});

test('Repair reminder follows the second successful save and never covers the result',async({page})=>{
  await load(page,'zh-Hans','recovery');
  const action=page.locator('.convert-primary');
  await action.click();
  await expect(page.locator('.recovery-results')).toBeVisible();
  await page.evaluate(()=>{window.cancelSave=true;});
  await action.click();
  await page.evaluate(()=>{window.cancelSave=false;});
  for(let i=1;i<=2;i++){
    await action.click();
    await expect(page.locator('.recovery-prompt')).toBeVisible();
    expect(await page.evaluate(()=>window.requests.filter(m=>m.op==='support_count').length)).toBe(i);
    await expect(page.locator('.thanks')).toHaveCount(0);
    await page.locator('.recovery-prompt button').first().click();
  }
  await expect(page.locator('.thanks')).toContainText(messages('zh-Hans').pst);
  await page.locator('.askActions button').click();
  await expect(page.locator('.thanks')).toHaveCount(0);
});
