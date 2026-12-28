import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';
import {translate} from '../src/locale.mjs';

test('resource controls show available RAM and apply CPU and memory shares separately',async({page})=>{
  const t=translate('zh-Hans');
  await page.setContent('<style>.native-body-slot{height:300px;width:400px}.reading{height:350px;width:450px}</style><div id="root"></div>');
  await page.evaluate(()=>{
    window.calls=[];window.listeners=[];
    const interval=window.setInterval;
    window.setInterval=(fn,ms,...args)=>{
      if(ms===5000)window.pollResources=fn;
      return interval(fn,ms,...args);
    };
    window.info={available:4*1073741824,logical:8,memory_percent:25,cpu_percent:50,
      committed:100*1048576,budget:1073741824,threads:4,deferred:false};
    window.chrome={webview:{addEventListener:(_,fn)=>window.listeners.push(fn),postMessage:m=>{
      window.calls.push(m);
      if(m.op==='resource_info' && window.holdPoll){
        window.releasePoll=()=>window.listeners.forEach(fn=>fn({data:{id:m.id,status:'ok',data:window.info}}));
        return;
      }
      if(m.op==='resource_settings' && window.failNext) {
        window.failNext=false;
        queueMicrotask(()=>window.listeners.forEach(fn=>fn({data:{id:m.id,status:'error',data:{code:'busy'}}})));
        return;
      }
      if(m.op==='resource_settings') window.info={...window.info,...m,threads:2,budget:1536*1048576,deferred:true};
      queueMicrotask(()=>window.listeners.forEach(fn=>fn({data:{id:m.id,status:'ok',data:window.info}})));
    }}};
  });
  const bundle=await build({stdin:{contents:`import React from 'react';import {createRoot} from 'react-dom/client';
    import {ResourceStatus} from './src/ResourceStatus.jsx';import {BodyViewport} from './src/BodyViewport.jsx';import {translate} from './src/locale.mjs';
    const t=translate('zh-Hans');const setPhase=()=>{};
    createRoot(document.getElementById('root')).render(<><main className="workspace"><section className="reading"><BodyViewport session={1} nid={10} phase="shown" setPhase={setPhase} t={t}/></section></main><ResourceStatus t={t}/></>);`,
    resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await expect(page.locator('summary')).toContainText(t('resourceSummary',100,1024,4));
  await page.locator('summary').click();
  await expect.poll(()=>page.evaluate(()=>window.calls.filter(m=>m.op==='body_rect').at(-1)?.right)).toBe(0);
  await expect(page.getByText(t('resourceAvailable','4.0',8))).toBeVisible();
  for(const label of ['resourceMemory','resourceCpu'])
    await expect(page.getByLabel(t(label)).locator('option')).toHaveText(['25%','50%','75%']);
  await page.getByLabel(t('resourceMemory')).selectOption('50');
  await page.getByLabel(t('resourceCpu')).selectOption('25');
  await page.evaluate(()=>{window.holdPoll=true;window.pollResources();});
  await expect(page.getByRole('button',{name:t('resourceApply'),exact:true})).toBeDisabled();
  await page.evaluate(()=>{window.holdPoll=false;window.releasePoll();});
  await page.getByRole('button',{name:t('resourceApply'),exact:true}).click();
  await expect(page.locator('summary')).toContainText(t('resourceSummary',100,1536,2));
  await expect(page.locator('details')).not.toHaveAttribute('open');
  await expect(page.locator('summary')).toBeFocused();
  await expect.poll(()=>page.evaluate(()=>window.calls.filter(m=>m.op==='body_rect').at(-1)?.right)).toBeGreaterThan(0);
  // A native child WebView must not cover a floating toast in the shell.
  const before=await page.evaluate(()=>window.calls.filter(m=>m.op==='body_rect').at(-1).bottom);
  await page.evaluate(()=>{
    const toast=document.createElement('div');toast.className='file-toast';
    toast.style.cssText='position:fixed;left:0;top:200px;width:400px;height:100px';
    document.body.append(toast);window.dispatchEvent(new Event('workspace-toast-change'));
  });
  await expect.poll(()=>page.evaluate(()=>window.calls.filter(m=>m.op==='body_rect').at(-1)?.bottom)).toBeLessThanOrEqual(192);
  await page.evaluate(()=>{document.querySelector('.file-toast').remove();window.dispatchEvent(new Event('workspace-toast-change'));});
  await expect.poll(()=>page.evaluate(()=>window.calls.filter(m=>m.op==='body_rect').at(-1)?.bottom)).toBe(before);
  await page.locator('summary').click();
  await expect(page.getByText(t('resourceDeferred'))).toBeVisible();
  expect((await page.evaluate(()=>window.calls)).filter(m=>m.op==='resource_settings')).toMatchObject([
    {memory_percent:50,cpu_percent:25}]);
  await page.evaluate(()=>window.failNext=true);
  await page.getByRole('button',{name:t('resourceApply'),exact:true}).click();
  await expect(page.locator('details')).toHaveAttribute('open');
  await expect(page.getByText(t('resourceRetry'))).toBeVisible();
  await page.locator('summary').click();
  await expect.poll(()=>page.evaluate(()=>window.calls.filter(m=>m.op==='body_rect').at(-1)?.right)).toBeGreaterThan(0);
});
