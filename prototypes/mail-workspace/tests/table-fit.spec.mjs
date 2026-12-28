import {test,expect} from '@playwright/test';
import {readFile} from 'node:fs/promises';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';

test('narrow replies, old font tags and dark buttons stay readable across scales',async({browser})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  for(const deviceScaleFactor of [1,1.25,1.5,1.75,2]){
    const ctx=await browser.newContext({deviceScaleFactor,viewport:{width:380,height:720}});
    try{
      const page=await ctx.newPage();
      await page.setContent('<!doctype html><style>a[href],a[href] *{color:#0563c1!important}'+
        'a[href]{overflow-wrap:anywhere}</style>'+'<blockquote>'.repeat(5)+
        '<a href="#ok" id="target">连续回复中的文字应该保持正常的可读宽度</a>'+
        '</blockquote>'.repeat(5)+'<p><span><font>'+('Q'.repeat(110))+'</font></span></p>'+
        '<span style="display:flex;padding:16px;margin:0 -16px">Header</span>'+
        '<a href="#ok" style="background:#007db8"><b>View document</b></a>'+
        '<table><tr><td style="width:14px"><a href="#ok">verylongdescription</a></td></tr></table>');
      const result=await page.evaluate(source=>{
        const apply=eval('('+source+')');
        function measure(fit){
          apply(fit,location.href);
          return {overflow:document.documentElement.scrollWidth-innerWidth,
            width:document.querySelector('#target').parentElement.clientWidth,
            button:getComputedStyle(document.querySelector('b')).color,
            plain:getComputedStyle(document.querySelector('#target')).color,
            link:document.querySelector('td a').getBoundingClientRect().width};
        }
        return [measure(true),measure(false),measure(true)];
      },source);
      expect(result[0]).toEqual(result[2]);
      expect(result[0].width).toBeGreaterThan(220);
      expect(result[1].width).toBeLessThan(40);
      expect(result[0].link).toBeGreaterThan(40);
      expect(result[0]).toMatchObject({overflow:0,button:'rgb(0, 0, 0)',plain:'rgb(5, 99, 193)'});
    }finally{await ctx.close();}
  }
});

test('a wrapped Word heading clears the previous line while single-line text keeps its leading',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent('<table style="width:154px"><tr><td><p style="line-height:20px">'+
    '<span style="font-size:18pt"><b>中文标题需要多行显示避免与下一行文字重叠</b></span></p>'+
    '<p style="line-height:20px"><span style="font-size:18pt">Short</span></p></td></tr></table>');
  const result=await page.evaluate(source=>{
    const apply=eval('('+source+')');
    const measure=()=>{
      const range=new Range();range.selectNodeContents(document.querySelector('b').firstChild);
      const [a,b]=range.getClientRects();
      return b.top-a.top;
    };
    const before=measure();
    apply(true,location.href);
    return [before,measure(),document.querySelectorAll('span')[1].style.lineHeight];
  },source);
  expect(result[1]).toBeGreaterThan(result[0]);
  expect(result[2]).toBe('');
});

test('large pictures in fitted tables receive only one width reduction',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setViewportSize({width:380,height:720});
  await page.setContent('<!doctype html><style>img{max-width:min(100%,calc(100vw - 16px))!important}</style>'+
    '<table style="width:1200px;border-collapse:collapse"><tr><td><img width="1200" '+
    'src="data:image/svg+xml,%3Csvg xmlns=%27http://www.w3.org/2000/svg%27 width=%271200%27 height=%27400%27/%3E"></td></tr></table>');
  const widths=await page.evaluate(async source=>{
    const apply=eval('('+source+')'),image=document.images[0];
    await image.decode();
    return [true,false,true].map(fit=>{
      apply(fit,location.href);
      return [image.getBoundingClientRect().width,image.style.maxWidth];
    });
  },source);
  expect(widths[0][0]).toBeGreaterThan(340);
  expect(widths[0][0]).toBeLessThan(380);
  expect(widths[1][1]).toBe('');
  expect(widths[2]).toEqual(widths[0]);
});

test('reader fits only overflowing tables, without cumulative scaling or mail scripts',async({browser})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  const context=await browser.newContext({javaScriptEnabled:false});
  try {
    const page=await context.newPage();
    await page.route('https://mail.invalid/**',route=>route.fulfill({contentType:'text/html',headers:{
      'Content-Security-Policy':"default-src 'none'; script-src 'none'; style-src 'unsafe-inline'; sandbox allow-same-origin"},
      body:'<!doctype html><p>Intro</p><table width="110"><tr><td>Small</td></tr></table>'+
        '<table style="width:1750px; zoom:1.1!important"><tr><td><table width="1400"><tr><td>Inner</td></tr></table></td></tr></table>'+
        '<table><tr>'+('<td nowrap>Non-breaking words</td>'.repeat(15))+'</tr></table><script>window.mailRan=true</script>'}));
    await page.goto('https://mail.invalid/1/document');
    const before=await page.locator('body').innerHTML();
    const apply=(fit,url)=>page.evaluate(({source,fit,url})=>{
      const wide=eval('('+source+')')(fit,url??location.href);
      const [small,outer,inner,last]=document.querySelectorAll('table');
      return {wide,overflow:document.scrollingElement.scrollWidth-innerWidth,small:small.offsetWidth,
        innerZoom:inner.style.zoom,outerWidth:outer.getBoundingClientRect().width,
        lastWidth:last.getBoundingClientRect().width,ran:globalThis.mailRan===true};
    },{source,fit,url});
    for(const width of [420,800,560]){
      await page.setViewportSize({width,height:620});
      const fitted=await apply(true);
      expect(fitted).toMatchObject({wide:true,overflow:0,small:110,innerZoom:'',ran:false});
      expect(fitted.outerWidth).toBeGreaterThan(width*.85);
      expect(fitted.lastWidth).toBeGreaterThan(width*.85);
      expect(await apply(true)).toEqual(fitted);
      expect((await apply(false,'https://mail.invalid/stale')).overflow).toBe(0);
    }
    expect((await apply(false)).overflow).toBeGreaterThan(1000);
    expect(await page.locator('body').innerHTML()).toBe(before);
    await apply(true);
    await page.setViewportSize({width:3000,height:620});
    expect((await apply(true)).wide).toBe(false);
    expect(await page.locator('body').innerHTML()).toBe(before);
  } finally {await context.close();}
});

test('a full-width table with an extra indent fits without repeated zoom',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setViewportSize({width:592,height:500});
  await page.setContent('<table style="width:100%;margin-left:20px"><tr><td>Test</td></tr></table>');
  const sizes=await page.evaluate(source=>{
    const apply=eval('('+source+')'),data=[];
    for(const enabled of [true,true,false]){
      apply(enabled,location.href);
      data.push(document.scrollingElement.scrollWidth-innerWidth);
    }
    return data;
  },source);
  expect(sizes).toEqual([0,0,12]);
});

test('hanging indents and link labels remain visible without covering the next row',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent(`<!doctype html><style>a[href]{overflow-wrap:anywhere}</style>
    <p style="text-indent:-54pt;margin-left:8pt">Visible first line</p>
    <p style="text-indent:-14px;margin-left:32px">Normal hanging indent</p>
    <table style="margin-left:-12px" cellspacing="0"><tr><td>
      <a href="#example" style="display:inline-block;width:18px;height:18px">[sample.example.test]</a>
    </td></tr><tr><td id="below">Below</td></tr></table>
    <a href="#small" style="display:inline-block;width:32px;height:32px">A</a>`);
  const result=await page.evaluate(source=>{
    const apply=eval('('+source+')');
    const normal=document.querySelectorAll('p')[1],small=document.querySelectorAll('a')[1];
    const first=document.querySelector('p'),a=document.querySelector('a');
    const last=()=>{const r=new Range();r.selectNodeContents(a);return r.getBoundingClientRect().bottom};
    const read=()=>{
      const r=new Range();r.selectNodeContents(first);
      return {left:r.getBoundingClientRect().left,indent:getComputedStyle(normal).textIndent,
        linkLeft:a.getBoundingClientRect().left,overlap:last()>document.querySelector('#below').getBoundingClientRect().top,
        smallWidth:small.offsetWidth,smallHeight:small.offsetHeight};
    };
    apply(true,location.href);const fitted=read();
    apply(false,location.href);return [fitted,read()];
  },source);
  for(const state of result){
    expect(state.left).toBeGreaterThanOrEqual(0);
    expect(state.linkLeft).toBeGreaterThanOrEqual(0);
    expect(state).toMatchObject({indent:'-14px',overlap:false,smallWidth:32,smallHeight:32});
  }
});

test('a nested link label in an icon-sized button stays readable on resize',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent(`<!doctype html><style>a{overflow-wrap:anywhere}</style>
    <a href="#button" style="display:inline-block;width:18px;height:18px"></a>
    <div id="following">Next row</div>`);
  await page.evaluate(()=>{
    document.querySelector('a').innerHTML='<table><tr><td width="16"><a href="#label">Sample label</a></td></tr></table>';
  });
  for(const width of [592,960,592]){
    await page.setViewportSize({width,height:500});
    const bounds=await page.evaluate(source=>{
      eval('('+source+')')(true,location.href);
      const rect=document.querySelector('td a').getBoundingClientRect();
      return {width:rect.width,overlap:rect.bottom>document.querySelector('#following').getBoundingClientRect().top,
        overflow:document.scrollingElement.scrollWidth>innerWidth};
    },source);
    expect(bounds.width).toBeGreaterThan(32);
    expect(bounds).toMatchObject({overlap:false,overflow:false});
  }
});

test('offline image placeholders respect banner proportions without resizing loaded images',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  const css=await readFile(new URL('../../../src/gui/workspace_reader_style.h',import.meta.url),'utf8');
  const style=css.match(/R"CSS\(([\s\S]*?)\)CSS"/)[1];
  for(const mode of ['', '<!doctype html>']){
    await page.setContent(mode+style+`
      <img width="300" height="40" src="data:," alt="Logo">
      <img width="300" height="40" src="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='300' height='90'/%3E">`);
    for(const width of [600,196,600]){
      await page.setViewportSize({width,height:500});
      const [blocked,loaded]=await page.evaluate(source=>{
        eval('('+source+')')(true,location.href);
        return Array.from(document.images,img=>[img.clientWidth,img.clientHeight]);
      },source);
      expect(blocked[1]).toBeLessThanOrEqual(blocked[0]*40/300+1);
      expect(loaded[1]).toBeCloseTo(loaded[0]*90/300,0);
    }
  }
});

test('a reply separator and a fixed message block fit without a trailing horizontal gap',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent(`<!doctype html><hr style="margin-left:120pt;width:100%">
    <hr style="display:inline-block;margin:0 40px 0 120px;width:98%">
    <div style="position:relative;width:590pt"><table width="527"><tr><td>Short reply</td></tr></table></div>
    <div style="width:180px">Small</div>`);
  for(const width of [592,1100,592]){
    await page.setViewportSize({width,height:640});
    const state=await page.evaluate(source=>{
      const apply=eval('('+source+')');
      apply(true,location.href);
      const [reply,small]=document.querySelectorAll('div');
      return {overflow:document.scrollingElement.scrollWidth-innerWidth,
        line:document.querySelectorAll('hr')[1].offsetWidth>300,
        indent:document.querySelector('hr').getBoundingClientRect().left,
        reply:reply.offsetWidth,small:small.offsetWidth,wide:apply(false,location.href)};
    },source);
    expect(state).toEqual({overflow:0,line:true,indent:168,reply:width===592?576:787,small:180,wide:false});
  }
});

test('indented images and Word floating pictures fit the reading area without stacking',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  const css=await readFile(new URL('../../../src/gui/workspace_reader_style.h',import.meta.url),'utf8');
  const style=css.match(/R"CSS\(([\s\S]*?)\)CSS"/)[1];
  const img='<img width="760" height="380" src="data:image/svg+xml,%3Csvg xmlns=\'http://www.w3.org/2000/svg\' width=\'760\' height=\'380\'/%3E">';
  await page.setContent('<!doctype html>'+style+
    '<p style="text-indent:32px">'+img+'</p>'+
    '<p style="position:relative;height:220px"><span style="position:absolute;width:310px;margin-left:15px">'+img+
    '</span><span style="position:absolute;width:310px;margin-left:680px"><a style="display:contents">'+img+'</a></span></p>');
  for(const width of [592,900,1200,592]){
    await page.setViewportSize({width,height:900});
    const state=await page.evaluate(source=>{
      const apply=eval('('+source+')');
      for(const fit of [true,false,true])apply(fit,location.href);
      const [first,a,b]=Array.from(document.images,e=>e.getBoundingClientRect());
      return {overflow:document.scrollingElement.scrollWidth-innerWidth,
        indent:first.left,first:first.width,pair:Math.abs(a.width-b.width),
        overlap:a.right>b.left,last:b.right,visible:b.width};
    },source);
    expect(state).toMatchObject({overflow:0,indent:40,overlap:false});
    expect(state.visible).toBeGreaterThan(140);
    expect(state.last).toBeLessThanOrEqual(width);
    expect(state.pair).toBeLessThan(1);
    if(width===1200)expect(state.first).toBe(760);
  }
});

test('preformatted mail wraps long lines without changing spacing or the copied text',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  const text='From     To\n    '+('LongText'.repeat(55))+'\n\tEnd';
  await page.setContent('<!doctype html><pre><span>'+text+'</span></pre><pre>short</pre>');
  for(const width of [480,5000,480]){
    await page.setViewportSize({width,height:600});
    const state=await page.evaluate(source=>{
      const [first,short]=document.querySelectorAll('pre');
      const apply=eval('('+source+')');
      apply(true,location.href);
      apply(false,location.href);
      return {text:first.innerText,space:getComputedStyle(first).whiteSpace,
        overflow:document.scrollingElement.scrollWidth-innerWidth,small:short.getAttribute('style')};
    },source);
    expect(state).toEqual({text,space:width===480?'pre-wrap':'pre',overflow:0,small:null});
  }
});

test('fit includes overflowing nested table content and deeply indented reply separators',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setViewportSize({width:610,height:700});
  await page.setContent(`<!doctype html><table cellspacing="0" cellpadding="0" style="width:600px;table-layout:fixed">
    <tr><td><table width="646"><tr><td>Inner</td></tr></table></td></tr></table>
    <div style="margin-left:460px"><div style="margin-left:190px"><span><hr></span></div></div>`);
  const samples=await page.evaluate(source=>{
    const apply=eval('('+source+')');
    return [true,false,true].map(enabled=>{
      const wide=apply(enabled,location.href);
      return {wide,overflow:document.scrollingElement.scrollWidth-innerWidth,
        edge:document.querySelector('hr').getBoundingClientRect().right,
        zoom:document.querySelector('td table').style.zoom};
    });
  },source);
  expect(samples[0]).toMatchObject({wide:true,overflow:0,zoom:''});
  expect(samples[0].edge).toBeLessThanOrEqual(610);
  expect(samples[1].overflow).toBeGreaterThan(30);
  expect(samples[2]).toEqual(samples[0]);
});

test('wrapped text with zero line height does not paint over its first line',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent(`<div style="font:16px/1.5 sans-serif">
    <span style="line-height:0;overflow:hidden">An ordinary sentence that wraps when the reading pane becomes narrow.<span></span></span>
    <div><span style="line-height:0">Short</span></div>
    <div style="visibility:hidden"><span style="line-height:0">Hidden header that also wraps when the reading pane becomes narrow.</span></div>
    <div><span style="line-height:0;display:inline-block;height:0;overflow:hidden">Clipped header in a fixed-height block.</span></div>
  </div>`);
  for(const width of [310,1000,310]){
    await page.setViewportSize({width,height:500});
    const result=await page.evaluate(source=>{
      const apply=eval('('+source+')');
      for(const fit of [true,false,true])apply(fit,location.href);
      const [body,...rest]=document.querySelectorAll('div > span');
      const range=new Range();
      range.selectNodeContents(body.firstChild);
      const lines=Array.from(range.getClientRects());
      return {wrapped:lines.length>1,overlap:lines.some((r,i)=>i && r.top<lines[i-1].bottom),
        height:getComputedStyle(body).lineHeight,other:rest.map(e=>getComputedStyle(e).lineHeight)};
    },source);
    expect(result).toEqual({wrapped:width===310,overlap:false,height:width===310?'normal':'0px',
      other:['0px','0px','0px']});
  }
});

test('narrow pane wraps unbroken runs outside tables and preserves copied text',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  const text='A'.repeat(80);
  await page.setContent(`<!doctype html><div><span>${text}</span></div>
    <div style="margin:0 40px 0 160px">${text.slice(0,30)}</div>
    <div style="margin:0 40px 0 160px"><p><span style="color:navy">${text.slice(0,30)}<br>End</span></p></div>
    <table><tr><td><span>${text}</span></td></tr></table><span>Short</span>`);
  for(const width of [380,1280,380]){
    await page.setViewportSize({width,height:680});
    const result=await page.evaluate(source=>{
      const apply=eval('('+source+')');
      apply(true,location.href);
      const [long,reply,cell,short]=document.querySelectorAll('span');
      const run=new Range();run.selectNodeContents(reply.firstChild);
      return {overflow:document.scrollingElement.scrollWidth-innerWidth,copy:long.innerText,
        wrapped:run.getClientRects().length>1,unchanged:[cell,short].every(e=>!e.hasAttribute('style')),
        restored:!long.hasAttribute('style')};
    },source);
    expect(result).toEqual({overflow:0,copy:text,wrapped:width===380,unchanged:true,restored:width===1280});
  }
});

test('Word paragraph indents leave room for text even without horizontal overflow',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent('<!doctype html><style>p{font:16px/20px sans-serif}</style>'+
    '<p style="margin-left:252pt"><span>'+('正文内容应当正常换行。'.repeat(7))+'</span></p>'+
    '<p style="margin-left:48px">Reply</p><p dir="rtl" style="margin-left:252pt">RTL</p>'+
    '<p style="width:20px;margin-left:252pt">Fixed</p>');
  for(const width of [380,760,1280,320,380]){
    await page.setViewportSize({width,height:600});
    const [fit,original,again]=await page.evaluate(source=>{
      const apply=eval('('+source+')'),[p,...rest]=document.querySelectorAll('p');
      return [true,false,true].map(flag=>{
        apply(flag,location.href);
        return {width:p.clientWidth,lines:p.clientHeight/20,left:p.offsetLeft,
          rest:rest.map(el=>getComputedStyle(el).marginLeft)};
      });
    },source);
    expect(fit.width).toBeGreaterThanOrEqual(Math.min(320,(width-16)*.89));
    expect(fit.lines).toBeLessThan(7);
    expect(original.left).toBe(344);
    expect(fit.rest).toEqual(['48px','336px','336px']);
    if(width>=760)expect(fit).toEqual(original);
    expect(again).toEqual(fit);
  }
});

test('reduce a long leading spacer without deleting spaces or resizing the text',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent('<!doctype html><p style="font:16px/20px Arial"><span>'+
    '&nbsp;'.repeat(76)+'</span><span>这里应该正常换行，不挤掉第一行文字。</span></p>');
  for(const width of [380,900,380]){
    await page.setViewportSize({width,height:600});
    const result=await page.evaluate(source=>{
      const apply=eval('('+source+')'),[gap,text]=document.querySelectorAll('span');
      const original=gap.getBoundingClientRect().width;
      apply(true,location.href);
      const adjusted=gap.getBoundingClientRect().width;
      apply(false,location.href);
      return {original,adjusted,restored:gap.getBoundingClientRect().width,
        font:getComputedStyle(text).fontSize,count:gap.textContent.length};
    },source);
    expect(result.restored).toBe(result.original);
    expect(result).toMatchObject({font:'16px',count:76});
    if(width===380)expect(result.adjusted).toBeLessThan(50);
    else expect(result.adjusted).toBe(result.original);
  }
});

test('narrow pane fits a table whose positive indent exceeds the viewport',async({page})=>{
  const header=await readFile(new URL('../../../src/gui/workspace_tables.h',import.meta.url),'utf8');
  const source=header.match(/R"JS\(([\s\S]*?)\)JS"/)[1];
  await page.setContent('<!doctype html><table style="width:1120px;margin-left:380px"><tr><td>Example</td></tr></table>'+
    '<p style="margin-left:384px"><span>&nbsp;</span></p>');
  for(const width of [380,760,1700,380]){
    await page.setViewportSize({width,height:650});
    const [fit,original,again]=await page.evaluate(source=>{
      const apply=eval('('+source+')'),table=document.querySelector('table');
      return [true,false,true].map(flag=>{
        const wide=apply(flag,location.href),r=table.getBoundingClientRect();
        return {wide,left:r.left,width:r.width,overflow:document.scrollingElement.scrollWidth-innerWidth};
      });
    },source);
    expect(fit).toMatchObject({wide:width<1500,overflow:0});
    expect(fit.width).toBeGreaterThan(Math.min(width,1500)*.68);
    expect(fit.left).toBeGreaterThan(10);
    expect(original).toMatchObject({left:388,width:1120,wide:width<1500});
    expect(again).toEqual(fit);
  }
});

test('only the current wide message shows the fit and original size controls',async({page})=>{
  await page.setContent('<section class="reading"></section>');
  await page.evaluate(()=>{
    window.calls=[];window.listeners=[];
    window.chrome={webview:{addEventListener:(_,fn)=>listeners.push(fn),postMessage:m=>calls.push(m)}};
    window.mode=(nid,table_mode)=>listeners.forEach(fn=>fn({data:{id:0,status:'body',session:1,data:{nid,phase:'shown',table_mode}}}));
  });
  const bundle=await build({stdin:{contents:`import {createRoot} from 'react-dom/client';
    import {BodyViewport} from './src/BodyViewport.jsx';import {translate} from './src/locale.mjs';
    createRoot(document.querySelector('.reading')).render(<BodyViewport session={1} nid={42} phase="shown" setPhase={()=>{}} t={translate('zh-Hans')}/>);`,
    resolveDir:fileURLToPath(new URL('../',import.meta.url)),loader:'jsx'},bundle:true,write:false,jsx:'automatic',format:'iife'});
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  await page.waitForSelector('.native-body-slot',{state:'attached'});
  await page.evaluate(()=>mode(12,'fit'));
  const fit=page.getByRole('button',{name:'适应窗口'}),original=page.getByRole('button',{name:'原始大小'});
  await expect(fit).toHaveCount(0);
  await page.evaluate(()=>mode(42,'fit'));
  await expect(fit).toHaveAttribute('aria-pressed','true');
  await original.click();
  await page.evaluate(()=>mode(42,'original'));
  await expect(original).toHaveAttribute('aria-pressed','true');
  await fit.click();
  expect(await page.evaluate(()=>calls.filter(m=>m.op==='body_tables').map(m=>[m.session,m.nid,m.mode])))
    .toEqual([[1,42,'original'],[1,42,'fit']]);
  await page.evaluate(()=>mode(42,undefined));
  await expect(fit).toHaveCount(0);
});
