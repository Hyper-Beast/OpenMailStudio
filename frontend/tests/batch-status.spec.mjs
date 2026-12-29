import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {translate} from '../src/locale.mjs';
const t=translate('zh-Hans');

test('5,098 selected messages show live progress, grouped failures and separate warnings',async({page},info)=>{
  const bundle=await build({stdin:{contents:`
    import {useState} from 'react';
    import {createRoot} from 'react-dom/client';
    import {FluentProvider,webLightTheme} from '@fluentui/react-components';
    import {saveRows} from './src/RowSaveMenu.jsx';
    import {FileNotifications} from './src/FileNotifications.jsx';
    import {translate} from './src/locale.mjs';
    import './src/workspace.css';
    import './src/desktop.css';
    const t=translate('zh-Hans');
    function App(){
      const [value,notify]=useState();
      window.start=()=>saveRows(1,new Map(Array.from({length:5098},(_,i)=>[i+1,i===3?'':'Project update '+(i+1)])),'eml',notify);
      return <FluentProvider theme={webLightTheme}><FileNotifications value={value} t={t}/></FluentProvider>;
    }
    createRoot(document.getElementById('root')).render(<App/>);`,
    loader:'jsx',resolveDir:process.cwd()},jsx:'automatic',bundle:true,write:false,outdir:'out',loader:{'.png':'dataurl'}});
  await page.setViewportSize({width:780,height:760});
  await page.setContent('<div id="root"></div>');
  await page.evaluate(()=>{
    let emit;
    Object.defineProperty(navigator,'clipboard',{value:{writeText:text=>{window.copied=text;}}});
    window.chrome={webview:{addEventListener:(_,fn)=>emit=fn,postMessage:m=>{
      const reply=(status='ok',data={})=>queueMicrotask(()=>emit({data:{id:m.id,status,data}}));
      if(m.op==='batch_entry'){
        if(m.nid<=4)return reply('error',{code:'eml_export.header_control'});
        if(m.nid===5098)return reply('error',{code:'eml_export.date'});
        const saved=()=>reply('ok',{notices:['eml_export.rtf_body','eml_export.address_missing']});
        if(m.nid===2_500||m.nid===2_501){window.resume=saved;return;}
        return saved();
      }
      reply();
    }}};
  });
  await page.addStyleTag({content:bundle.outputFiles.find(f=>f.path.endsWith('.css')).text});
  await page.addScriptTag({content:bundle.outputFiles.find(f=>f.path.endsWith('.js')).text});
  await page.waitForFunction(()=>!!window.start);
  await page.evaluate(()=>{window.finished=window.start();});
  await page.waitForFunction(()=>!!window.resume);
  await expect(page.getByRole('progressbar')).toBeVisible();
  await page.waitForTimeout(150);
  await page.evaluate(()=>window.resume());
  const toast=page.locator('.file-toast');
  await expect(toast).toContainText(t('batchProcessed',2500,5098));
  await expect(toast).toContainText(t('batchCounts',2496,4));
  await expect(toast).toContainText('Project update 2501');
  await toast.screenshot({path:info.outputPath('progress.png'),animations:'disabled'});
  await page.evaluate(()=>{window.resume();return window.finished;});
  await expect(toast).toContainText(t('batchMailResult',5093,5098));
  await expect(toast).toContainText(t('skippedCount',5));
  await expect(toast).toContainText(t('batchHeaderControl'));
  await expect(toast).toContainText(t('batchDate'));
  await expect(toast.locator('section li')).toHaveCount(5);
  await expect(toast).toContainText(t('viewer_no_subject'));
  await expect(toast.getByText(t('mailRtfBody'),{exact:false})).not.toBeVisible();
  await toast.screenshot({path:info.outputPath('result.png'),animations:'disabled'});
  await toast.getByRole('button',{name:t('batchCopy')}).click();
  const text=await page.evaluate(()=>window.copied);
  expect(text).toContain('Project update 5098');
  expect(text).toContain('ID 4');
  expect(text).not.toContain('Project update 2501');
  await toast.getByText(t('batchNotes',5093)).click();
  await toast.getByText(t('mailRtfBody'),{exact:false}).click();
  await expect(toast.locator('.batch-notes li:visible')).toHaveCount(10);
  await toast.getByRole('button',{name:t('next')}).click();
  await expect(toast.locator('.batch-notes li:visible').first()).toContainText('ID 15');
  await page.setViewportSize({width:360,height:560});
  expect(await toast.evaluate(el=>el.scrollWidth<=el.clientWidth)).toBe(true);
});
