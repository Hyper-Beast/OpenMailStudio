import {test,expect} from '@playwright/test';
import {readFile} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';
import {build} from 'esbuild';

const picture=(width=800,height=480)=>({contentType:'image/svg+xml',
  body:'<svg xmlns="http://www.w3.org/2000/svg" width="'+width+'" height="'+height+'"><rect width="100%" height="100%" fill="white"/></svg>'});

test('isolated body only offers loaded local images in reading order',async({browser})=>{
  const header=await readFile(new URL('../../src/gui/workspace_images.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  const context=await browser.newContext({javaScriptEnabled:false});
  try {
    const page=await context.newPage();
    await page.route('https://mail.invalid/**',route=>{
      const path=new URL(route.request().url()).pathname;
      if(path.endsWith('/document'))return route.fulfill({contentType:'text/html',headers:{
        'Content-Security-Policy':"default-src 'none'; script-src 'none'; img-src 'self'; style-src 'unsafe-inline'; sandbox allow-same-origin"},
        body:'<img src="image/2"><img src="image/1"><img src="image/2"><img src="image/0">'+
          '<img src="../11/image/3"><img src="image/4" hidden><img src="image/5"><script>window.mailRan=true</script>'});
      if(path.endsWith('/5'))return route.abort();
      return route.fulfill(path.endsWith('/0')?picture(1,1):picture());
    });
    await page.goto('https://mail.invalid/10/document');
    const result=await page.evaluate(source=>{
      const run=eval('('+source+')');
      const base='https://mail.invalid/10/';
      const stale=run(base+'old',base);
      return {stale,ids:run(location.href,base),links:[...document.links].map(a=>a.href.slice(base.length)),ran:!!window.mailRan};
    },source);
    expect(result).toEqual({stale:undefined,ids:'2,1',links:['view/2','view/1','view/2'],ran:false});
  } finally {await context.close();}
});

test('image preview zoom, keyboard, stale OCR and native panel restoration',async({page})=>{
  await page.setViewportSize({width:600,height:520});
  await page.route('https://workspace.openmailstudio.invalid/**',route=>route.fulfill(
    route.request().url().includes('/picture/')?picture():{contentType:'text/html',
      body:'<div class="reading"></div><style>.native-body-slot{height:300px}</style>'}));
  await page.goto('https://workspace.openmailstudio.invalid/reader.html');
  await page.addStyleTag({path:fileURLToPath(new URL('../src/gallery.css',import.meta.url))});
  await page.evaluate(()=>{
    window.calls=[];window.listeners=[];
    window.chrome={webview:{addEventListener:(_,fn)=>listeners.push(fn),postMessage:m=>calls.push(m)}};
    window.emit=(id,data)=>listeners.forEach(fn=>fn({data:{id,status:id?'ok':'body',session:1,data}}));
    window.openImages=nid=>emit(0,{nid,phase:'shown',gallery:{id:8,index:1,count:2}});
  });
  const bundle=await build({stdin:{contents:`import {createRoot} from 'react-dom/client';
    import {BodyViewport} from './src/BodyViewport.jsx';import {translate} from './src/locale.mjs';
    createRoot(document.querySelector('.reading')).render(<BodyViewport session={1} nid={42} phase="shown" setPhase={()=>{}} t={translate('zh-Hans')}/>);`,
    resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await page.waitForSelector('.native-body-slot',{state:'attached'});
  const dialog=page.getByRole('dialog'),button=name=>dialog.getByRole('button',{name,exact:true});
  await page.evaluate(()=>openImages(99));
  await expect(dialog).toHaveCount(0);
  await page.evaluate(()=>openImages(42));
  const img=dialog.locator('img');
  await expect(img).toHaveCSS('width','800px');
  await expect(button('下一张')).toBeDisabled();
  await expect(dialog.getByRole('status')).toHaveText('正在识别文字…');
  await expect(button('原始大小')).toHaveText('100%');
  const bounds=()=>page.evaluate(()=>calls.filter(m=>m.op==='body_rect').at(-1).bottom);
  await expect.poll(bounds).toBe(0);
  await button('放大').click();
  await expect(img).toHaveCSS('width','880px');
  await button('缩小').click();
  await button('适应窗口').click();
  await expect.poll(()=>img.evaluate(i=>i.width)).toBeLessThan(600);
  await button('原始大小').click();
  await expect(img).toHaveCSS('width','800px');
  await expect.poll(()=>page.evaluate(()=>calls.filter(m=>m.op==='body_ocr').length)).toBe(1);
  const first=await page.evaluate(()=>calls.find(m=>m.op==='body_ocr'));
  expect(first).toMatchObject({session:1,nid:42,gallery:8,index:1});
  await page.keyboard.press('ArrowLeft');
  await expect(img).toHaveAttribute('src','/picture/8/0');
  await expect.poll(()=>page.evaluate(()=>calls.filter(m=>m.op==='body_ocr').length)).toBe(2);
  // The native OCR worker is still completing the previous image.
  await page.evaluate(()=>listeners.forEach(fn=>fn({data:{
    id:calls.filter(m=>m.op==='body_ocr').at(-1).id,status:'busy',session:1,data:{}
  }})));
  await expect.poll(()=>page.evaluate(()=>calls.filter(m=>m.op==='body_ocr').length)).toBe(3);
  await page.evaluate(id=>{
    const active=calls.filter(m=>m.op==='body_ocr').at(-1);
    emit(active.id,{text:'本地 OCR\nTEST 123',width:400,height:240,angle:'0.000000',engine:'oneocr',
      boxes:[[0,1,100,70,15,15],[1,1,115,70,15,15],[3,3,140,70,35,15],
        [7,4,100,100,40,15],[12,3,180,100,30,15,90000]]});
    emit(id,{text:'obsolete',width:400,height:240,boxes:[[0,8,100,70,15,15]]});
    window.readCopy=()=>{
      const clipboardData=new DataTransfer();
      document.dispatchEvent(new ClipboardEvent('copy',{clipboardData,cancelable:true}));
      return clipboardData.getData('text/plain');
    };
    document.execCommand=command=>{
      if(command!=='copy')return false;
      window.copied=readCopy();return !!window.copied;
    };
  },first.id);
  const text=dialog.locator('.picture-text'),words=text.locator('span');
  await expect(words).toHaveCount(5);
  await expect(text).toHaveAttribute('data-engine','oneocr');
  expect((await words.last().boundingBox()).height).toBeCloseTo(60,0);
  await expect(dialog.locator('textarea')).toHaveCount(0);
  const aligned=async()=>{
    const box=await img.boundingBox(),word=await words.first().boundingBox();
    expect(word.x).toBeCloseTo(box.x+box.width*.25,0);
    expect(word.y).toBeCloseTo(box.y+box.height*70/240,0);
    expect(word.width).toBeCloseTo(box.width*15/400,0);
  };
  await aligned();
  await button('放大').click();await aligned();
  await button('适应窗口').click();await aligned();
  async function drag(a,b){
    const left=await words.nth(a).boundingBox(),right=await words.nth(b).boundingBox();
    await page.mouse.move(left.x+1,left.y+left.height/2);
    await page.mouse.down();
    await page.mouse.move(right.x+right.width-1,right.y+right.height/2,{steps:16});
    await page.mouse.up();
  }
  await drag(0,1);
  expect(await page.evaluate(()=>readCopy())).toBe('本地');
  await button('复制文字').click();
  expect(await page.evaluate(()=>window.copied)).toBe('本地');
  await drag(1,3);
  expect(await page.evaluate(()=>readCopy())).toBe('地 OCR\nTEST');
  await expect(button('复制全文')).toHaveAttribute('data-hint','复制全部识别到的文字');
  await button('复制全文').click();
  expect(await page.evaluate(()=>window.copied)).toBe('本地 OCR\nTEST 123');
  await page.keyboard.press('Control+a');
  expect(await page.evaluate(()=>readCopy())).toBe('本地 OCR\nTEST 123');
  await page.keyboard.press('ArrowRight');
  await expect(text).toHaveCount(0);
  await page.keyboard.press('ArrowLeft');
  await expect(words).toHaveCount(5);
  expect(await page.evaluate(()=>calls.filter(m=>m.op==='body_ocr' && m.index===0).length)).toBe(2);
  await page.keyboard.press('Escape');
  await expect(dialog).toHaveCount(0);
  await expect.poll(bounds).toBeGreaterThan(0);
});
