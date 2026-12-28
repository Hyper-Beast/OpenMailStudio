import {test,expect} from '@playwright/test';
import {build} from 'esbuild';
import {fileURLToPath} from 'node:url';

let script;
test.beforeAll(async()=>{
  const bundle=await build({stdin:{contents:"import {printMessage,printBudget} from './src/pdfDocument.js';window.printMessage=printMessage;window.printBudget=printBudget;",
    resolveDir:fileURLToPath(new URL('../',import.meta.url))},bundle:true,write:false,format:'iife'});
  script=bundle.outputFiles[0].text;
});

async function print(page,token,url,error,closeError){
  await page.addScriptTag({content:script});
  return page.evaluate(async({token,url,error,closeError})=>{
    const requested=[];let closed=false;
    const html=new TextEncoder().encode('<p>Synthetic PDF body</p><img src="'+url+'">');
    const bodyUrl='https://mail.invalid/'+token+'/body';
    async function call(op,args){
      if(op==='item')return {nid:1,state:'ok',subject:'Synthetic',sender:'',recipients:'',cc:'',
        attachments:[],attachments_state:'ok',html_available:true};
      if(op==='recipients')return {nid:1,offset:0,total:0,rows:[]};
      if(op==='render')return {nid:1,kind:'html',token,url:bodyUrl,bytes:html.length};
      if(op==='render_close'){closed=true;if(closeError)throw Error(closeError);return {};}
      if(op==='chunk'){
        if(args.url!==bodyUrl){requested.push(args.url);throw Error(error);}
        return {url:bodyUrl,offset:0,total:html.length,mime:'text/html',more:false,
          hex:Array.from(html,n=>n.toString(16).padStart(2,'0')).join('')};
      }
      throw Error('unexpected operation '+op);
    }
    try{
      const result=await window.printMessage(call,1,'en',key=>key,window.printBudget());
      return {requested,closed,notes:[...result.notes],text:result.sheet.textContent};
    }catch(e){return {requested,closed,error:e.message};}
  },{token,url,error,closeError});
}

test('print keeps text legible on white and avoids splitting data rows',async({page})=>{
  await page.addScriptTag({content:script});
  await page.addStyleTag({path:fileURLToPath(new URL('../src/desktop.css',import.meta.url))});
  await page.emulateMedia({media:'print'});
  const data=await page.evaluate(async()=>{
    const html='<div style="color:white;background:#0052a3">White</div>'+
      '<span style="color:#efefef">Pale</span><span style="color:#263652">Dark</span>'+
      '<blockquote>'.repeat(8)+'Quoted message'+'</blockquote>'.repeat(8)+
      '<table><tr>'+'<td>code</td>'.repeat(18)+'</tr></table>';
    const bytes=new TextEncoder().encode(html);
    async function call(op){
      if(op==='item')return {nid:1,subject:'Test',sender:'',recipients:'',cc:'',
        attachments:[],attachments_state:'ok',html_available:true};
      if(op==='recipients')return {nid:1,offset:0,total:0,rows:[]};
      if(op==='render')return {nid:1,kind:'html',token:1,url:'body',bytes:bytes.length};
      if(op==='chunk')return {url:'body',offset:0,total:bytes.length,mime:'text/html',
        hex:Array.from(bytes,b=>b.toString(16).padStart(2,'0')).join('')};
    }
    const {sheet}=await window.printMessage(call,1,'en',x=>x,window.printBudget());
    document.body.classList.add('printing-mail');
    const root=document.createElement('main');root.id='mail-pdf';root.style.width='670px';
    root.append(sheet);document.body.append(root);
    return {colors:[...sheet.querySelectorAll('div > div,span')].map(e=>getComputedStyle(e).color),
      width:[...sheet.querySelectorAll('blockquote')].at(-1).clientWidth,
      breakInside:getComputedStyle(sheet.querySelector('tr')).breakInside};
  });
  expect(data.colors).toEqual(['rgb(23, 35, 45)','rgb(23, 35, 45)','rgb(38, 54, 82)']);
  expect(data.width).toBeGreaterThan(400);
  expect(data.breakInside).toBe('avoid');
});

test('PDF keeps sender addresses when names are missing, distinct or already combined',async({page})=>{
  await page.addScriptTag({content:script});
  const labels=await page.evaluate(async()=>{
    const address='sender@example.invalid',labels=[];
    for(const sender of ['合成寄件人','',address,'合成寄件人 <'+address+'>']){
      const item={nid:1,state:'ok',subject:'Mail',sender,sender_address:address,recipients:'',cc:'',
        attachments:[],attachments_state:'ok',body_state:'plain',body:'One'};
      const call=async op=>op==='item'?item:{nid:1,offset:0,total:0,rows:[]};
      const {sheet}=await window.printMessage(call,1,'zh-CN',key=>key,window.printBudget());
      labels.push(sheet.querySelector('dd')?.textContent);
    }
    return labels;
  });
  expect(labels).toEqual(['合成寄件人 <sender@example.invalid>','sender@example.invalid',
    'sender@example.invalid','合成寄件人 <sender@example.invalid>']);
});

test('PDF lists visible attachments directly below the envelope and before the body',async({page})=>{
  await page.addScriptTag({content:script});
  const layouts=await page.evaluate(async()=>{
    const item={nid:1,state:'ok',subject:'Test',sender:'Sender',recipients:'To',cc:'Copy',
      attachments:[{name:'logo.png',hidden:true}],attachments_state:'ok',body_state:'plain',body:'Body'};
    async function call(op){
      if(op==='item')return item;
      if(op==='recipients')return {nid:1,offset:0,total:0,rows:[]};
      throw Error(op);
    }
    async function layout(){
      const {sheet}=await window.printMessage(call,1,'zh-CN',key=>key,window.printBudget());
      return [...sheet.children].map(node=>node.textContent);
    }
    const inlineOnly=await layout();
    item.attachments.push({name:'报价单.xlsx',pdf_name:'报价单 (2).xlsx',pdf_index:2},{name:'drawing.png'});
    return [inlineOnly,await layout()];
  });
  const [title,envelope,body]=layouts[0];
  expect(layouts[0]).toEqual(['Test',expect.stringContaining('Copy'),'Body']);
  expect(layouts[1]).toEqual([title,envelope,'viewer_attachment报价单 (2).xlsxpdfNameOnly',body,'pdfNamesOnly']);
});

test('separate PDFs stop on destination failures but allow individual messages to be skipped',async({page})=>{
  const bundle=await build({stdin:{contents:"import {savePdf} from './src/pdfSave.js';window.savePdf=savePdf;",
    resolveDir:fileURLToPath(new URL('../',import.meta.url))},bundle:true,write:false,format:'iife'});
  await page.evaluate(()=>{
    let emit,nid;
    window.chrome.webview={addEventListener:(_,fn)=>emit=fn,postMessage:m=>{
      let data={},status='ok';
      if(m.op==='pdf_item'){
        nid=m.nid;
        window.attempted.push(nid);
        data={nid,state:'ok',subject:'Mail',sender:'',recipients:'',cc:'',body_state:'plain',body:'Text',
          attachments_state:'ok',attachments:[],truncated:nid===1};
      }
      if(m.op==='pdf_recipients')data={nid,offset:0,total:0,rows:[]};
      if(m.op==='pdf_write'&&nid===2)status=window.errorCode;
      if(m.op==='pdf_end')window.ended++;
      queueMicrotask(()=>emit({data:{id:m.id,status,data}}));
    }};
  });
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  for(const code of ['output.exists','pdf.attachment','output.disk_full','export.destination_changed','pdf.write','pdf.publish']){
    const result=await page.evaluate(async code=>{
      window.errorCode=code;window.attempted=[];window.ended=0;
      let notice;
      await window.savePdf({session:1,items:new Map([[1,'First'],[2,'Second'],[3,'Last']]),
        mode:'separate',lang:'en',t:key=>key,notify:value=>notice=value});
      return {notice,attempted:window.attempted,ended:window.ended,clean:!document.querySelector('#mail-pdf,.printing-mail')};
    },code);
    const skip=code==='output.exists'||code==='pdf.attachment';
    expect.soft(result,code).toMatchObject({attempted:skip?[1,2,3]:[1,2],ended:1,clean:true,
      notice:{level:'alert',code,subject:'Second',key:skip?'batchMailResult':'pdfFailed',args:[skip?2:1,3],
        notices:code==='output.disk_full'?['headingPartial','mailDiskFull']:['headingPartial']}});
  }
});

test('only a published PDF with attachments prompts once per batch and remembers explicit consent',async({page})=>{
  const bundle=await build({stdin:{contents:`
    import {createRoot} from 'react-dom/client';
    import {FileNotifications} from './src/FileNotifications.jsx';
    import {savePdf} from './src/pdfSave.js';
    import {translate} from './src/locale.mjs';
    const root=createRoot(document.querySelector('#root')),t=translate('zh-Hans');
    window.save=async(mode)=>{
      const items=new Map([[1,'first']]);if(mode!=='single')items.set(2,'second');
      await savePdf({session:1,items,mode,lang:'zh-Hans',t,
        notify:value=>root.render(<FileNotifications value={value} t={t}/>)});
    };`,loader:'jsx',resolveDir:fileURLToPath(new URL('../',import.meta.url))},jsx:'automatic',
    bundle:true,write:false,format:'iife',define:{'process.env.NODE_ENV':'"production"'}});
  await page.setContent('<div id="root"></div>');
  await page.evaluate(()=>{
    let emit,nid,mode;
    window.ack=0;window.writes=0;
    window.chrome.webview={addEventListener:(_,fn)=>emit=fn,postMessage:m=>{
      let data={},status='ok';
      if(m.op==='pdf_begin')mode=m.mode;
      if(m.op==='pdf_item'){
        nid=m.nid;
        data={nid,state:'ok',subject:'Mail',sender:'',recipients:'',cc:'',body_state:'plain',body:'Text',
          attachments_state:'ok',attachments:nid===1&&window.files?[{name:'a',pdf_name:'a',pdf_index:1}]:[]};
      }
      if(m.op==='pdf_recipients')data={nid,offset:0,total:0,rows:[]};
      if(m.op==='pdf_write'){
        const files=document.querySelector('#mail-pdf .pdf-attachments');
        if(files)window.printed={text:files.innerText,link:files.querySelector('a')?.href};
        ++window.writes;
        if(window.fail)status='pdf.write';
        data.showAttachmentNotice=window.files&&!window.ack&&(mode==='merged'||nid===1);
      }
      if(m.op==='pdf_notice_ack')++window.ack;
      setTimeout(()=>emit({data:{id:m.id,status,data}}),0);
    }};
  });
  await page.addScriptTag({content:bundle.outputFiles[0].text});
  const dialog=page.getByRole('dialog');
  const save=async(mode,files,fail=false)=>page.evaluate(async({mode,files,fail})=>{
    Object.assign(window,{files,fail});await window.save(mode);
  },{mode,files,fail});
  await save('single',false);
  await expect(page.locator('.file-toast-title').filter({hasText:'PDF 已保存。'})).toBeVisible();
  await expect(dialog).toHaveCount(0);
  await save('single',true,true);
  await expect(page.getByText(/PDF 导出已停止/)).toBeVisible();
  await expect(dialog).toHaveCount(0);
  await save('separate',true);
  await expect(dialog).toHaveCount(1);
  expect(await page.evaluate(()=>window.writes)).toBe(4);
  const printed=await page.evaluate(()=>window.printed);
  expect(printed.link).toBe('https://mail.invalid/pdf-attachment/1');
  expect(printed.text.replace(/\s/g,'')).toBe('附件a');
  await expect(dialog).toContainText('支持内嵌附件的 PDF 阅读器');
  await expect(dialog).toContainText('例如 Adobe Acrobat Reader');
  await expect(dialog).toContainText('双击蓝色文件名');
  await expect(dialog).toContainText('Edge、Chrome');
  await dialog.getByRole('button').click();
  await expect(dialog).toBeHidden();
  expect(await page.evaluate(()=>window.ack)).toBe(0);
  await save('merged',true);
  await dialog.getByRole('checkbox',{name:'我已知晓，下次不再提醒'}).check();
  await dialog.getByRole('button').click();
  await expect(dialog).toBeHidden();
  expect(await page.evaluate(()=>window.ack)).toBe(1);
  await save('single',true);
  await expect(page.locator('.file-toast-title').filter({hasText:'PDF 已保存。'})).toBeVisible();
  await expect(dialog).toHaveCount(0);
});

test('signed plain text prints past the preview limit and releases the render',async({page})=>{
  await page.addScriptTag({content:script});
  const result=await page.evaluate(async()=>{
    const plain='start'+'a'.repeat(100*1024)+'tail';
    const html=new TextEncoder().encode('<pre>'+plain+'</pre>');
    const url='https://mail.invalid/7/body',calls=[];
    async function call(op,args){
      calls.push(op);
      if(op==='item')return {nid:1,state:'ok',subject:'Signed',sender:'',recipients:'',cc:'',
        security:'unverified',attachments:[],attachments_state:'ok',body_state:'truncated',body:plain.slice(0,96*1024)};
      if(op==='recipients')return {nid:1,offset:0,total:0,rows:[]};
      if(op==='render')return {nid:1,kind:'html',token:7,url,bytes:html.length};
      if(op==='render_close')return {};
      if(op!=='chunk' || args.url!==url)throw Error('unexpected request');
      const part=html.subarray(args.offset,args.offset+65536);
      return {url,offset:args.offset,total:html.length,mime:'text/html',more:args.offset+part.length<html.length,
        hex:Array.from(part,n=>n.toString(16).padStart(2,'0')).join('')};
    }
    const {sheet,notes}=await window.printMessage(call,1,'en',key=>key,window.printBudget());
    return {calls,complete:sheet.textContent.includes(plain),unverified:notes.has('fileUnverified')};
  });
  expect(result).toEqual({calls:['item','recipients','render','chunk','chunk','render_close'],complete:true,unverified:true});
});

test('cleanup preserves the original PDF failure',async({page})=>{
  const result=await print(page,7,'https://mail.invalid/7/image/1','worker_failed','stale_session');
  expect(result.closed).toBe(true);
  expect(result.error).toBe('worker_failed');
});

test('PDF image URLs match the token as literal text',async({page})=>{
  // Native tokens are integers; even a future string token must not become a regexp.
  const result=await print(page,'7.0','https://mail.invalid/7X0/image/1','pdf.image');
  expect(result.requested).toEqual([]);
  expect(result.closed).toBe(true);
  expect(result.notes).toContain('pdfImagesOmitted');
  expect(result.text).toContain('Synthetic PDF body');
});

test('only the literal PDF limit error aborts an image export',async({page})=>{
  const url='https://mail.invalid/7/image/1';
  const omitted=await print(page,7,url,'pdfXlimit');
  expect(omitted.requested).toEqual([url]);
  expect(omitted.notes).toContain('pdfImagesOmitted');
  expect(omitted.closed).toBe(true);
  const limited=await print(page,7,url,'pdf.limit');
  expect(limited.error).toBe('pdf.limit');
  expect(limited.closed).toBe(true);
});
