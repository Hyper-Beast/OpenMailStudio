import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';

test('the native reader gives dialogs and file notifications room, then restores the body',async({page})=>{
  await page.setContent(`<style>.native-body-slot{height:300px;width:400px}.reading{height:350px;width:450px}</style>
    <div id="root"></div><dialog>Message</dialog>`);
  await page.evaluate(()=>{
    window.chrome={webview:{addEventListener(){},postMessage(m){
      if(m.op==='body_rect')window.bodyRect=m;
    }}};
  });
  const bundle=await build({stdin:{contents:`
    import {createRoot} from 'react-dom/client';
    import {BodyViewport} from './src/BodyViewport.jsx';
    createRoot(document.getElementById('root')).render(
      <main className="workspace"><section className="reading">
        <BodyViewport session={1} nid={10} phase="shown" setPhase={()=>{}} t={key=>key}/>
      </section></main>);`,
    resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  const rect=()=>page.evaluate(()=>window.bodyRect);
  await expect.poll(rect).toMatchObject({right:expect.any(Number),bottom:expect.any(Number)});
  const before=await rect();
  expect(before.bottom).toBeGreaterThan(200);
  await page.evaluate(()=>{
    document.querySelector('dialog').showModal();
    window.dispatchEvent(new Event('workspace-modal-change'));
  });
  await expect.poll(rect).toMatchObject({left:0,top:0,right:0,bottom:0});
  await page.evaluate(()=>{
    document.querySelector('dialog').close();
    window.dispatchEvent(new Event('workspace-modal-change'));
  });
  const bottom=()=>page.evaluate(()=>window.bodyRect.bottom);
  await expect.poll(bottom).toBe(before.bottom);
  await page.evaluate(()=>{
    const toast=document.createElement('div');toast.className='file-toast';
    toast.style.cssText='position:fixed;left:0;top:200px;width:400px;height:100px';
    document.body.append(toast);window.dispatchEvent(new Event('workspace-toast-change'));
  });
  await expect.poll(bottom).toBeLessThanOrEqual(192);
  await page.evaluate(()=>{
    document.querySelector('.file-toast').remove();
    window.dispatchEvent(new Event('workspace-toast-change'));
  });
  await expect.poll(bottom).toBe(before.bottom);
});
