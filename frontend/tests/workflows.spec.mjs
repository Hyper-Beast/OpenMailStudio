import {test,expect} from '@playwright/test';
import {languages,translate} from '../src/locale.mjs';
import {build} from 'esbuild';
const t=translate('zh-Hans');
test('folder export fits narrow windows in all languages and respects available formats',async({page})=>{
  const bundle=await build({stdin:{contents:`
    import {createRoot} from 'react-dom/client';
    import {FolderExport} from './src/FolderExport.jsx';
    import {translate} from './src/locale.mjs';
    import './src/workspace.css';
    import './src/desktop.css';
    const root=createRoot(document.body.appendChild(document.createElement('div')));
    const folders=[{nid:10,name:'Archive'.repeat(18),normal:0},{nid:11,parent:10,name:'Team',normal:5}];
    window.showExport=(lang,msg)=>root.render(<FolderExport key={lang} target={{nid:10,point:{getBoundingClientRect:()=>new DOMRect(10,10,0,0)}}}
      folders={folders} t={translate(lang)} file={{export_msg:msg,export_eml:!msg}} close={()=>root.render(null)}/>);
  `,loader:'jsx',resolveDir:process.cwd()},loader:{'.png':'dataurl'},jsx:'automatic',bundle:true,write:false,outdir:'out'});
  await page.setViewportSize({width:360,height:600});
  await page.addStyleTag({content:bundle.outputFiles.find(f=>f.path.endsWith('.css')).text});
  await page.addScriptTag({content:bundle.outputFiles.find(f=>f.path.endsWith('.js')).text});
  for(const [i,lang] of languages.entries()){
    const ui=translate(lang);
    await page.evaluate(([lang,msg])=>window.showExport(lang,msg),[lang,i%2===1]);
    await page.getByRole('menuitem',{name:ui('exportFolder')}).click();
    const dialog=page.getByRole('dialog',{name:ui('exportFolder')});
    await expect(dialog).not.toContainText(/…|\.{3}/);
    await expect(dialog.getByRole('radio')).toHaveCount(1);
    await expect(dialog.getByRole('radio',{name:i%2?'MSG':'EML'})).toBeChecked();
    const save=dialog.getByRole('button',{name:ui('pickExportFolder')});
    await expect(save).toBeDisabled();
    await dialog.getByRole('checkbox').check();
    await expect(save).toBeEnabled();
    await expect(dialog).toContainText(ui('exportCount',5));
    expect(await dialog.evaluate(d=>d.scrollWidth<=d.clientWidth)).toBe(true);
    await page.keyboard.press('Escape');
    await expect(dialog).toHaveCount(0);
  }
});
test('folder context scope and explicit named search across two mailboxes',async({page})=>{
  await page.addInitScript(()=>{
    Object.defineProperty(navigator,'languages',{value:['zh-CN'],configurable:true});
    let fn,session=0,presets=[];
    window.sent=[];
    window.chrome={webview:{addEventListener:(_,f)=>fn=f,postMessage:m=>{
      let data={};window.sent.push(m);
      const id=session*10;
      if(m.op==='pick'){++session;data={source_kind:'pst',folders:2,name:'test.pst',export_eml:true,export_msg:true};}
      if(m.op==='folders')data={total:2,folders:[{nid:id,parent:0,name:'Parent',normal:21},{nid:id+1,parent:id,name:'Child',normal:3}]};
      if(m.op==='page')data={offset:0,total:0,items:[]};
      if(m.op==='preset_save')presets=[{name:m.name,...m.preset}];
      if(m.op==='preset_delete')presets=[];
      if(m.op.startsWith('preset_'))data={presets};
      if(m.op==='search')data={token:1,finished:true,matches:0,scanned:0};
      queueMicrotask(()=>fn({data:{id:m.id,status:'ok',session,data}}));
    }}};
  });
  await page.goto('about:blank');
  await page.setContent('<div id="root"></div>');
  const bundle=await build({entryPoints:['src/Desktop.jsx'],bundle:true,write:false,jsx:'automatic',format:'iife',define:{__OPENMAILSTUDIO_VERSION__:'"test"'},loader:{'.css':'empty','.png':'dataurl'}});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await page.getByRole('button',{name:t('openOst'),exact:true}).click();
  await page.locator('[data-folder="10"]').click({button:'right'});
  await page.getByRole('menuitem',{name:t('exportFolder')}).click();
  const modal=page.getByRole('dialog',{name:t('exportFolder')});
  await expect(modal).not.toContainText(/…|\.{3}/);
  await expect(modal.getByRole('radio',{name:'EML'})).toBeChecked();
  await modal.getByRole('radio',{name:'MSG'}).check();
  await expect(modal).toContainText(t('childMailCount',3));
  await expect(page.getByRole('dialog')).toContainText(t('exportCount',21));
  await page.getByLabel(t('includeSubfolders')).check();
  await expect(page.getByRole('dialog')).toContainText(t('exportCount',24));
  await expect(modal.getByRole('radio',{name:'MSG'})).toBeChecked();
  await modal.getByRole('button',{name:t('pickExportFolder')}).click();
  expect(await page.evaluate(()=>window.sent.some(m=>m.op==='folder_batch_begin'))).toBe(true);
  await page.keyboard.press('Escape');
  await page.getByRole('combobox').first().fill('中文');
  const options=()=>page.getByRole('button',{name:t('options'),exact:true}).click();
  await options();
  await page.locator('input[type=date]').first().fill('2026-01-02');
  await page.locator('input[type=date]').first().press('Alt+ArrowDown');
  const calendar=page.locator('.date-panel');
  await expect(calendar).toBeVisible();
  await calendar.getByText('12',{exact:true}).first().click();
  await expect(page.locator('input[type=date]').first()).toHaveValue('2026-01-12');
  await page.locator('input[type=date]').first().fill('2026-01-02');
  await page.locator('input[type=date]').nth(1).fill('2026-01-05');
  const presets=()=>page.locator('.preset-list-trigger').click();
  await page.locator('.preset-save-trigger').click();
  await page.getByLabel(t('presetName')).fill('一月');
  await page.locator('.preset-submit').click();
  const stored=await page.evaluate(()=>window.sent.find(m=>m.op==='preset_save').preset);
  expect(stored).toEqual({scope:'folder',include:false,query:'中文',draft:{dateMin:'2026-01-02',dateEnd:'2026-01-05'}});
  await page.locator('.mailbox-menu').click();
  await page.getByRole('menuitem',{name:t('openOst'),exact:true}).click();
  await expect(page.locator('[data-folder="20"]')).toBeVisible();
  await options();await presets();
  await page.locator('.preset-use').filter({hasText:'一月'}).click();
  const search=await page.evaluate(()=>window.sent.find(m=>m.op==='search'));
  expect(search).toMatchObject({session:2,nid:20,query:'中文'});
  expect(search.criteria.dateEnd).toBeGreaterThan(search.criteria.dateMin);
  await options();await presets();
  await page.locator('.preset-remove').click();
  await page.locator('.preset-confirm').click();
  await expect(page.locator('.preset-use')).toHaveCount(0);
});

test('conversion result shows only evidence for the accepted run',async({page})=>{
  await page.route('http://workspace.test/convert.html',route=>route.fulfill({contentType:'text/html',body:'<div id="root"></div>'}));
  await page.addInitScript(()=>{
    const state={lang:'zh-Hans',phase:'incomplete',processed:6,finished:true,
      outcomes:{converted_normal:2,converted_fai:1,skipped_corrupt:1,skipped_unsupported:1,failed:1,source_gaps:1,unknown_source_populations:0}};
    let on;
    window.chrome={webview:{addEventListener:(_,fn)=>on=fn,postMessage:m=>{
      const data=m.op==='convert_info'?state:{report:{run_id:'synthetic-run'},path:'result.report.json',items:'result.items.jsonl'};
      queueMicrotask(()=>on({data:{id:m.id,status:'ok',data}}));
    }}};
    window.finishWithoutReport=()=>on({data:{id:0,status:'conversion',data:{lang:'zh-Hans',phase:'failed',finished:true}}});
  });
  await page.goto('http://workspace.test/convert.html');
  const bundle=await build({entryPoints:['src/Desktop.jsx'],bundle:true,write:false,jsx:'automatic',format:'iife',
    define:{__OPENMAILSTUDIO_VERSION__:'"test"'},loader:{'.css':'empty','.png':'dataurl'}});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await expect(page.getByText(t('runCounts',3,2,1))).toBeVisible();
  await expect(page.getByText(t('skipReasons',1,1))).toBeVisible();
  await expect(page.getByText(t('runEvidence'))).toBeVisible();
  await page.getByRole('button',{name:t('runReport')}).click();
  await expect(page.locator('pre')).toContainText('synthetic-run');
  await page.evaluate(()=>window.finishWithoutReport());
  await expect(page.getByText(t('noRunReport'))).toBeVisible();
  await expect(page.getByText(t('runEvidence'))).toHaveCount(0);
  await expect(page.getByRole('button',{name:t('runReport')})).toHaveCount(0);
  await expect(page.locator('pre')).toHaveCount(0);
});
